/* qualcomm_image.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The ELF files that Qualcomm's boot loaders are kept in.
 */

#include "qualcomm_image.h"

#include <algorithm>
#include <cstring>

#include "../../certificates.h"
#include "../../iteminfo.h"
#include "../../parsercontext.h"
#include "../../rawarea.h"
#include "../../records.h"
#include "../../types.h"
#include "../../utility.h"
#include "../formats.h"
#include "qualcomm_hash_segment.h"

namespace {

// Segments whose data overlaps, and their data as a whole
struct SegmentGroup {
    UINT32 offset;
    UINT32 end;
    std::vector<ElfSegment> members;

    bool isHashSegment() const { return members.size() == 1 && members[0].kind() == QualcommSegments::Hashes; }
};

// The hash of a segment in the table, and what came out for it
struct SegmentHash {
    UINT32 number;     // Of the segment
    ItemRange covered; // In the file
    UINT32 place;      // In the hash segment
    UINT8 result;
    std::string stored;
    std::string computed;
};

struct ImageHashes {
    size_t group; // Of the segment with them, or the number of all groups
    bool hasTable;
    QualcommHashSegment segment;
    std::vector<SegmentHash> hashes;
    QualcommSignatureCheck vendors;
    QualcommSignatureCheck qualcomms;
};
}

bool ElfFile::hasHashes() const
{
    for (size_t i = 0; i < segments.size(); i++) {
        if (segments[i].kind() == QualcommSegments::Hashes && segments[i].size != 0)
            return true;
    }
    return false;
}

static bool isOwnHeaders(const ElfFile & file, const ElfSegment & segment)
{
    return segment.offset == 0 && segment.size == file.headersSize;
}

template <typename SEGMENT>
static bool readSegment(const ByteReader & reader, const UINT64 fileOffset, const UINT64 entryOffset,
                        ElfSegment & segment)
{
    SEGMENT entry;
    if (!reader.read(entryOffset, entry))
        return false;
    segment.flags = entry.Flags;
    segment.offset = 0;
    segment.size = 0;
    segment.address = entry.PhysicalAddress;
    segment.memorySize = entry.MemorySize;
    if (entry.FileSize == 0)
        return true;
    if (entry.Offset > UINT32_MAX || !reader.fits(fileOffset + entry.Offset, entry.FileSize))
        return false;
    segment.offset = (UINT32)entry.Offset;
    segment.size = (UINT32)entry.FileSize;
    return true;
}

template <typename HEADER, typename SEGMENT>
static bool readElf(const ByteReader & reader, const UINT32 offset, ElfFile & file)
{
    HEADER header;
    if (!reader.read(offset, header)
        || header.SegmentSize != sizeof(SEGMENT)
        || header.SegmentCount == 0
        || header.SegmentCount > MAX_ELF_SEGMENTS)
        return false;
    const UINT64 listSize = header.SegmentCount * sizeof(SEGMENT);
    if (header.SegmentsOffset > UINT32_MAX
        || header.SegmentsOffset < sizeof(header)
        || !reader.fits((UINT64)offset + header.SegmentsOffset, listSize))
        return false;
    file.machine = header.Machine;
    file.entryPoint = header.EntryPoint;
    file.headersSize = (UINT32)(header.SegmentsOffset + listSize);
    file.size = file.headersSize;
    file.segments.clear();
    UINT64 dataSize = 0;
    for (UINT32 i = 0; i < header.SegmentCount; i++) {
        ElfSegment segment = { };
        segment.number = i;
        const UINT64 entryOffset = (UINT64)offset + header.SegmentsOffset + i * sizeof(SEGMENT);
        if (!readSegment<SEGMENT>(reader, offset, entryOffset, segment))
            return false;
        // An ordinary program is loaded with its headers. Qualcomm's files have a segment for them alone
        const bool startsInHeaders = segment.size != 0 && segment.offset < file.headersSize;
        if (startsInHeaders && !isOwnHeaders(file, segment))
            return false;
        file.size = std::max(file.size, segment.offset + segment.size);
        dataSize += segment.size;
        file.segments.push_back(segment);
    }
    return dataSize <= (UINT64)file.size * MAX_ELF_DATA_RATIO;
}

