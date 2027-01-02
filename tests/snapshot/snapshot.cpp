/* snapshot.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Parses one image and writes a deterministic text dump of everything FfsParser produces.
 Usage: uefitool_snapshot [--brute-force] [--bf-work] [--guids guids.csv]
                          [--keys leakedkeys.pem] [--unpacked DIR] [--modeltest FILE] [--build-log FILE]
                          [--replace-log FILE] [--layout-log COUNT FILE] [--rebuild] [--replace-body PATH FILE]
                          [--replace-item PATH FILE] [--insert-before PATH FILE] [--insert-behind PATH FILE]
                          [--insert-into PATH FILE] [--remove PATH] [-o output.txt] image
 -o - writes to stdout, as no -o does. --bf-work writes the most work each brute-force detector did in one
 leaf to stderr, in hundredths of the leaf's size. --modeltest, in Qt builds with Qt Test, also writes what
 uefitool_modeltest would of the same parse, so a corpus check parses each image once. --build-log also builds
 the image anew from its tree and writes what isn't as it was. --rebuild writes that in place of the snapshot.
 --replace-log changes one byte in an item of each kind, parses the result and puts the bytes back, and writes
 what each step changed. --layout-log does as many builds that change the sizes of items, and writes what went
 wrong in them. --replace-body and --replace-item give one item other bytes, as 0.3.1 in the snapshot,
 --insert-before, --insert-behind and --insert-into add a file or section, and --remove takes one away. All of
 them, as many as there are, go into one build, and the changed image into the output, with the log of the build
 and the effects on stdout.
 */

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <iterator>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include "../../common/basetypes.h"
#include "../../common/ustring.h"
#include "../../common/ubytearray.h"
#include "../../common/treemodel.h"
#include "../../common/treeitem.h"
#include "../../common/ffsbuilder.h"
#include "../../common/ffsparser.h"
#include "../../common/types.h"
#include "../../common/records.h"
#include "../../common/resolver.h"
#include "../../common/buildreport.h"
#include "../../common/bytereader.h"
#include "../../common/renewedhashes.h"
#include "../../common/databases.h"
#include "../../common/utility.h"
#include "layoutlog.h"
#include "replacelog.h"
#include "snapshottext.h"

#ifdef UEFITOOL_SNAPSHOT_MODELTEST
#include <memory>

#include "../modeltest/modelchecks.h"
#endif

std::string str(const UString & s)
{
#if defined(QT_CORE_LIB)
    return s.toUtf8().toStdString();
#else
    return std::string(s.toLocal8Bit(), (size_t)s.length());
#endif
}

std::string esc(const std::string & s)
{
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); i++) {
        unsigned char c = (unsigned char)s[i];
        if (c == '\\') {
            out += "\\\\";
        }
        else if (c < 0x20 || c == 0x7F) {
            char buf[8];
            snprintf(buf, sizeof(buf), "\\x%02X", c);
            out += buf;
        }
        else {
            out += (char)c;
        }
    }
    return out;
}

std::string hex(UINT64 v)
{
    char buf[32];
    snprintf(buf, sizeof(buf), "%" PRIX64 "h", v);
    return buf;
}

// Size and CRC32 of an item part
static std::string part(const UByteArray & a)
{
    if (a.isEmpty())
        return "0";
    char buf[48];
    UINT32 crc = (UINT32)crc32(0, reinterpret_cast<const Bytef*>(a.constData()), (uInt)a.size());
    snprintf(buf, sizeof(buf), "%Xh:%08X", (UINT32)a.size(), crc);
    return buf;
}

static std::string guid(const EFI_GUID & g)
{
    return str(guidToUString(g, false));
}

std::string path(const UModelIndex & index)
{
    if (!index.isValid())
        return "-";
    // An index keeps the row that its item had when it was made, but others can come in front of the item later.
    // The items around it are found by the tree itself, with the rows of now
    const TreeModel* const model = static_cast<const TreeModel*>(index.model());
    std::vector<int> rows;
    for (UModelIndex i = model->updatedIndex(&index); i.isValid(); i = i.parent())
        rows.push_back(i.row());
    std::string out;
    for (size_t k = rows.size(); k > 0; k--) {
        if (!out.empty())
            out += '.';
        out += std::to_string(rows[k - 1]);
    }
    return out;
}

static void lines(std::ostream & out, const std::string & prefix, const std::string & text)
{
    size_t start = 0;
    while (start < text.size()) {
        size_t end = text.find('\n', start);
        if (end == std::string::npos)
            end = text.size();
        out << prefix << esc(text.substr(start, end - start)) << '\n';
        start = end + 1;
    }
}

// Copies a record into its structure, false when it is not of that kind or not of its size
template <typename T> static bool decode(const ItemRecord & record, T & value)
{
    return record.kind == T::kind
        && (size_t)record.data.size() == sizeof(T)
        && ByteReader(record.data).read(0, value);
}

