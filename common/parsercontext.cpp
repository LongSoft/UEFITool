/* parsercontext.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 What the parsers of all formats share.
 */

#include "parsercontext.h"

#include <algorithm>

#include "bytereader.h"
#include "formats/uefi/uefi_pe.h"
#include "messages.h"
#include "rawarea.h"
#include "resolver.h"
#include "types.h"
#include "utility.h"

void ParserContext::reset(const UByteArray & image)
{
    openedImage = image;
    imageState = ImageState();
    securityInfo = "";
    bootGuardKeys.clear();
    pfrRootKeyHash = UByteArray();
    pfrRootKeyHashAlgorithm = 0;
    itemsToVerify.clear();
    controllerKeys.clear();
    hashingBudget = (UINT64)image.size() * MAX_HASHED_IMAGE_SIZES;
    unpackedBlocks = 0;
    verifiedAcms = 0;
    verifiedVolumes = 0;
    verifiedManifests = 0;
    protectedRanges.clear();
    ibbHashes.clear();
    deferredReferences.clear();
    flashAreas.clear();
    builtModules.clear();
    integrityGroups = 0;
    integrityRefusedSources.clear();
    unrecordedRanges.clear();
    bruteForceImageBodies.clear();
    bruteForceFileFacts.clear();
    bruteForceImages.clear();
}

UString ParserContext::flashAreaAt(const UINT32 offset, UINT32 & end) const
{
    std::map<UINT32, UString>::const_iterator next = flashAreas.upper_bound(offset);
    end = next == flashAreas.end() ? UINT32_MAX : next->first;
    if (next == flashAreas.begin())
        return UString();
    --next;
    return next->second;
}

bool ParserContext::nestedTooDeep(const UModelIndex & index)
{
    int level = 0;
    for (UModelIndex current = index; current.isValid(); current = current.parent()) {
        if (++level > FFS_PARSER_MAX_NESTING_LEVEL) {
            msgWarning(ImageMessages::NestedTooDeep,
                       usprintf("Items are nested more than %d levels deep, contents are not parsed",
                                FFS_PARSER_MAX_NESTING_LEVEL),
                       index);
            return true;
        }
    }
    return false;
}

void ParserContext::verifyLater(const UINT8 list, const UModelIndex & index)
{
    itemsToVerify[list].push_back(index);
}

void ParserContext::addControllerKey(const std::string & key, const UModelIndex & index)
{
    for (size_t i = 0; i < controllerKeys.size(); i++) {
        if (controllerKeys[i].first == key)
            return;
    }
    if (controllerKeys.size() < MAX_CONTROLLER_PUBLIC_KEYS)
        controllerKeys.push_back(std::make_pair(key, index));
}

bool ParserContext::takeHashingBudget(const UINT64 size)
{
    if (size > hashingBudget)
        return false;
    hashingBudget -= size;
    return true;
}

bool ParserContext::mayUnpack(const UModelIndex & index)
{
    if (unpackedBlocks == MAX_UNPACKED_BLOCKS)
        msgWarning(RawAreaMessages::TooMuchPackedData,
                   UString("Too many blocks of packed vendor data, the rest isn't searched"), index);
    const bool allowed = unpackedBlocks < MAX_UNPACKED_BLOCKS;
    unpackedBlocks++;
    return allowed;
}

bool ParserContext::mayUnpack(const UModelIndex & index, const UINT64 unpackedSize)
{
    if (takeHashingBudget(unpackedSize))
        return true;
    if (!unpackingStopped)
        msgWarning(RawAreaMessages::TooMuchUnpackedData,
                   UString("Packed data unpacks to too much, the rest isn't searched"), index);
    unpackingStopped = true;
    return false;
}

void ParserContext::setUnpackedData(const UModelIndex & index, const UByteArray & unpacked)
{
    model->setUncompressedData(index, unpacked);
    model->setCompressed(index, true);
}

static bool isPeImage(const UByteArray & data)
{
    const ByteReader reader(data);
    EFI_IMAGE_DOS_HEADER dosHeader;
    EFI_IMAGE_PE_HEADER peHeader;
    if (!reader.read(0, dosHeader) || dosHeader.e_magic != EFI_IMAGE_DOS_SIGNATURE)
        return false;
    return reader.read(dosHeader.e_lfanew, peHeader) && peHeader.Signature == EFI_IMAGE_PE_SIGNATURE;
}