bool readElfFile(const ByteReader & reader, const UINT32 offset, ElfFile & file)
{
    ELF_IDENTIFIER identifier;
    if (!reader.read(offset, identifier)
        || identifier.Signature != ELF_SIGNATURE
        || identifier.Encoding != ELF_LITTLE_ENDIAN
        || identifier.Version != ELF_VERSION)
        return false;
    file.is64 = identifier.Class == ELF_CLASS_64;
    if (file.is64)
        return readElf<ELF64_HEADER, ELF64_SEGMENT>(reader, offset, file);
    return identifier.Class == ELF_CLASS_32 && readElf<ELF32_HEADER, ELF32_SEGMENT>(reader, offset, file);
}

UINT32 qualcommImageSize(RawAreaSearch & search, const UINT32 offset)
{
    ElfFile file;
    if (!readElfFile(search.reader, offset, file))
        return 0;
    // A boot loader can be several files, and the first one of them can lack the hashes
    ElfFile next;
    if (file.hasHashes() || (readElfFile(search.reader, offset + file.size, next) && next.hasHashes()))
        return file.size;
    return 0;
}

static bool liesInFront(const ElfSegment & first, const ElfSegment & second)
{
    if (first.offset != second.offset)
        return first.offset < second.offset;
    return first.number < second.number;
}

static bool hasSmallerNumber(const ElfSegment & first, const ElfSegment & second)
{
    return first.number < second.number;
}

// The segments with data in the order of the file, but for the one of its headers
static std::vector<SegmentGroup> groupsOf(const ElfFile & file)
{
    std::vector<ElfSegment> segments;
    for (size_t i = 0; i < file.segments.size(); i++) {
        if (file.segments[i].size != 0 && !isOwnHeaders(file, file.segments[i]))
            segments.push_back(file.segments[i]);
    }
    std::sort(segments.begin(), segments.end(), liesInFront);
    std::vector<SegmentGroup> groups;
    for (size_t i = 0; i < segments.size(); i++) {
        const UINT32 end = segments[i].offset + segments[i].size;
        if (groups.empty() || segments[i].offset >= groups.back().end) {
            const SegmentGroup group = { segments[i].offset, end, std::vector<ElfSegment>() };
            groups.push_back(group);
        }
        groups.back().end = std::max(groups.back().end, end);
        groups.back().members.push_back(segments[i]);
    }
    for (size_t i = 0; i < groups.size(); i++)
        std::sort(groups[i].members.begin(), groups[i].members.end(), hasSmallerNumber);
    return groups;
}

// Segment 3, or Segments 4, 5 and 6
static UString nameOf(const SegmentGroup & group)
{
    static const size_t maxListed = 4;
    const std::vector<ElfSegment> & members = group.members;
    if (members.size() == 1)
        return usprintf("Segment %u", members[0].number);
    UString name = usprintf("Segments %u", members[0].number);
    const size_t listed = std::min(members.size(), maxListed) - 1;
    for (size_t i = 1; i < listed; i++)
        name += usprintf(", %u", members[i].number);
    if (members.size() > maxListed)
        return name + usprintf(" and %u more", (UINT32)(members.size() - listed));
    return name + usprintf(" and %u", members.back().number);
}

// Where the data of a group is loaded to. Returns false when its segments don't agree on that
static bool addressOf(const SegmentGroup & group, UINT64 & address)
{
    for (size_t i = 0; i < group.members.size(); i++) {
        const ElfSegment & segment = group.members[i];
        const UINT64 start = segment.address - (segment.offset - group.offset);
        if (i != 0 && start != address)
            return false;
        address = start;
    }
    return true;
}

static std::string textOf(const UByteArray & bytes)
{
    return std::string(bytes.constData(), (size_t)bytes.size());
}

static QualcommSignatureCheck skippedSignature(const ItemRange & signature)
{
    QualcommSignatureCheck check = { };
    check.isSigned = signature.size != 0;
    check.result = IntegrityResults::NotVerified;
    check.chainResult = IntegrityResults::NotVerified;
    check.reason = "there are too many images";
    return check;
}