// A reason the printer doesn't know prints as its number, so a new one shows in the snapshots
static std::string pinReasonName(const UINT8 reason)
{
    switch (reason) {
        case PinReasons::RunsInPlace:       return "runs-in-place";
        case PinReasons::RomHole:           return "rom-hole";
        case PinReasons::FfsFixedAttribute: return "ffs-fixed-attribute";
        case PinReasons::LocatedByAddress:  return "located-by-address";
        case PinReasons::NotUnderstood:     return "not-understood";
        case PinReasons::WrittenAtRunTime:  return "written-at-run-time";
    }
    std::ostringstream o;
    o << (unsigned)reason;
    return o.str();
}

// An encoding the printer doesn't know prints as its number, so a new one shows in the snapshots
static std::string referenceEncodingName(const UINT8 encoding)
{
    if (encoding == ReferenceEncodings::PhysicalAddress)
        return "physical-address";
    if (encoding == ReferenceEncodings::AmdPhysicalAddress)
        return "amd-physical-address";
    if (encoding == ReferenceEncodings::BiosRegionAddress)
        return "bios-region-address";
    if (encoding == ReferenceEncodings::RelativeJump)
        return "relative-jump";
    if (encoding == ReferenceEncodings::StartupPage)
        return "startup-page";
    if (encoding == ReferenceEncodings::SwappedPhysicalAddress)
        return "swapped-physical-address";
    if (encoding == ReferenceEncodings::ListOffset)
        return "list-offset";
    if (encoding == ReferenceEncodings::ListEndOffset)
        return "list-end-offset";
    if (encoding == ReferenceEncodings::FlashOffset)
        return "flash-offset";
    if (encoding == ReferenceEncodings::VolumeOffset)
        return "volume-offset";
    std::ostringstream o;
    o << (unsigned)encoding;
    return o.str();
}

// Nothing for a reference without a purpose, which most are
static std::string referencePurposeName(const UINT8 purpose)
{
    switch (purpose) {
        case ReferencePurposes::Unnamed:           return std::string();
        case ReferencePurposes::ResetVector:       return " purpose=reset-vector";
        case ReferencePurposes::FitPointer:        return " purpose=fit-pointer";
        case ReferencePurposes::PeiCoreEntryPoint: return " purpose=pei-core-entry-point";
        case ReferencePurposes::BootVolume:        return " purpose=boot-volume";
        case ReferencePurposes::ApStartupCode:     return " purpose=ap-startup-code";
        case ReferencePurposes::MasterHeader:      return " purpose=master-header";
    }
    std::ostringstream o;
    o << " purpose=" << (unsigned)purpose;
    return o.str();
}

static std::string integrityMechanismName(const UINT8 mechanism)
{
    switch (mechanism) {
        case IntegrityMechanisms::BootGuardIbb:         return "boot-guard-ibb";
        case IntegrityMechanisms::BootGuardPostIbb:     return "boot-guard-post-ibb";
        case IntegrityMechanisms::BootGuardObb:         return "boot-guard-obb";
        case IntegrityMechanisms::KeyManifestSignature: return "key-manifest-signature";
        case IntegrityMechanisms::BootPolicySignature:  return "boot-policy-signature";
        case IntegrityMechanisms::MicrosoftPmda:        return "microsoft-pmda";
        case IntegrityMechanisms::AmiV1:                return "ami-v1";
        case IntegrityMechanisms::AmiV2:                return "ami-v2";
        case IntegrityMechanisms::AmiV3:                return "ami-v3";
        case IntegrityMechanisms::Phoenix:              return "phoenix";
        case IntegrityMechanisms::Insyde:               return "insyde";
        case IntegrityMechanisms::HpRanges:             return "hp-ranges";
        case IntegrityMechanisms::DellRanges:           return "dell-ranges";
        case IntegrityMechanisms::FspManifestSignature: return "fsp-manifest-signature";
        case IntegrityMechanisms::FspHash:              return "fsp-hash";
        case IntegrityMechanisms::HpSignature:          return "hp-signature";
        case IntegrityMechanisms::PfrRanges:            return "pfr-ranges";
        case IntegrityMechanisms::ControllerRanges:     return "controller-ranges";
        case IntegrityMechanisms::AcmSignature:         return "acm-signature";
        case IntegrityMechanisms::VolumeSignature:      return "volume-signature";
        case IntegrityMechanisms::FmpSignature:         return "fmp-signature";
        case IntegrityMechanisms::MeManifestSignature:  return "me-manifest-signature";
        case IntegrityMechanisms::AcmXmss:              return "acm-xmss-signature";
        case IntegrityMechanisms::MeManifestXmss:       return "me-manifest-xmss-signature";
        case IntegrityMechanisms::AptioSignature:       return "aptio-signature";
        case IntegrityMechanisms::AptioRootSignature:   return "aptio-root-signature";
        case IntegrityMechanisms::MeModuleHash:         return "me-module-hash";
        case IntegrityMechanisms::MePartitionHash:      return "me-partition-hash";
        case IntegrityMechanisms::HpTableSignature:     return "hp-table-signature";
        case IntegrityMechanisms::DellSignature:        return "dell-signature";
        case IntegrityMechanisms::ControllerHash:       return "controller-hash";
        case IntegrityMechanisms::ControllerSignature:  return "controller-signature";
        case IntegrityMechanisms::SlicSignature:        return "slic-signature";
        case IntegrityMechanisms::FasrSignature:        return "fasr-signature";
        case IntegrityMechanisms::SectionSignature:     return "section-signature";
        case IntegrityMechanisms::DescriptorHash:       return "descriptor-hash";
        case IntegrityMechanisms::PfrContentHash:       return "pfr-content-hash";
        case IntegrityMechanisms::PfrSignature:         return "pfr-signature";
        case IntegrityMechanisms::InsydeCapsuleHash:    return "insyde-capsule-hash";
        case IntegrityMechanisms::CseBootPolicyHash:    return "cse-boot-policy-hash";
        case IntegrityMechanisms::PspSignature:         return "psp-signature";
        case IntegrityMechanisms::PspKeySignature:      return "psp-key-signature";
        case IntegrityMechanisms::PspBiosSignature:     return "psp-bios-signature";
        case IntegrityMechanisms::CbfsFileHash:         return "cbfs-file-hash";
        case IntegrityMechanisms::HpHashTable:          return "hp-hash-table";
        case IntegrityMechanisms::AmiHashedRomLayout:   return "ami-hashed-rom-layout";
        case IntegrityMechanisms::LenovoTcpaBlock:      return "lenovo-tcpa-block";
        case IntegrityMechanisms::LenovoTcpaSignature:  return "lenovo-tcpa-signature";
        case IntegrityMechanisms::LenovoObbDigest:      return "lenovo-obb-digest";
        case IntegrityMechanisms::InsydeSbbDigest:      return "insyde-sbb-digest";
        case IntegrityMechanisms::AmiPackageSignature:  return "ami-package-signature";
        case IntegrityMechanisms::HpHashTableSignature: return "hp-hash-table-signature";
        case IntegrityMechanisms::VbootSignature:       return "vboot-signature";
        case IntegrityMechanisms::CbfsHeadersHash:      return "cbfs-headers-hash";
        case IntegrityMechanisms::FlashMapHash:         return "flash-map-hash";
        case IntegrityMechanisms::QualcommSegmentHash:  return "qualcomm-segment-hash";
        case IntegrityMechanisms::QualcommSignature:    return "qualcomm-signature";
        case IntegrityMechanisms::FasrVolumeHash:       return "fasr-volume-hash";
        case IntegrityMechanisms::BiosGuardSignature:   return "bios-guard-signature";
        case IntegrityMechanisms::BootGuardBsis:        return "boot-guard-bsis";
        case IntegrityMechanisms::DellVolumeHash:       return "dell-volume-hash";
    }
    std::ostringstream o;
    o << (unsigned)mechanism;
    return o.str();
}