void ParserContext::searchUnpackedData(const UModelIndex & index)
{
    // Vendors pack whole programs too, such as a driver or one that the firmware installs into the OS. Such a one
    // becomes an item of its own, as it would in a raw section
    const UByteArray unpacked = model->uncompressedData(index);
    if (isPeImage(unpacked)) {
        parseExecutable(*this, unpacked, model->headerSize(index), index);
        return;
    }
    parseRawArea(*this, index);
    if (model->rowCount(index) > 0)
        return;
    // Unpacked data are made at run time and have no place in the flash, so the padding fixes nothing above it
    model->addItem(model->headerSize(index), Types::Padding, getPaddingType(unpacked), UString("Padding"),
                   UString(), UString(), UByteArray(), unpacked, UByteArray(), Movable, index);
}

void ParserContext::parseUnpackedData(const UModelIndex & index, const UByteArray & unpacked)
{
    setUnpackedData(index, unpacked);
    if (mayUnpack(index))
        searchUnpackedData(index);
}

void ParserContext::deferReference(const UModelIndex & source, const UINT32 field, const UINT8 width,
                                   const UINT64 value, const UINT8 encoding)
{
    REFERENCE_RECORD referenceRecord = { };
    referenceRecord.value = value;
    referenceRecord.field = field;
    referenceRecord.width = width;
    referenceRecord.encoding = encoding;
    deferredReferences.push_back(std::make_pair(source, referenceRecord));
}

UINT8 ParserContext::addressEncoding(const UModelIndex & index) const
{
    for (UModelIndex parent = model->parent(index); parent.isValid(); parent = model->parent(parent)) {
        if (model->type(parent) == Types::Image && model->subtype(parent) == Subtypes::AmdImage)
            return ReferenceEncodings::AmdPhysicalAddress;
    }
    return ReferenceEncodings::PhysicalAddress;
}

void ParserContext::deferFlashOffsetReference(const UModelIndex & source, const UINT32 field, const UINT32 offset)
{
    const UINT8 encoding = addressEncoding(source);
    if (encoding == ReferenceEncodings::AmdPhysicalAddress)
        deferReference(source, field, sizeof(offset), offset, encoding);
}

void ParserContext::addPin(const UModelIndex & index, const UINT8 reason, const UINT8 detail)
{
    if (!model->hasFixedAddress(index))
        return;
    const std::vector<ItemRecord> pins = model->records(index, RecordKinds::Pin);
    for (size_t i = 0; i < pins.size(); i++) {
        PIN_RECORD pinRecord = { };
        if (ByteReader(pins[i].data).read(0, pinRecord)
            && pinRecord.reason == reason
            && pinRecord.detail == detail)
            return;
    }
    PIN_RECORD pinRecord = { };
    pinRecord.reason = reason;
    pinRecord.detail = detail;
    model->addRecord(index, pinRecord);
}

// Image parsers run inside files and sections only in brute-force mode, so an item below an image below one of
// them lies in an image that mode found
static bool inImageInFile(const TreeModel* model, const UModelIndex & index)
{
    bool imageSeen = false;
    for (UModelIndex above = model->parent(index); above.isValid(); above = model->parent(above)) {
        const UINT8 type = model->type(above);
        if (type == Types::Image)
            imageSeen = true;
        else if (imageSeen && (type == Types::File || type == Types::Section))
            return true;
    }
    return false;
}

void ParserContext::addRecoveryPath(const UModelIndex & index, const UINT8 reason)
{
    // An image brute-force mode found in a file is not the platform's layout, so nothing in it is on the path
    if (!index.isValid() || inImageInFile(model, index))
        return;
    const std::vector<ItemRecord> recoveryPaths = model->records(index, RecordKinds::RecoveryPath);
    for (size_t i = 0; i < recoveryPaths.size(); i++) {
        RECOVERY_PATH_RECORD recoveryPathRecord = { };
        if (ByteReader(recoveryPaths[i].data).read(0, recoveryPathRecord) && recoveryPathRecord.reason == reason)
            return;
    }
    RECOVERY_PATH_RECORD recoveryPathRecord = { };
    recoveryPathRecord.reason = reason;
    (void)addRecord(index, recoveryPathRecord);
}

bool ParserContext::addReference(const UModelIndex & source, const UINT32 field, const UINT8 width,
                                 const UINT64 value, const UINT8 encoding, const UINT8 purpose)
{
    REFERENCE_RECORD referenceRecord = { };
    referenceRecord.value = value;
    referenceRecord.field = field;
    referenceRecord.width = width;
    referenceRecord.encoding = encoding;
    referenceRecord.purpose = purpose;
    ReferenceTarget target;
    referenceRecord.notFound = !resolveReference(model, source, referenceRecord, target);
    return addRecord(source, referenceRecord);
}