// The table also has places for its own segment and for those without data, which say nothing
static ImageHashes verifySegments(ParserContext & context, const UByteArray & data, const ElfFile & file,
                                  const std::vector<SegmentGroup> & groups)
{
    ImageHashes found = { };
    size_t own = 0;
    while (own < groups.size() && !groups[own].isHashSegment())
        own++;
    found.group = own;
    if (own == groups.size())
        return found;
    const UByteArray segment = data.mid((int)groups[own].offset, (int)(groups[own].end - groups[own].offset));
    found.hasTable = readQualcommHashSegment(segment, file.segments.size(), found.segment);
    if (!found.hasTable)
        return found;
    const UINT32 hashSize = found.segment.hashSize;
    for (size_t i = 0; i < file.segments.size(); i++) {
        const ElfSegment & covered = file.segments[i];
        if (covered.size == 0 || covered.kind() == QualcommSegments::Hashes)
            continue;
        SegmentHash hash = { };
        hash.number = covered.number;
        hash.covered.offset = covered.offset;
        hash.covered.size = covered.size;
        hash.place = found.segment.table.offset + (UINT32)i * hashSize;
        hash.result = IntegrityResults::NotVerified;
        if (context.takeHashingBudget(covered.size)) {
            const UByteArray bytes = data.mid((int)covered.offset, (int)covered.size);
            hash.stored = textOf(segment.mid((int)hash.place, (int)hashSize));
            hash.computed = textOf(hashOf(found.segment.algorithm, bytes));
            hash.result = integrityResultOf(hash.stored == hash.computed);
        }
        found.hashes.push_back(hash);
    }
    if (context.verifiedQualcommImages == MAX_VERIFIED_QUALCOMM_IMAGES) {
        found.vendors = skippedSignature(found.segment.vendor.signature);
        found.qualcomms = skippedSignature(found.segment.qualcomm.signature);
        return found;
    }
    context.verifiedQualcommImages++;
    found.vendors = verifyQualcommSignature(segment, found.segment, true);
    found.qualcomms = verifyQualcommSignature(segment, found.segment, false);
    return found;
}

static void addHashLine(const char* label, const SegmentHash & hash, ItemInfo & info)
{
    if (hash.result == IntegrityResults::NotVerified)
        info.notVerified(label, "there is too much to hash");
    else
        info.hash(label, hash.stored, hash.computed);
}

// What came out for the segments of an item
static UString hashInfoOf(const std::vector<ElfSegment> & members, const ImageHashes & found)
{
    ItemInfo info;
    for (size_t i = 0; i < members.size(); i++) {
        for (size_t j = 0; j < found.hashes.size(); j++) {
            if (found.hashes[j].number != members[i].number)
                continue;
            UString label("Hash");
            if (members.size() != 1)
                label = usprintf("Hash of segment %u", members[i].number);
            addHashLine(label.toLocal8Bit(), found.hashes[j], info);
        }
    }
    return info.toString();
}

static const char* schemeName(const UINT8 scheme)
{
    switch (scheme) {
        case CertificateSchemes::RsaPkcs1Sha256: return "RSA PKCS#1 with IDs, SHA-256";
        case CertificateSchemes::RsaPssSha256:   return "RSA PSS with SHA-256";
        case CertificateSchemes::EcdsaSha384:    return "ECDSA P-384 with SHA-384";
        default:                                 return "unknown";
    }
}

static std::string labelOf(const char* whose, const char* what)
{
    return std::string(whose) + "'s " + what;
}