static std::string coverageName(const UINT8 coverage)
{
    switch (coverage) {
        case ItemCoverage::Partial: return "partial";
        case ItemCoverage::Full:    return "full";
    }
    std::ostringstream o;
    o << (unsigned)coverage;
    return o.str();
}

static std::string integrityResultName(const UINT8 result)
{
    switch (result) {
        case IntegrityResults::Valid:       return "valid";
        case IntegrityResults::Invalid:     return "invalid";
        case IntegrityResults::NotVerified: return "not-verified";
    }
    std::ostringstream o;
    o << (unsigned)result;
    return o.str();
}

// Relocations the printer doesn't know print as their number, so a new value shows in the snapshots
static std::string imageRelocationsName(const UINT8 relocations)
{
    switch (relocations) {
        case ImageRelocations::None:     return "none";
        case ImageRelocations::Present:  return "present";
        case ImageRelocations::Stripped: return "stripped";
    }
    std::ostringstream o;
    o << (unsigned)relocations;
    return o.str();
}

// A cause the printer doesn't know prints as its number, so a new one shows in the snapshots
static std::string notUnderstoodCauseName(const UINT8 cause)
{
    switch (cause) {
        case NotUnderstoodCauses::AlignmentBytes: return "alignment-bytes";
        case NotUnderstoodCauses::DataPadding:    return "data-padding";
        case NotUnderstoodCauses::UnknownRegion:  return "unknown-region";
        case NotUnderstoodCauses::RecordsDropped: return "records-dropped";
        case NotUnderstoodCauses::UnknownPointer: return "unknown-pointer";
    }
    std::ostringstream o;
    o << (unsigned)cause;
    return o.str();
}

// A reason the printer doesn't know prints as its number, so a new one shows in the snapshots
static std::string recoveryPathReasonName(const UINT8 reason)
{
    switch (reason) {
        case RecoveryPathReasons::Descriptor:          return "descriptor";
        case RecoveryPathReasons::MeRegion:            return "me-region";
        case RecoveryPathReasons::ResetVectorVolume:   return "reset-vector-volume";
        case RecoveryPathReasons::Fit:                 return "fit";
        case RecoveryPathReasons::Acm:                 return "acm";
        case RecoveryPathReasons::AmdEmbeddedFirmware: return "amd-embedded-firmware";
        case RecoveryPathReasons::AmdDirectory:        return "amd-directory";
        case RecoveryPathReasons::BootBlock:           return "boot-block";
    }
    std::ostringstream o;
    o << (unsigned)reason;
    return o.str();
}