// Called for a record that doesn't fit: the item's last place goes to a pin, as the builder can't update facts
// it doesn't know, so the item stays where it is. Only the first record left out finds that place free
void ParserContext::dropRecord(const UModelIndex & index)
{
    if (model->recordCount(index) != MAX_ITEM_RECORDS - 1)
        return;
    addPin(index, PinReasons::NotUnderstood, NotUnderstoodCauses::RecordsDropped);
    msgWarning(ImageMessages::TooManyRecords,
               UString("Too many records for one item, the rest are left out and the item stays where it is"),
               index);
}

// The name of a mechanism in messages
static UString integrityMechanismName(const UINT8 mechanism)
{
    switch (mechanism) {
        case IntegrityMechanisms::BootGuardIbb:         return UString("Boot Guard IBB");
        case IntegrityMechanisms::BootGuardPostIbb:     return UString("Boot Guard post-IBB");
        case IntegrityMechanisms::BootGuardObb:         return UString("Boot Guard OBB");
        case IntegrityMechanisms::KeyManifestSignature: return UString("Key Manifest signature");
        case IntegrityMechanisms::BootPolicySignature:  return UString("Boot Policy signature");
        case IntegrityMechanisms::MicrosoftPmda:        return UString("Microsoft PMDA");
        case IntegrityMechanisms::AmiV1:                return UString("AMI v1");
        case IntegrityMechanisms::AmiV2:                return UString("AMI v2");
        case IntegrityMechanisms::AmiV3:                return UString("AMI v3");
        case IntegrityMechanisms::Phoenix:              return UString("Phoenix");
        case IntegrityMechanisms::Insyde:               return UString("Insyde");
        case IntegrityMechanisms::HpRanges:             return UString("HP signed ranges");
        case IntegrityMechanisms::DellRanges:           return UString("Dell hashed ranges");
        case IntegrityMechanisms::FspManifestSignature: return UString("Intel FSP boot manifest signature");
        case IntegrityMechanisms::FspHash:              return UString("Intel FSP hash");
        case IntegrityMechanisms::HpSignature:          return UString("HP signature");
        case IntegrityMechanisms::PfrRanges:            return UString("Intel PFR flash ranges");
        case IntegrityMechanisms::ControllerRanges:     return UString("Microchip signed ranges");
        case IntegrityMechanisms::AcmSignature:         return UString("Intel ACM signature");
        case IntegrityMechanisms::VolumeSignature:      return UString("Volume signature");
        case IntegrityMechanisms::FmpSignature:         return UString("FMP payload signature");
        case IntegrityMechanisms::MeManifestSignature:  return UString("ME manifest signature");
        case IntegrityMechanisms::AcmXmss:              return UString("Intel ACM XMSS signature");
        case IntegrityMechanisms::MeManifestXmss:       return UString("ME manifest XMSS signature");
        case IntegrityMechanisms::AptioSignature:       return UString("Aptio capsule signature");
        case IntegrityMechanisms::AptioRootSignature:   return UString("Aptio capsule root signature");
        case IntegrityMechanisms::MeModuleHash:         return UString("ME module hash");
        case IntegrityMechanisms::MePartitionHash:      return UString("ME partition hash");
        case IntegrityMechanisms::HpTableSignature:     return UString("HP range table signature");
        case IntegrityMechanisms::DellSignature:        return UString("Dell signature");
        case IntegrityMechanisms::ControllerHash:       return UString("Controller firmware hash");
        case IntegrityMechanisms::ControllerSignature:  return UString("Controller firmware signature");
        case IntegrityMechanisms::SlicSignature:        return UString("SLIC marker signature");
        case IntegrityMechanisms::FasrSignature:        return UString("FASR manifest signature");
        case IntegrityMechanisms::SectionSignature:     return UString("Section signature");
        case IntegrityMechanisms::DescriptorHash:       return UString("Descriptor hash");
        case IntegrityMechanisms::PfrContentHash:       return UString("Intel PFR block content hash");
        case IntegrityMechanisms::PfrSignature:         return UString("Intel PFR block signature");
        case IntegrityMechanisms::InsydeCapsuleHash:    return UString("Insyde recovery capsule hash");
        case IntegrityMechanisms::CseBootPolicyHash:    return UString("CSE boot policy hash");
        case IntegrityMechanisms::PspSignature:         return UString("PSP file signature");
        case IntegrityMechanisms::PspKeySignature:      return UString("PSP key signature");
        case IntegrityMechanisms::PspBiosSignature:     return UString("PSP BIOS signature");
        case IntegrityMechanisms::CbfsFileHash:         return UString("CBFS file hash");
        case IntegrityMechanisms::HpHashTable:          return UString("HP flash hash table");
        case IntegrityMechanisms::HpHashTableSignature: return UString("HP flash hash table signature");
        case IntegrityMechanisms::AmiHashedRomLayout:   return UString("AMI hashed ROM layout");
        case IntegrityMechanisms::LenovoTcpaBlock:      return UString("Lenovo TCPA block");
        case IntegrityMechanisms::LenovoObbDigest:      return UString("Lenovo OBB digest");
        case IntegrityMechanisms::BootGuardBsis:        return UString("Boot Guard BSIS");
        case IntegrityMechanisms::BiosGuardSignature:   return UString("BIOS Guard script signature");
        case IntegrityMechanisms::DellVolumeHash:       return UString("Dell volume");
    }
    return usprintf("mechanism %u", (UINT32)mechanism);
}