static void addSignatureInfo(const char* whose, const QualcommSignatureCheck & check, ItemInfo & info)
{
    const std::string signature = labelOf(whose, "signature");
    if (check.result == IntegrityResults::NotVerified)
        info.notVerified(signature.c_str(), check.reason);
    else
        info.result(signature.c_str(), check.result == IntegrityResults::Valid);
    if (check.rootHash.isEmpty())
        return; // No certificate was read
    const std::string certificates = labelOf(whose, "certificates");
    if (check.chainResult == IntegrityResults::NotVerified)
        info.notVerified(certificates.c_str(), "the kind of a key isn't known");
    else
        info.result(certificates.c_str(), check.chainResult == IntegrityResults::Valid);
    if (!check.signer.isEmpty())
        info.names(labelOf(whose, "signer").c_str(), std::vector<UString>(1, check.signer));
    info.text(labelOf(whose, "scheme").c_str(), UString(schemeName(check.scheme)));
    const char* hashLabel = "root certificate hash";
    if (check.rootMissing) {
        info.text(labelOf(whose, "root certificate").c_str(), UString("not in the file"));
        hashLabel = "last certificate hash";
    }
    info.text(labelOf(whose, hashLabel).c_str(), hexBytes(textOf(check.rootHash)));
}

static UString signaturesInfo(const ImageHashes & found)
{
    ItemInfo info;
    if (found.vendors.isSigned)
        addSignatureInfo("Vendor", found.vendors, info);
    else
        info.text("Vendor's signature", UString("none"));
    if (found.qualcomms.isSigned)
        addSignatureInfo("Qualcomm", found.qualcomms, info);
    return info.toString();
}

static UString hashSegmentInfo(const ImageHashes & found)
{
    ItemInfo info;
    if (!found.hasTable) {
        info.notVerified("Hashes", "no known version or no table that fits");
        return info.toString();
    }
    const QualcommHashSegment & segment = found.segment;
    const bool isShort = segment.algorithm == TCG_HASH_ALGORITHM_ID_SHA256;
    const char* const algorithm = isShort ? "SHA-256" : "SHA-384";
    info.number("Version", segment.version);
    info.text("Hash algorithm", UString(algorithm));
    const UString name = qualcommSoftwareName(segment.softwareId);
    if (segment.hasSoftwareId && !name.isEmpty())
        info.named("Software ID", segment.softwareId, name);
    else if (segment.hasSoftwareId)
        info.hex("Software ID", segment.softwareId);
    const QualcommTarget & target = segment.target;
    if (!target.isKnown)
        return info.toString();
    if (target.vendorId != 0)
        info.hex("Vendor ID", target.vendorId);
    if (target.productId != 0)
        info.hex("Product ID", target.productId);
    info.number("Anti-rollback version", target.rollbackVersion);
    if (target.serialNumbers != 0)
        info.text("Serial numbers", usprintf("%u, not shown", target.serialNumbers));
    return info.toString();
}

static UString infoOf(const SegmentGroup & group)
{
    ItemInfo info;
    if (group.members.size() == 1) {
        const ElfSegment & segment = group.members[0];
        info.hex("Flags", segment.flags, 8);
        info.hex("Load address", segment.address);
        if (segment.memorySize != segment.size)
            info.hex("Size in memory", segment.memorySize);
        return info.toString();
    }
    for (size_t i = 0; i < group.members.size(); i++) {
        const ElfSegment & segment = group.members[i];
        const UString label = usprintf("Segment %u", segment.number);
        info.text(label.toLocal8Bit(), usprintf("%Xh bytes at %" PRIX64 "h", segment.size, segment.address));
    }
    return info.toString();
}

static UString machineName(const UINT16 machine)
{
    switch (machine) {
        case ELF_MACHINE_ARM:     return UString("Arm");
        case ELF_MACHINE_HEXAGON: return UString("Hexagon");
        case ELF_MACHINE_AARCH64: return UString("AArch64");
        case ELF_MACHINE_RISCV:   return UString("RISC-V");
        default:                  return UString("unknown");
    }
}

static UString infoOf(const ElfFile & file)
{
    ItemInfo info;
    const char* const className = file.is64 ? "64-bit" : "32-bit";
    info.text("Class", UString(className));
    info.named("Machine", file.machine, machineName(file.machine));
    info.hex("Entry point", file.entryPoint);
    info.number("Segments", file.segments.size());
    // Those without data have no item of their own
    for (size_t i = 0; i < file.segments.size(); i++) {
        const ElfSegment & segment = file.segments[i];
        if (segment.size != 0)
            continue;
        UString text("no data");
        if (segment.memorySize != 0)
            text += usprintf(", %" PRIX64 "h bytes at %" PRIX64 "h", segment.memorySize, segment.address);
        info.text(usprintf("Segment %u", segment.number).toLocal8Bit(), text);
    }
    return info.toString();
}