// A record of the item at index as its name and fields; a reference also shows where it leads, as the item's path
// and the offset there. A kind the printer doesn't know, or a record of the wrong size, prints as its kind number
// with the size and CRC32 of its data
static std::string recordText(const TreeModel & model, const UModelIndex & index, const ItemRecord & record)
{
    std::ostringstream o;
    VOLUME_RECORD volume;
    VOLUME_CUT_RECORD cut;
    VOLUME_USED_SPACE_RECORD usedSpace;
    VOLUME_COPY_RECORD volumeCopy;
    FILE_RECORD file;
    COMPRESSED_SECTION_RECORD compressed;
    COMPRESSED_SECTION_BODY_RECORD compressedBody;
    GUIDED_SECTION_RECORD guided;
    GUIDED_SECTION_BODY_RECORD guidedBody;
    FREEFORM_GUIDED_SECTION_RECORD freeform;
    PSP_DECOMPRESSION_RECORD pspDecompression;
    TE_IMAGE_SECTION_RECORD te;
    TE_IMAGE_BASE_TYPE_RECORD teBaseType;
    NVAR_ENTRY_RECORD nvar;
    ADDRESS_MAPPING_RECORD mapping;
    SPLIT_ITEM_RECORD splitItem;
    SPLIT_ITEM_REST_RECORD splitItemRest;
    REFERENCE_RECORD reference;
    PAD_FILE_GUID_RECORD padFileGuid;
    LAST_SECTION_PADDING_RECORD lastSectionPadding;
    PIN_RECORD pin;
    INTEGRITY_RECORD integrity;
    SIGNATURE_BLOCK_RECORD signatureBlock;
    STORED_HASH_RECORD storedHash;
    ROOT_CERTIFICATE_RECORD root;
    RECOVERY_PATH_RECORD recoveryPath;
    PE32_IMAGE_SECTION_RECORD pe32;
    IMAGE_RELOCATIONS_RECORD relocations;
    BOOT_BLOCK_COPY_RECORD bootBlock;
    PACKAGE_PART_RECORD packagePart;
    if (decode(record, volume)) {
        o
            << "volume ffsVersion="
            << (unsigned)volume.ffsVersion
            << " revision="
            << (unsigned)volume.revision
            << " emptyByte="
            << hex(volume.emptyByte)
            << " alignment="
            << hex(volume.alignment)
            << " usedSpace="
            << hex(volume.usedSpace)
            << " hasExtendedHeader="
            << (unsigned)volume.hasExtendedHeader;
        if (volume.hasExtendedHeader)
            o << " extendedHeaderGuid=" << guid(volume.extendedHeaderGuid);
        o
            << " hasAppleCrc32="
            << (unsigned)volume.hasAppleCrc32
            << " isWeakAligned="
            << (unsigned)volume.isWeakAligned;
    }
    else if (decode(record, cut))
        o << "volume-cut cutSize=" << hex(cut.cutSize);
    else if (decode(record, usedSpace))
        o << "volume-used-space usedSpace=" << hex(usedSpace.usedSpace);
    else if (decode(record, volumeCopy))
        o << "volume-copy base=" << hex(volumeCopy.base) << " relocated=" << (unsigned)volumeCopy.relocated;
    else if (decode(record, file))
        o << "file emptyByte=" << hex(file.emptyByte) << " guid=" << guid(file.guid);
    else if (decode(record, compressed))
        o
            << "compressed uncompressedSize="
            << hex(compressed.uncompressedSize)
            << " compressionType="
            << (unsigned)compressed.compressionType;
    else if (decode(record, compressedBody))
        o
            << "compressed-body algorithm="
            << (unsigned)compressedBody.algorithm
            << " dictionarySize="
            << hex(compressedBody.dictionarySize);
    else if (decode(record, guided))
        o << "guided guid=" << guid(guided.guid);
    else if (decode(record, guidedBody))
        o << "guided-body dictionarySize=" << hex(guidedBody.dictionarySize);
    else if (decode(record, freeform))
        o << "freeform guid=" << guid(freeform.guid);
    else if (decode(record, pspDecompression))
        o << "psp-decompression destination=" << hex(pspDecompression.destination);
    else if (decode(record, te))
        o
            << "te originalImageBase="
            << hex(te.originalImageBase)
            << " adjustedImageBase="
            << hex(te.adjustedImageBase);
    else if (decode(record, pe32))
        o << "pe32 imageBase=" << hex(pe32.imageBase);
    else if (decode(record, relocations))
        o << "relocations relocations=" << imageRelocationsName(relocations.relocations);
    else if (decode(record, teBaseType))
        o << "te-base-type imageBaseType=" << (unsigned)teBaseType.imageBaseType;
    else if (decode(record, nvar))
        o
            << "nvar emptyByte="
            << hex(nvar.emptyByte)
            << " isValid="
            << (unsigned)nvar.isValid
            << " next="
            << hex(nvar.next);
    else if (decode(record, mapping))
        o << "address-mapping addressDiff=" << hex(mapping.addressDiff);
    else if (decode(record, splitItem))
        o << "split-item firstSize=" << hex(splitItem.firstSize) << " restBase=" << hex(splitItem.restBase);
    else if (decode(record, splitItemRest))
        o << "split-item-rest itemBase=" << hex(splitItemRest.itemBase);
    else if (decode(record, bootBlock))
        o << "boot-block-copy offset=" << hex(bootBlock.offset) << " size=" << hex(bootBlock.size);
    else if (decode(record, packagePart))
        o << "package-part address=" << hex(packagePart.address) << " flags=" << hex(packagePart.flags);
    else if (decode(record, reference)) {
        o
            << "reference encoding="
            << referenceEncodingName(reference.encoding)
            << " field="
            << hex(reference.field)
            << " width="
            << (unsigned)reference.width
            << " value="
            << hex(reference.value)
            << " notFound="
            << (unsigned)reference.notFound
            << referencePurposeName(reference.purpose);
        if (reference.swapSize != 0)
            o << " swap=" << hex(reference.swapSize);
        if (reference.copyDistance != 0)
            o << " copyDistance=" << hex(reference.copyDistance);
        o << " target=";
        ReferenceTarget target;
        if (resolveReference(&model, index, reference, target))
            o << path(target.item) << '+' << hex(target.offset);
        else
            o << '-';
    }
    else if (decode(record, padFileGuid))
        o << "pad-file-guid guid=" << guid(padFileGuid.guid) << " count=" << padFileGuid.count;
    else if (decode(record, lastSectionPadding))
        o << "last-section-padding alignment=" << hex(lastSectionPadding.alignment);
    else if (decode(record, integrity)) {
        o
            << "integrity mechanism="
            << integrityMechanismName(integrity.mechanism)
            << " algorithm="
            << hex(integrity.algorithm)
            << " result="
            << integrityResultName(integrity.result)
            << " group="
            << integrity.group
            << " range=";
        if (integrity.size == 0)
            o << "unknown";
        else
            o << hex(integrity.offset) << '+' << hex(integrity.size);
    }
    else if (decode(record, signatureBlock)) {
        o << "signature-block group=" << signatureBlock.group;
        o << " range=" << hex(signatureBlock.offset) << '+' << hex(signatureBlock.size);
    }
    else if (decode(record, storedHash)) {
        o << "stored-hash group=" << storedHash.group << " offset=" << hex(storedHash.offset);
        o << " algorithm=" << hex(storedHash.algorithm) << " form=" << (unsigned)storedHash.form;
    }
    else if (decode(record, root)) {
        const UByteArray hash(reinterpret_cast<const char*>(root.hash), (int)sizeof(root.hash));
        o << "root-certificate signer=" << (unsigned)root.signer << " algorithm=" << hex(root.algorithm);
        o << " hash=" << hash.toHex().constData();
    }
    else if (decode(record, pin)) {
        o << "pin reason=" << pinReasonName(pin.reason);
        if (pin.reason == PinReasons::RunsInPlace)
            o << " relocations=" << imageRelocationsName(pin.detail);
        else if (pin.reason == PinReasons::NotUnderstood)
            o << " cause=" << notUnderstoodCauseName(pin.detail);
        else if (pin.detail != 0)
            o << " detail=" << (unsigned)pin.detail;
    }
    else if (decode(record, recoveryPath))
        o << "recovery-path reason=" << recoveryPathReasonName(recoveryPath.reason);
    else
        o << "kind-" << record.kind << " " << part(record.data);
    return o.str();
}

