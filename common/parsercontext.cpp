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
#include "formats/intel/intel_acm.h"
#include "formats/intel/intel_me_manifest.h"
#include "formats/qualcomm/qualcomm_image.h"
#include "formats/uefi/uefi_pe.h"
#include "formats/uefi/uefi_volume_entry.h"
#include "messages.h"
#include "rawarea.h"
#include "resolver.h"
#include "types.h"
#include "utility.h"

ParserContext::ParserContext(TreeModel* treeModel)
    : model(treeModel),
      bruteForce(false),
      pfrRootKeyHashAlgorithm(0),
      firstPassProgress(NULL),
      firstPassProgressOwner(NULL),
      maxItems(MAX_ITEMS),
      itemsStopped(false),
      hashingBudget(0),
      unpackedBlocks(0),
      unpackingBudget(MIN_UNPACKING_BUDGET),
      unpackingStopped(false),
      rangeHashingStopped(false),
      rowBudget(MAX_LISTED_ROWS),
      pspProbeBudget(MAX_PROBED_PSP_ENTRIES),
      verifiedAcms(MAX_VERIFIED_ACMS),
      verifiedSignatures(MAX_VERIFIED_SIGNATURES),
      verifiedHashFiles(MAX_VERIFIED_HASH_FILES),
      verifiedVolumes(MAX_VERIFIED_VOLUMES),
      verifiedQualcommImages(MAX_VERIFIED_QUALCOMM_IMAGES),
      verifiedManifests(MAX_VERIFIED_ME_MANIFESTS),
      integrityGroups(0)
{ }