static void addSignatureRecords(ParserContext & context, const UModelIndex & hashSegment,
                                const ImageHashes & found, const bool isVendors)
{
    const QualcommSignatureCheck & check = isVendors ? found.vendors : found.qualcomms;
    const QualcommHashSegment & hashes = found.segment;
    const QualcommSigner & signer = isVendors ? hashes.vendor : hashes.qualcomm;
    if (!check.isSigned)
        return;
    // A signature is only as good as the certificates of its key
    UINT8 result = check.result;
    if (result == IntegrityResults::Valid || check.chainResult == IntegrityResults::Invalid)
        result = check.chainResult;
    const bool isCurve = check.scheme == CertificateSchemes::EcdsaSha384;
    const UINT16 algorithm = isCurve ? TCG_HASH_ALGORITHM_ID_SHA384 : TCG_HASH_ALGORITHM_ID_SHA256;
    const UINT32 base = context.model->base(hashSegment);
    // The parts up to the table lie behind each other. Only the metadata of the other signer isn't covered
    std::vector<ItemRange> covered;
    const ItemRange front = { 0, hashes.commonMetadata.offset + hashes.commonMetadata.size };
    const ItemRange parts[] = { front, signer.metadata, hashes.table };
    for (size_t i = 0; i < sizeof(parts) / sizeof(parts[0]); i++) {
        if (parts[i].size == 0)
            continue;
        if (!covered.empty() && covered.back().offset + covered.back().size == parts[i].offset)
            covered.back().size += parts[i].size;
        else
            covered.push_back(parts[i]);
    }
    context.integrityGroups++;
    for (size_t i = 0; i < covered.size(); i++)
        context.addIntegrity(hashSegment, IntegrityMechanisms::QualcommSignature, algorithm, result,
                             context.integrityGroups, base + covered[i].offset, covered[i].size);
    const UINT32 end = signer.certificates.offset + signer.certificates.size;
    context.addSignatureBlock(hashSegment, base + signer.signature.offset, base + end);

    ROOT_CERTIFICATE_RECORD root = { };
    if (check.rootHash.isEmpty() || (size_t)check.rootHash.size() > sizeof(root.hash))
        return;
    root.algorithm = hashes.algorithm;
    root.signer = CertificateSigners::Qualcomm;
    if (isVendors)
        root.signer = CertificateSigners::Vendor;
    memcpy(root.hash, check.rootHash.constData(), (size_t)check.rootHash.size());
    (void)context.addRecord(hashSegment, root);
}

static void addSignatureMessages(ParserContext & context, const UModelIndex & hashSegment,
                                 const ImageHashes & found)
{
    const QualcommSignatureCheck* const checks[] = { &found.vendors, &found.qualcomms };
    static const char* const invalid[] = { "Vendor's signature of the hashes is invalid",
                                           "Qualcomm's signature of the hashes is invalid" };
    static const char* const rootless[] = { "Certificates of the vendor's signature don't lead to its root",
                                            "Certificates of Qualcomm's signature don't lead to its root" };
    for (size_t i = 0; i < sizeof(checks) / sizeof(checks[0]); i++) {
        if (checks[i]->result == IntegrityResults::Invalid)
            context.msgError(QualcommMessages::SignatureInvalid, UString(invalid[i]), hashSegment);
        if (checks[i]->chainResult == IntegrityResults::Invalid)
            context.msgError(QualcommMessages::CertificatesInvalid, UString(rootless[i]), hashSegment);
    }
}