// The first line of an item, which the brute-force section repeats for each find
static void itemHead(std::ostream & out, const TreeModel & model, const UModelIndex & index)
{
    const UINT8 type = model.type(index);
    const UINT8 subtype = model.subtype(index);

    out
        << '['
        << path(index)
        << "] "
        << str(itemTypeToUString(type))
        << " / "
        << str(itemSubtypeToUString(type, subtype))
        << " | "
        << esc(str(model.name(index)));
    if (!model.text(index).isEmpty())
        out << " | " << esc(str(model.text(index)));
    out << '\n';
}

void dumpItem(std::ostream & out, const TreeModel & model, const UModelIndex & index)
{
    const TreeItem* item = static_cast<const TreeItem*>(index.internalPointer());
    itemHead(out, model, index);

    // Base is only valid for items physically present in the image, not for children of compressed ones
    const UModelIndex parent = index.parent();
    const bool hasBase = !model.compressed(index) || (parent.isValid() && !model.compressed(parent));
    const std::string base = hasBase ? hex(model.base(index)) : "-";
    out
        << "  offset="
        << hex(model.offset(index))
        << " base="
        << base
        << " compressed="
        << (unsigned)model.compressed(index);
    if (model.coverage(index) != ItemCoverage::None)
        out
            << " coverage="
            << coverageName(model.coverage(index))
            << ':'
            << integrityResultName(model.coverageResult(index));
    if (model.coverage(index) != ItemCoverage::None && model.coverageKind(index) == CoverageKinds::Hash)
        out << ":hashed";
    if (model.action(index) != Actions::NoAction)
        out << " action=" << str(actionTypeToUString(model.action(index)));
    out << '\n';

    out << "  header=" << part(item->header()) << " body=" << part(item->body()) << " tail=" << part(item->tail());
    if (!model.hasEmptyAlignmentBytes(index))
        out << " align=" << part(model.alignmentBytes(index));
    if (!model.hasEmptyUncompressedData(index))
        out << " uncompressed=" << part(model.uncompressedData(index));
    out << '\n';

    const std::vector<ItemRecord> records = model.records(index);
    for (size_t i = 0; i < records.size(); i++)
        out << "  record: " << recordText(model, index, records[i]) << '\n';
    lines(out, "  | ", str(model.info(index)));
}