void ParserContext::reset(const UByteArray & image)
{
    openedImage = image;
    imageState = ImageState();
    securityInfo = "";
    bootGuardKeys.clear();
    pfrRootKeyHash = UByteArray();
    pfrRootKeyHashAlgorithm = 0;
    itemsToVerify.clear();
    ownResults.clear();
    untrustedSignatures.clear();
    controllerKeys.clear();
    hashingBudget = (UINT64)image.size() * MAX_HASHED_IMAGE_SIZES;
    unpackedBlocks = 0;
    unpackingBudget = std::max<UINT64>(MIN_UNPACKING_BUDGET, (UINT64)image.size() * MAX_UNPACKED_IMAGE_SIZES);
    unpackingBudget = std::min<UINT64>(unpackingBudget, MAX_JOINED_SIZE);
    unpackingStopped = false;
    itemsStopped = false;
    rangeHashingStopped = false;
    rowBudget = MAX_LISTED_ROWS;
    pspProbeBudget = MAX_PROBED_PSP_ENTRIES;
    verifiedAcms = 0;
    verifiedSignatures = 0;
    verifiedHashFiles = 0;
    verifiedVolumes = 0;
    verifiedQualcommImages = 0;
    verifiedManifests = 0;
    protectedRanges.clear();
    ibbHashes.clear();
    deferredReferences.clear();
    referencedItems.clear();
    flashAreas.clear();
    flashMapAreas.clear();
    builtModules.clear();
    integrityGroups = 0;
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

bool ParserContext::hasRoomForItems(const size_t count, const UModelIndex & index)
{
    const size_t used = model->itemCount();
    if (!itemsStopped && used <= maxItems && count <= maxItems - used)
        return true;
    if (!itemsStopped)
        msgWarning(ImageMessages::TooManyItems, UString("Too many items, the rest isn't parsed"), index);
    itemsStopped = true;
    return false;
}

bool ParserContext::nestedTooDeep(const UModelIndex & index)
{
    if (hasMaxItems(index))
        return true;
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
    if (!unpackingStopped && unpackedSize <= unpackingBudget) {
        unpackingBudget -= unpackedSize;
        return true;
    }
    if (!unpackingStopped)
        msgWarning(RawAreaMessages::TooMuchUnpackedData,
                   UString("Packed data unpacks to too much, the rest isn't searched"), index);
    unpackingStopped = true;
    return false;
}

void ParserContext::setUnpackedData(const UModelIndex & index, const UByteArray & unpacked, const UINT8 algorithm)
{
    model->setPacking(index, algorithm);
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
    addPadding(model, model->headerSize(index), unpacked, index);
}

void ParserContext::parseUnpackedData(const UModelIndex & index, const UByteArray & unpacked,
                                      const UINT8 algorithm)
{
    if (!mayUnpack(index, (UINT64)unpacked.size()))
        return;
    setUnpackedData(index, unpacked, algorithm);
    if (mayUnpack(index))
        searchUnpackedData(index);
}

void ParserContext::takeLimitsOf(const ParserContext & other)
{
    maxItems = other.maxItems;
    itemsStopped = other.itemsStopped;
    hashingBudget = other.hashingBudget;
    rangeHashingStopped = other.rangeHashingStopped;
    unpackedBlocks = other.unpackedBlocks;
    unpackingBudget = other.unpackingBudget;
    unpackingStopped = other.unpackingStopped;
    rowBudget = other.rowBudget;
    pspProbeBudget = other.pspProbeBudget;
    verifiedAcms = other.verifiedAcms;
    verifiedSignatures = other.verifiedSignatures;
    verifiedHashFiles = other.verifiedHashFiles;
    verifiedVolumes = other.verifiedVolumes;
    verifiedQualcommImages = other.verifiedQualcommImages;
    verifiedManifests = other.verifiedManifests;
}

bool ParserContext::mayVerifySignature()
{
    if (verifiedSignatures == MAX_VERIFIED_SIGNATURES)
        return false;
    verifiedSignatures += 1;
    return true;
}

bool ParserContext::mayVerifyHashFile()
{
    if (verifiedHashFiles == MAX_VERIFIED_HASH_FILES)
        return false;
    verifiedHashFiles += 1;
    return true;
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

// An image below a file or section is one that brute-force mode found there, or the end of the flash in HP's
// backup of the boot block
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
    // An image in a file or section is not the platform's layout, so nothing in it is on the path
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
    return addReference(source, referenceRecord);
}

bool ParserContext::addReference(const UModelIndex & source, REFERENCE_RECORD reference)
{
    ReferenceTarget target;
    reference.notFound = !resolveReference(model, source, reference, target);
    if (!reference.notFound)
        referencedItems.insert(target.item.internalPointer());
    return addRecord(source, reference);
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

void ParserContext::addIntegrity(const UModelIndex & source, const UINT8 mechanism, const UINT16 algorithm,
                                 const UINT8 result, const UINT32 group, const UINT32 offset, const UINT32 size)
{
    // A hash of no bytes covers nothing
    if (!source.isValid() || size == 0)
        return;
    INTEGRITY_RECORD integrityRecord = { };
    integrityRecord.offset = offset;
    integrityRecord.size = size;
    integrityRecord.group = group;
    integrityRecord.algorithm = algorithm;
    integrityRecord.mechanism = mechanism;
    integrityRecord.result = result;
    (void)addRecord(source, integrityRecord);
}

void ParserContext::addUnplacedHash(const UModelIndex & source, const UINT8 mechanism, const UINT16 algorithm,
                                    const UINT8 result)
{
    if (!source.isValid() || result == IntegrityResults::Valid)
        return;
    integrityGroups++;
    INTEGRITY_RECORD integrityRecord = { };
    integrityRecord.group = integrityGroups;
    integrityRecord.algorithm = algorithm;
    integrityRecord.mechanism = mechanism;
    integrityRecord.result = result;
    (void)addRecord(source, integrityRecord);
}

void ParserContext::leaveUnverified(const std::vector<UModelIndex> & items, const size_t verified,
                                    const char* label, const char* names, const UINT8 mechanism,
                                    const UINT16 algorithm)
{
    ItemInfo info;
    info.notVerified(label, (UString("the image has too many ") + UString(names)).toLocal8Bit());
    for (size_t i = verified; i < items.size(); i++) {
        model->addInfoLine(items[i], info.lines());
        if (mechanism != 0)
            addUnplacedHash(items[i], mechanism, algorithm, IntegrityResults::NotVerified);
    }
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

void ParserContext::addStoredHash(const UModelIndex & holder, const UINT32 group, const UINT16 algorithm,
                                  const UINT32 offset, const UINT8 form)
{
    if (!holder.isValid())
        return;
    STORED_HASH_RECORD hashRecord = { };
    hashRecord.group = group;
    hashRecord.offset = offset;
    hashRecord.algorithm = algorithm;
    hashRecord.form = form;
    (void)addRecord(holder, hashRecord);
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

std::vector<ParserContext::AncestorText> ParserContext::saveAncestorTexts(const UModelIndex & index) const
{
    std::vector<AncestorText> states;
    for (UModelIndex current = index; current.isValid(); current = current.parent()) {
        AncestorText state;
        state.index = current;
        state.text = model->text(current);
        states.push_back(state);
    }
    return states;
}

void ParserContext::restoreAncestorTexts(const std::vector<AncestorText> & states)
{
    for (size_t i = 0; i < states.size(); i++) {
        model->setText(states[i].index, states[i].text);
    }
}