// Only what lies in the image as it is can be told by its place there
static void addHashRecords(ParserContext & context, const UModelIndex & image, const UModelIndex & hashSegment,
                           const ImageHashes & found)
{
    if (!context.model->inImage(image))
        return;
    const UINT32 base = context.model->base(image);
    for (size_t i = 0; i < found.hashes.size(); i++) {
        const SegmentHash & hash = found.hashes[i];
        context.integrityGroups++;
        context.addIntegrity(hashSegment, IntegrityMechanisms::QualcommSegmentHash, found.segment.algorithm,
                             hash.result, context.integrityGroups, base + hash.covered.offset, hash.covered.size);
        context.addStoredHash(hashSegment, context.integrityGroups, found.segment.algorithm, hash.place,
                              StoredHashForms::Plain);
    }
    addSignatureRecords(context, hashSegment, found, true);
    addSignatureRecords(context, hashSegment, found, false);
}

// No real file has more than one segment with hashes, so only the first one counts
static UString otherHashSegmentInfo()
{
    ItemInfo info;
    info.notVerified("Hash", "the file has another segment with hashes");
    return info.toString();
}

static void parseSegments(ParserContext & context, const UByteArray & data,
                          const std::vector<SegmentGroup> & groups, const size_t number, const ImageHashes & found,
                          const UModelIndex & image)
{
    TreeModel* model = context.model;
    const SegmentGroup & group = groups[number];
    const bool isHashSegment = number == found.group;
    const bool isOtherHashSegment = group.isHashSegment() && !isHashSegment;
    const UINT8 type = isHashSegment ? Types::QualcommHashSegment : Types::ElfSegment;
    UString hashInfo = isHashSegment ? hashSegmentInfo(found) : hashInfoOf(group.members, found);
    if (isHashSegment && found.hasTable)
        hashInfo += signaturesInfo(found);
    if (isOtherHashSegment)
        hashInfo = otherHashSegmentInfo();
    const UByteArray body = data.mid((int)group.offset, (int)(group.end - group.offset));
    const UModelIndex index = model->addItem(group.offset, type, 0, nameOf(group), UString(),
                                             infoOf(group) + hashInfo, UByteArray(), body, UByteArray(), image);
    if (isHashSegment) {
        addHashRecords(context, image, index, found);
        addSignatureMessages(context, index, found);
        return;
    }
    if (isOtherHashSegment)
        context.msgWarning(QualcommMessages::SecondHashSegment,
                           nameOf(group) + UString(" is a second one with hashes, and no hash covers it"), index);
    UINT64 address = 0;
    if (addressOf(group, address)) {
        ADDRESS_MAPPING_RECORD mappingRecord = { };
        mappingRecord.addressDiff = address;
        model->addRecord(index, mappingRecord);
    }
    (void)parseRawArea(context, index);
}

USTATUS parseQualcommImage(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                           const UModelIndex & parent)
{
    ElfFile file;
    const ByteReader reader(data);
    if (!readElfFile(reader, 0, file))
        return U_INVALID_PARAMETER;
    TreeModel* model = context.model;
    const char* const name = file.hasHashes() ? "Qualcomm image" : "ELF file";
    const std::vector<SegmentGroup> groups = groupsOf(file);
    const ImageHashes found = verifySegments(context, data, file, groups);
    UString text;
    if (found.segment.hasSoftwareId)
        text = qualcommSoftwareName(found.segment.softwareId);
    const UModelIndex index = model->addItem(localOffset, Types::QualcommImage, 0, UString(name), text,
                                             infoOf(file), UByteArray(), data, UByteArray(), parent);
    std::vector<ElfSegment> headers;
    for (size_t i = 0; i < file.segments.size(); i++) {
        if (isOwnHeaders(file, file.segments[i]))
            headers.push_back(file.segments[i]);
    }
    model->addItem(0, Types::ElfHeaders, 0, UString("ELF headers"), UString(), hashInfoOf(headers, found),
                   UByteArray(), data.left((int)file.headersSize), UByteArray(), index);
    for (size_t i = 0; i < groups.size(); i++)
        parseSegments(context, data, groups, i, found, index);
    for (size_t i = 0; i < found.hashes.size(); i++) {
        if (found.hashes[i].result == IntegrityResults::Invalid)
            context.msgError(QualcommMessages::SegmentHashInvalid,
                             usprintf("Hash of segment %u is invalid", found.hashes[i].number), index);
    }
    parseGaps(context, index);
    return U_SUCCESS;
}