static void dumpTree(std::ostream & out, const TreeModel & model, const UModelIndex & index)
{
    dumpItem(out, model, index);
    for (int i = 0; i < model.rowCount(index); i++)
        dumpTree(out, model, model.index(i, 0, index));
}

std::string messageLine(const Message & message)
{
    return '['
        + path(message.index)
        + "] "
        + str(messageLevelToUString(message.level))
        + ' '
        + str(messageNumberToUString(message.number))
        + ": "
        + esc(str(message.text));
}

static void dump(std::ostream & out, const TreeModel & model, const FfsParser & parser, USTATUS result,
                 size_t size)
{
    out << "# uefitool_snapshot v1\n# size " << hex(size) << "\n## tree\n";
    for (int i = 0; i < model.rowCount(); i++)
        dumpTree(out, model, model.index(i, 0));

    out << "## messages\n";
    const std::vector<Message> messages = parser.getMessages();
    for (size_t i = 0; i < messages.size(); i++)
        out << messageLine(messages[i]) << '\n';

    if (parser.getBruteForce()) {
        out << "## brute force\n";
        std::vector<UModelIndex> finds = parser.getBruteForceFinds();
        for (size_t i = 0; i < finds.size(); i++)
            itemHead(out, model, finds[i]);
    }

    out << "## security\n";
    lines(out, "| ", str(parser.getSecurityInfo()));

    out << "## addresses\naddressDiff=" << hex(parser.getAddressDiff()) << '\n';
    std::vector<std::pair<UModelIndex, UINT64>> diffs = parser.getIndexesAddressDiffs();
    for (size_t i = 0; i < diffs.size(); i++)
        out << '[' << path(diffs[i].first) << "] " << hex(diffs[i].second) << '\n';

    out << "## result\nparse=" << result << " (" << esc(str(errorCodeToUString(result))) << ")\n";
}

// Writes the uncompressed data of every item that has some into dir, as <path>.bin, so a search for bytes the
// image holds only compressed reads them from the same parse. dir must exist
static bool writeUnpacked(const TreeModel & model, const UModelIndex & index, const std::string & dir)
{
    if (index.isValid() && !model.hasEmptyUncompressedData(index)) {
        const UByteArray data = model.uncompressedData(index);
        std::ofstream f((dir + "/" + path(index) + ".bin").c_str(), std::ios::binary | std::ios::trunc);
        f.write(data.constData(), data.size());
        f.close(); // Writes the rest of the buffer, which can fail as well
        if (!f)
            return false;
    }
    for (int i = 0; i < model.rowCount(index); i++) {
        if (!writeUnpacked(model, model.index(i, 0, index), dir))
            return false;
    }
    return true;
}

USTATUS parseImage(FfsParser & parser, const bool bruteForce, const UByteArray & image)
{
    parser.setBruteForce(bruteForce);
    return parser.parse(image);
}

static std::multiset<std::string> messageLines(const FfsParser & parser)
{
    std::multiset<std::string> lines;
    const std::vector<Message> messages = parser.getMessages();
    for (size_t i = 0; i < messages.size(); i++)
        lines.insert(messageLine(messages[i]));
    return lines;
}

std::string buildLogLine(const BuildLogEntry & entry)
{
    return '[' + path(entry.index) + "] " + esc(str(entry.text)) + str(causesToText(entry)) + '\n';
}

// Parses an image that was built differently, and compares its messages with those of the original
static void dumpSecondParse(std::ostream & out, const FfsParser & parser, const bool bruteForce,
                            const UByteArray & built)
{
    TreeModel model;
    FfsParser secondParser(&model);
    const USTATUS result = parseImage(secondParser, bruteForce, built);
    const std::multiset<std::string> before = messageLines(parser);
    const std::multiset<std::string> after = messageLines(secondParser);
    std::vector<std::string> gone;
    std::vector<std::string> added;
    std::set_difference(before.begin(), before.end(), after.begin(), after.end(), std::back_inserter(gone));
    std::set_difference(after.begin(), after.end(), before.begin(), before.end(), std::back_inserter(added));
    out
        << "Parsed again: "
        << esc(str(errorCodeToUString(result)))
        << ", "
        << gone.size()
        << " messages gone, "
        << added.size()
        << " new\n";
    for (size_t i = 0; i < added.size(); i++)
        out << "new message: " << added[i] << '\n';
}

// How many bytes of an image a rebuild changed, and how many of them lie in no field the log calls changed
struct ImageChanges {
    size_t bytes;
    size_t bytesElsewhere;
    size_t firstElsewhere;
};

static ImageChanges compareImages(const UByteArray & image, const UByteArray & built,
                                  const std::vector<BuildLogEntry> & log)
{
    const size_t size = (size_t)image.size();
    std::vector<bool> isField(size);
    for (size_t i = 0; i < log.size(); i++) {
        for (size_t j = 0; j < log[i].written.size(); j++) {
            for (UINT64 k = log[i].written[j].first; k < log[i].written[j].second && k < size; k++)
                isField[(size_t)k] = true;
        }
    }
    ImageChanges changes = { };
    for (size_t i = 0; i < size; i++) {
        if (built.constData()[i] == image.constData()[i])
            continue;
        changes.bytes++;
        if (isField[i])
            continue;
        if (changes.bytesElsewhere == 0)
            changes.firstElsewhere = i;
        changes.bytesElsewhere++;
    }
    return changes;
}