void ParserContext::addIntegrity(const UModelIndex & source, const UINT8 mechanism, const UINT16 algorithm,
                                 const UINT8 result, const UINT32 group, const UINT32 offset, const UINT32 size)
{
    // A hash of no bytes covers nothing. Only the one of the OBB has a record without bytes, as the Boot Guard
    // policy doesn't name them
    if (!source.isValid() || (size == 0 && mechanism != IntegrityMechanisms::BootGuardObb))
        return;
    if (!model->inImage(source)) {
        unrecordedRanges.push_back(std::make_pair((UINT64)offset, (UINT64)offset + size));
        if (integrityRefusedSources.insert(source.internalPointer()).second)
            msgInfo(ImageMessages::HashInDecompressedData,
                    UString("The ")
                        + integrityMechanismName(mechanism)
                        + UString(" hash is held in decompressed data, the bytes it covers are not recorded"),
                    source);
        return;
    }
    INTEGRITY_RECORD integrityRecord = { };
    integrityRecord.offset = offset;
    integrityRecord.size = size;
    integrityRecord.group = group;
    integrityRecord.algorithm = algorithm;
    integrityRecord.mechanism = mechanism;
    integrityRecord.result = result;
    (void)addRecord(source, integrityRecord);
}

void ParserContext::addOwnProtection(const UModelIndex & item, const ItemProtection & protection)
{
    if (!item.isValid() || !model->inImage(item) || protection.covered.size == 0)
        return;
    const UINT32 base = model->base(item);
    const UINT32 ownStart = base + protection.own.offset;
    integrityGroups++;
    addIntegrity(item, protection.mechanism, protection.algorithm, protection.result, integrityGroups,
                 base + protection.covered.offset, protection.covered.size);
    addSignatureBlock(item, ownStart, ownStart + protection.own.size);
}

void ParserContext::addSignatureBlock(const UModelIndex & source, const UINT32 start, const UINT32 end)
{
    if (!source.isValid() || !model->inImage(source) || start >= end)
        return;
    SIGNATURE_BLOCK_RECORD blockRecord = { };
    blockRecord.offset = start;
    blockRecord.size = end - start;
    blockRecord.group = integrityGroups;
    (void)addRecord(source, blockRecord);
}

// The address of an item's first byte: by the mapping of the IBB loader partition it lies in, the AMD bank, or the
// whole image. A loader maps nothing behind it, and the address is 4 GB or above where none is known
UINT64 ParserContext::itemAddress(const UModelIndex & index) const
{
    const UINT64 base = model->base(index);
    UINT64 address = imageState.addressDiff + base;
    for (size_t i = 0; i < imageState.indexesAddressDiffs.size(); i++) {
        const UModelIndex & mapped = imageState.indexesAddressDiffs.at(i).first;
        const UINT64 start = model->base(mapped);
        if (base < start
            || (model->type(mapped) == Types::CpdPartition && base >= start + model->fullSize(mapped)))
            continue;
        address = imageState.indexesAddressDiffs.at(i).second + base;
    }
    return address;
}

std::vector<ParserContext::AncestorState> ParserContext::saveAncestorStates(const UModelIndex & index) const
{
    std::vector<AncestorState> states;
    for (UModelIndex current = index; current.isValid(); current = current.parent()) {
        AncestorState state;
        state.index = current;
        state.fixed = model->fixed(current);
        state.text = model->text(current);
        states.push_back(state);
    }
    return states;
}

// Restored from the item up: fixing an item fixes the items above it again, which are restored after it. A find
// stays fixed under an item that is not, so the order from the root down would leave the find's flag above it
void ParserContext::restoreAncestorStates(const std::vector<AncestorState> & states)
{
    for (size_t i = 0; i < states.size(); i++) {
        model->setFixed(states[i].index, states[i].fixed);
        model->setText(states[i].index, states[i].text);
    }
}