// Calculates the hashes over the image as it is that a change of it would, so each has to come out as it is stored
static void dumpRenewableHashes(std::ostream & out, const TreeModel & model, const UByteArray & image)
{
    const std::vector<RenewableHash> hashes = renewableHashes(&model);
    if (hashes.empty())
        return;
    out << "Hashes: " << hashes.size() << " can be calculated anew\n";
    for (size_t i = 0; i < hashes.size(); i++) {
        const UModelIndex & holder = hashes[i].holder;
        const UByteArray bytes = model.header(holder) + model.body(holder) + model.tail(holder);
        const UByteArray hash = hashOver(hashes[i], image);
        if (hash.isEmpty() || bytes.mid((int)hashes[i].offset, hash.size()) != hash)
            out << "other hash: [" << path(holder) << "] " << hex(hashes[i].offset) << '\n';
    }
}

// Builds the image anew from its tree, and writes everything that isn't as it was
static void dumpBuild(std::ostream & out, const TreeModel & model, const FfsParser & parser, const bool bruteForce,
                      const UByteArray & image)
{
    FfsBuilder builder(&model);
    UByteArray built;
    const USTATUS result = builder.rebuildAll(model.index(0, 0), built);
    const std::vector<BuildLogEntry> log = builder.log();
    const bool isComparable = result == U_SUCCESS && built.size() == image.size();
    ImageChanges changes = { };
    if (isComparable)
        changes = compareImages(image, built, log);
    out << "# uefitool_snapshot build log v1\n# ";
    if (!isComparable)
        out << "Image: " << hex(built.size()) << " bytes, was " << hex(image.size());
    else if (changes.bytes == 0)
        out << "Image: the same";
    else
        out << "Image: " << changes.bytes << " bytes changed";
    if (changes.bytesElsewhere != 0)
        out
            << ", "
            << changes.bytesElsewhere
            << " of them in no field, the first at "
            << hex(changes.firstElsewhere);

    out << "\n## build\n";
    for (size_t i = 0; i < log.size(); i++)
        out << buildLogLine(log[i]);

    const BuildCounts counts = builder.counts();
    out << "## result\nbuild=" << result << " (" << esc(str(errorCodeToUString(result))) << ")\n";
    out
        << "Built: "
        << counts.volumes
        << " volumes, "
        << counts.files
        << " files, "
        << counts.sections
        << " sections, "
        << counts.others
        << " other containers\n";
    out
        << "Fields: "
        << counts.same
        << " the same, "
        << counts.changed
        << " changed, "
        << counts.kept
        << " kept\n";
    dumpRenewableHashes(out, model, image);
    if (changes.bytes != 0)
        dumpSecondParse(out, parser, bruteForce, built);
}

static bool readFile(const std::string & filePath, UByteArray & bytes)
{
    std::ifstream file(filePath.c_str(), std::ios::binary);
    if (!file) {
        std::cerr << "Can't open " << filePath << std::endl;
        return false;
    }
    const std::string content((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    if (content.size() > (size_t)INT32_MAX) {
        std::cerr << "File too large: " << filePath << std::endl;
        return false;
    }
    bytes = UByteArray(content.data(), (int32_t)content.size());
    return true;
}

static bool writeFile(const std::string & filePath, const std::string & text)
{
    std::ofstream file(filePath.c_str(), std::ios::binary | std::ios::trunc);
    file << text;
    file.close(); // Writes the rest of the buffer, which can fail as well
    if (!file)
        std::cerr << "Can't write " << filePath << std::endl;
    return !file.fail();
}

int main(int argc, char* argv[])
{
    std::string imagePath;
    std::string outPath;
    std::string guidsPath;
    std::string unpackedPath;
    std::string modelTestPath;
    std::string buildLogPath;
    std::string replaceLogPath;
    std::string layoutLogPath;
    size_t layoutCount = 0;
    std::vector<ItemCommand> itemCommands;
    std::vector<std::string> itemCommandFiles; // With the new bytes, empty for a command without any
#ifdef UEFITOOL_LEAKED_KEYS
    std::string keysPath = UEFITOOL_LEAKED_KEYS;
#else
    std::string keysPath;
#endif
    bool bruteForce = false;
    bool bruteForceWork = false;
    bool rebuild = false;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-o") && i + 1 < argc)
            outPath = argv[++i];
        else if (!strcmp(argv[i], "--brute-force"))
            bruteForce = true;
        else if (!strcmp(argv[i], "--bf-work"))
            bruteForceWork = true;
        else if (!strcmp(argv[i], "--guids") && i + 1 < argc)
            guidsPath = argv[++i];
        else if (!strcmp(argv[i], "--keys") && i + 1 < argc)
            keysPath = argv[++i];
        else if (!strcmp(argv[i], "--unpacked") && i + 1 < argc)
            unpackedPath = argv[++i];
        else if (!strcmp(argv[i], "--build-log") && i + 1 < argc) {
            i++;
            buildLogPath = argv[i];
        }
        else if (!strcmp(argv[i], "--replace-log") && i + 1 < argc) {
            i++;
            replaceLogPath = argv[i];
        }
        else if (!strcmp(argv[i], "--layout-log") && i + 2 < argc) {
            layoutCount = (size_t)std::atoi(argv[i + 1]);
            layoutLogPath = argv[i + 2];
            i += 2;
        }
        else if (itemCommandArguments(argv[i]) > 0 && i + itemCommandArguments(argv[i]) < argc) {
            const int arguments = itemCommandArguments(argv[i]);
            const ItemCommand command = { argv[i], argv[i + 1], UByteArray() };
            itemCommands.push_back(command);
            std::string file;
            if (arguments > 1)
                file = argv[i + 2];
            itemCommandFiles.push_back(file);
            i += arguments;
        }
        else if (!strcmp(argv[i], "--rebuild"))
            rebuild = true;
#ifdef UEFITOOL_SNAPSHOT_MODELTEST
        else if (!strcmp(argv[i], "--modeltest") && i + 1 < argc) {
            i++;
            modelTestPath = argv[i];
        }
#endif
        else if (argv[i][0] != '-' && imagePath.empty())
            imagePath = argv[i];
        else {
            imagePath.clear();
            break;
        }
    }
    if (imagePath.empty()) {
        std::cerr
            << "Usage: uefitool_snapshot [--brute-force] [--bf-work] [--guids guids.csv] "
               "[--keys leakedkeys.pem] [--unpacked DIR] [--build-log FILE] [--replace-log FILE] "
               "[--layout-log COUNT FILE] [--rebuild] "
               "[--replace-body PATH FILE] [--replace-item PATH FILE] [--insert-before PATH FILE] "
               "[--insert-behind PATH FILE] [--insert-into PATH FILE] [--remove PATH] "
#ifdef UEFITOOL_SNAPSHOT_MODELTEST
               "[--modeltest FILE] "
#endif
               "[-o output.txt] image"
            << std::endl;
        return 2;
    }

    // Without --guids the database stays empty, so guids.csv updates don't change snapshots
    if (!guidsPath.empty())
        initGuidDatabase(UString(guidsPath.c_str()));
    // Unlike guids.csv, the leaked keys file is read by default: it changes rarely, and the warnings it brings
    // belong in the snapshots
    if (!keysPath.empty())
        initKeyDatabase(UString(keysPath.c_str()));

    UByteArray image;
    if (!readFile(imagePath, image))
        return 2;

    TreeModel model;
#ifdef UEFITOOL_SNAPSHOT_MODELTEST
    std::unique_ptr<ModelChecks> modelChecks;
    if (!modelTestPath.empty())
        modelChecks.reset(new ModelChecks(model));
#endif
    FfsParser parser(&model);
    USTATUS result = parseImage(parser, bruteForce, image);

    // Apart from the snapshot, which stays the same with or without it
    if (bruteForceWork) {
        std::vector<std::pair<UString, UINT32>> work = parser.getBruteForceWork();
        for (size_t i = 0; i < work.size(); i++)
            std::cerr << "bf-work " << str(work[i].first) << ": " << work[i].second << '\n';
    }
    if (!unpackedPath.empty() && !writeUnpacked(model, UModelIndex(), unpackedPath)) {
        std::cerr << "Can't write the uncompressed data into " << unpackedPath << std::endl;
        return 2;
    }

#ifdef UEFITOOL_SNAPSHOT_MODELTEST
    if (modelChecks && !writeFile(modelTestPath, modelChecks->result()))
        return 2;
#endif

    std::string buildLog;
    if (rebuild || !buildLogPath.empty()) {
        std::ostringstream log;
        dumpBuild(log, model, parser, bruteForce, image);
        buildLog = log.str();
    }
    if (!buildLogPath.empty() && !writeFile(buildLogPath, buildLog))
        return 2;

    const std::vector<Message> messages = parser.getMessages();
    const ParsedImage parsed = { image, model, messages };
    if (!itemCommands.empty()) {
        UByteArray changed;
        for (size_t i = 0; i < itemCommands.size(); i++) {
            if (!itemCommandFiles[i].empty() && !readFile(itemCommandFiles[i], itemCommands[i].bytes))
                return 2;
        }
        if (!changeItems(std::cout, parsed, bruteForce, itemCommands, changed))
            return 2;
        return writeFile(outPath, std::string(changed.constData(), (size_t)changed.size())) ? 0 : 2;
    }
    if (!layoutLogPath.empty()) {
        std::ostringstream log;
        dumpLayouts(log, parsed, bruteForce, layoutCount);
        if (!writeFile(layoutLogPath, log.str()))
            return 2;
    }
    if (!replaceLogPath.empty()) {
        std::ostringstream log;
        dumpReplacements(log, parsed, bruteForce);
        if (!writeFile(replaceLogPath, log.str()))
            return 2;
    }

    std::ostringstream out;
    if (rebuild)
        out << buildLog;
    else
        dump(out, model, parser, result, (size_t)image.size());
    if (outPath.empty() || outPath == "-") {
        std::cout << out.str();
        return 0;
    }
    if (!writeFile(outPath, out.str()))
        return 2;
    return 0;
}
