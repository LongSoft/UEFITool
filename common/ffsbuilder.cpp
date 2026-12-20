/* ffsbuilder.cpp

 Copyright (c) 2015, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 */
#include "ffsbuilder.h"

#include <algorithm>
#include <set>

#include "builderfields.h"
#include "bytereader.h"
#include "formats/uefi/uefi_file.h"
#include "formats/uefi/uefi_volume.h"
#include "records.h"
#include "types.h"
#include "utility.h"

// Files are aligned to 8 bytes in their volume, and sections to 4 bytes in what holds them
static const UINT32 FILE_ALIGNMENT = 8;
static const UINT32 SECTION_ALIGNMENT = 4;

// The offset of the first byte that differs between two pieces of data of the same size, or that size
static UINT32 firstDifference(const UByteArray & left, const UByteArray & right)
{
    const UINT32 size = (UINT32)left.size();
    const char* const leftBytes = left.constData();
    return (UINT32)(std::mismatch(leftBytes, leftBytes + size, right.constData()).first - leftBytes);
}

FfsBuilder::FfsBuilder(const TreeModel* treeModel) : model(treeModel), buildCounts() { }

USTATUS FfsBuilder::rebuildAll(const UModelIndex & root, UByteArray & image)
{
    logEntries.clear();
    buildCounts = BuildCounts();
    splitData.clear();
    protectedBytes.clear();
    image.clear();
    if (!root.isValid())
        return U_INVALID_PARAMETER;
    collectProtectedBytes(root);
    buildSplitItems(root);
    image = buildItem(root).bytes;
    return U_SUCCESS;
}

// A hash that is wrong already protects nothing, while one that can't be checked may well be right. A change to
// the bytes of a signature makes it as invalid as one to the bytes it covers
void FfsBuilder::collectProtectedBytes(const UModelIndex & index)
{
    std::set<UINT32> groups;
    const std::vector<ItemRecord> hashes = model->records(index, RecordKinds::Integrity);
    for (size_t i = 0; i < hashes.size(); i++) {
        INTEGRITY_RECORD integrityRecord = { };
        if (!ByteReader(hashes[i].data).read(0, integrityRecord)
            || integrityRecord.result == IntegrityResults::Invalid)
            continue;
        groups.insert(integrityRecord.group);
        const UINT64 start = integrityRecord.offset;
        const ProtectedBytes bytes = { start, start + integrityRecord.size, index };
        protectedBytes.push_back(bytes);
    }
    const std::vector<ItemRecord> blocks = model->records(index, RecordKinds::SignatureBlock);
    for (size_t i = 0; i < blocks.size(); i++) {
        SIGNATURE_BLOCK_RECORD blockRecord = { };
        if (!ByteReader(blocks[i].data).read(0, blockRecord) || groups.count(blockRecord.group) == 0)
            continue;
        const UINT64 start = blockRecord.offset;
        const ProtectedBytes bytes = { start, start + blockRecord.size, index };
        protectedBytes.push_back(bytes);
    }
    for (int i = 0; i < model->rowCount(index); i++)
        collectProtectedBytes(model->index(i, 0, index));
}

// The items whose hashes and signatures cover some bytes of a field, each once. A field in unpacked data has no
// bytes in the image. One of an item across the cut of split data can lie at either of its places
std::vector<UModelIndex> FfsBuilder::protectorsOf(const UModelIndex & index, const DerivedField & field) const
{
    std::vector<UModelIndex> holders;
    if (!model->inImage(index))
        return holders;
    const std::vector<std::pair<UINT32, UINT32>> places = model->imageRanges(index);
    UINT64 placeOffset = 0; // Of the place in the item
    for (size_t i = 0; i < places.size(); i++) {
        const UINT64 first = std::max((UINT64)field.offset, placeOffset);
        const UINT64 last = std::min((UINT64)field.offset + field.width, placeOffset + places[i].second);
        const UINT64 start = places[i].first + first - placeOffset;
        const UINT64 end = places[i].first + last - placeOffset;
        placeOffset += places[i].second;
        if (first >= last)
            continue;
        for (size_t j = 0; j < protectedBytes.size(); j++) {
            const ProtectedBytes & bytes = protectedBytes[j];
            const bool isKnown = std::find(holders.begin(), holders.end(), bytes.holder) != holders.end();
            if (bytes.start < end && start < bytes.end && !isKnown)
                holders.push_back(bytes.holder);
        }
    }
    return holders;
}

void FfsBuilder::addLogEntry(const UModelIndex & index, const UINT8 result, const UString & text,
                             const std::vector<UModelIndex> & causes)
{
    BuildLogEntry entry;
    entry.index = index;
    entry.result = result;
    entry.text = text;
    entry.causes = causes;
    logEntries.push_back(entry);
}

void FfsBuilder::countItem(const UModelIndex & index, const bool hasItems)
{
    switch (model->type(index)) {
        case Types::Volume:  buildCounts.volumes += 1; break;
        case Types::File:    buildCounts.files += 1; break;
        case Types::Section: buildCounts.sections += 1; break;
        default:
            if (hasItems)
                buildCounts.others += 1;
    }
}

// The item with the rest of split data can come before the one that has the items of the whole, so split data
// is built before everything else
void FfsBuilder::buildSplitItems(const UModelIndex & index)
{
    for (int i = 0; i < model->rowCount(index); i++) {
        const UModelIndex child = model->index(i, 0, index);
        if (model->action(child) != Actions::Remove)
            buildSplitItems(child);
    }
    SPLIT_ITEM_RECORD splitRecord = { };
    BuiltBytes data;
    if (model->record(index, splitRecord) && buildItemsIn(index, data))
        splitData[model->base(index)] = data;
}

FfsBuilder::BuiltBytes FfsBuilder::asIs(const UModelIndex & index) const
{
    BuiltBytes item;
    item.bytes = model->full(index);
    return item;
}

// The start of split data, or the rest of it, by the base of the item that has the items of the whole. Both
// stay as they are when the whole can't be built
FfsBuilder::BuiltBytes FfsBuilder::buildSplitPart(const UModelIndex & index, const UINT32 itemBase,
                                                  const bool isRest) const
{
    const std::map<UINT32, BuiltBytes>::const_iterator whole = splitData.find(itemBase);
    if (whole == splitData.end())
        return asIs(index);
    const UByteArray & data = whole->second.bytes;
    const int size = (int)model->bodySize(index);
    const UByteArray part = isRest ? data.right(size) : data.left(size);
    BuiltBytes item;
    item.bytes = model->header(index) + part + model->tail(index);
    item.changed = whole->second.changed;
    return item;
}

// Puts the items in an item one after the other, with the bytes that align them. Returns false when there are
// none, or when they don't fill the item
bool FfsBuilder::buildItemsIn(const UModelIndex & index, BuiltBytes & data)
{
    data = BuiltBytes();
    bool hasItems = false;
    for (int i = 0; i < model->rowCount(index); i++) {
        const UModelIndex child = model->index(i, 0, index);
        if (model->action(child) == Actions::Remove)
            continue;
        hasItems = true;
        const BuiltBytes item = buildItem(child);
        data.bytes += item.bytes;
        data.bytes += buildAlignmentBytes(child, (UINT32)data.bytes.size());
        if (!data.changed.isValid())
            data.changed = item.changed;
    }
    if (!hasItems)
        return false;
    const UINT32 size = (UINT32)model->wholeBody(index).size();
    if ((UINT32)data.bytes.size() != size) {
        addLogEntry(index, BuildResults::Copied,
                    usprintf("Copied, its items have %Xh bytes of its %Xh", (UINT32)data.bytes.size(), size));
        return false;
    }
    return true;
}

// The bytes between an item that ends at the position given and the next one. They are calculated anew when they
// are the ones the format asks for, and kept when they aren't
UByteArray FfsBuilder::buildAlignmentBytes(const UModelIndex & index, const UINT32 position) const
{
    const UByteArray original = model->alignmentBytes(index);
    const UModelIndex parent = model->parent(index);
    UINT8 fill = 0;
    UINT32 alignment = SECTION_ALIGNMENT;
    if (model->type(index) == Types::File) {
        VOLUME_RECORD volumeRecord = { };
        if (!model->record(parent, volumeRecord))
            return original;
        fill = volumeRecord.emptyByte;
        alignment = FILE_ALIGNMENT;
    }
    else if (model->type(index) != Types::Section) {
        return original;
    }
    if (original.isEmpty() || !isUniformByte(original, fill))
        return original;
    const UINT32 toBoundary = (alignment - position % alignment) % alignment;
    const UINT32 toEnd = (UINT32)model->wholeBody(parent).size() - position;
    return UByteArray((size_t)std::min(toBoundary, toEnd), (char)fill);
}

// The facts of the volume an item is in. An item outside of all volumes is taken as one of version 2, as by the
// parser, and one in a volume of another format has no version
VOLUME_RECORD FfsBuilder::volumeAround(const UModelIndex & index) const
{
    VOLUME_RECORD volumeRecord = { };
    const UModelIndex volume = model->findParentOfType(index, Types::Volume);
    if (model->record(volume, volumeRecord))
        return volumeRecord;
    FILE_RECORD fileRecord = { };
    (void)model->record(index, fileRecord);
    volumeRecord.emptyByte = fileRecord.emptyByte;
    volumeRecord.ffsVersion = volume.isValid() ? 0 : FFS_VERSION_2;
    volumeRecord.revision = 2;
    return volumeRecord;
}

bool FfsBuilder::hasValidFileState(const UModelIndex & index) const
{
    const UByteArray header = model->header(index);
    const VOLUME_RECORD volumeRecord = volumeAround(index);
    EFI_FFS_FILE_HEADER fileHeader;
    return volumeRecord.ffsVersion == 0
        || !ByteReader(header).read(0, fileHeader)
        || isValidFileState(fileHeader.State, volumeRecord.emptyByte);
}

// Where the free space of a volume begins, behind its files and what the parser refused as one. A volume without
// free space is used up to its end
UINT32 FfsBuilder::startOfFreeSpace(const UModelIndex & volume) const
{
    for (int i = 0; i < model->rowCount(volume); i++) {
        const UModelIndex child = model->index(i, 0, volume);
        if (model->type(child) == Types::FreeSpace)
            return model->offset(child);
    }
    return model->fullSize(volume);
}

// The length in the header of a volume of the UEFI format, 0 for every other item
UINT64 FfsBuilder::statedVolumeLength(const UModelIndex & index) const
{
    VOLUME_RECORD volumeRecord = { };
    const UByteArray header = model->header(index);
    EFI_FIRMWARE_VOLUME_HEADER volumeHeader = { };
    if (model->type(index) != Types::Volume
        || !model->record(index, volumeRecord)
        || !ByteReader(header).read(0, volumeHeader))
        return 0;
    return volumeHeader.FvLength;
}

// What the fields of an item are calculated from. Returns the fields, none for an item of another format
std::vector<FieldCalculator> FfsBuilder::fieldsOf(const UModelIndex & index, FieldFacts & facts) const
{
    const UINT8 type = model->type(index);
    VOLUME_RECORD volumeRecord = volumeAround(index);
    const bool isUefiVolume = type == Types::Volume && model->record(index, volumeRecord);
    facts.headerSize = model->headerSize(index);
    facts.tailSize = model->tailSize(index);
    facts.ffsVersion = volumeRecord.ffsVersion;
    facts.volumeRevision = volumeRecord.revision;
    if (isUefiVolume) {
        VOLUME_USED_SPACE_RECORD usedSpaceRecord = { };
        facts.hasAppleCrc32 = volumeRecord.hasAppleCrc32 != FALSE;
        facts.hasUsedSpace = model->record(index, usedSpaceRecord);
        facts.usedSpace = startOfFreeSpace(index);
        return volumeFields();
    }
    if (type == Types::File && volumeRecord.ffsVersion != 0)
        return fileFields();
    if (type == Types::Section)
        return sectionFields();
    return std::vector<FieldCalculator>();
}

// Calculates the fields of an item in their order, each over the ones in front of it, and writes those that
// differ. A field that was right for the bytes as they were names the item that changed them
void FfsBuilder::buildFields(const UModelIndex & index, BuiltBytes & item)
{
    // A volume has less than its header states where the data ends early, or where the next volume begins. The
    // parser sees the second case by what else is wrong in the header, so a right checksum would hide the wrong
    // length
    const UINT64 statedLength = statedVolumeLength(index);
    if (statedLength > model->fullSize(index)) {
        addLogEntry(index, BuildResults::Copied,
                    usprintf("Header copied, it states %llXh bytes of a volume of %Xh",
                             (unsigned long long)statedLength, model->fullSize(index)));
        return;
    }
    FieldFacts facts = { };
    const std::vector<FieldCalculator> fields = fieldsOf(index, facts);
    UModelIndex cause = item.changed;
    for (size_t i = 0; i < fields.size(); i++) {
        DerivedField field = { };
        if (!fields[i](item.bytes, facts, field))
            continue;
        const UINT64 stored = storedValue(item.bytes, field);
        if (stored == field.value) {
            buildCounts.same += 1;
            continue;
        }
        const std::vector<UModelIndex> protectors = protectorsOf(index, field);
        if (!protectors.empty()) {
            buildCounts.kept += 1;
            addLogEntry(index, BuildResults::Kept,
                        usprintf("%s: kept %0*llXh, calculated %0*llXh", field.name, field.digits,
                                 (unsigned long long)stored, field.digits, (unsigned long long)field.value),
                        protectors);
            continue;
        }
        writeField(item.bytes, field);
        buildCounts.changed += 1;
        DerivedField original = { };
        std::vector<UModelIndex> causes;
        if (fields[i](model->full(index), facts, original) && original.value == stored)
            causes.push_back(cause);
        addLogEntry(index, BuildResults::Changed,
                    usprintf("%s: %0*llXh, was %0*llXh", field.name, field.digits, (unsigned long long)field.value,
                             field.digits, (unsigned long long)stored),
                    causes);
        if (!cause.isValid())
            cause = index;
    }
    item.changed = cause;
}

FfsBuilder::BuiltBytes FfsBuilder::buildItem(const UModelIndex & index)
{
    SPLIT_ITEM_RECORD splitRecord = { };
    if (model->record(index, splitRecord)) {
        countItem(index, true);
        return buildSplitPart(index, model->base(index), false);
    }
    SPLIT_ITEM_REST_RECORD restRecord = { };
    if (model->record(index, restRecord)) {
        countItem(index, false);
        return buildSplitPart(index, restRecord.itemBase, true);
    }
    if (model->type(index) == Types::File && !hasValidFileState(index)) {
        countItem(index, false);
        addLogEntry(index, BuildResults::Copied, UString("Copied, its state isn't valid"));
        return asIs(index);
    }

    BuiltBytes data;
    const bool isBuilt = buildItemsIn(index, data);
    countItem(index, isBuilt);
    BuiltBytes item = asIs(index);
    if (isBuilt && model->hasEmptyUncompressedData(index)) {
        item.bytes = model->header(index) + data.bytes + model->tail(index);
        item.changed = data.changed;
    }
    else if (isBuilt) {
        // Nothing packs data yet, so a change in unpacked data ends at the item it was unpacked from
        const UByteArray unpacked = model->uncompressedData(index);
        const UINT32 offset = firstDifference(data.bytes, unpacked);
        std::vector<UModelIndex> causes;
        if (data.changed.isValid())
            causes.push_back(data.changed);
        if (offset < (UINT32)unpacked.size())
            addLogEntry(index, BuildResults::NotPacked,
                        usprintf("Unpacked data: changed at %Xh, packed data kept", offset), causes);
    }
    buildFields(index, item);
    return item;
}

USTATUS FfsOperations::extract(const UModelIndex & index, UString & name, UByteArray & extracted, const UINT8 mode)
{
    // Sanity check
    if (!index.isValid())
        return U_INVALID_PARAMETER;

    // Default name
    name = uniqueItemName(index);

    // Get extracted data
    if (mode == EXTRACT_MODE_AS_IS) {
        // Extract as is, with header body and tail
        extracted.clear();
        extracted += model->full(index);
    }
    else if (mode == EXTRACT_MODE_BODY) {
        name += UString("_body");
        // Extract without header and tail
        extracted.clear();
        extracted += model->body(index);
    }
    else if (mode == EXTRACT_MODE_UNCOMPRESSED) {
        name += UString("_uncompressed");
        extracted.clear();
        extracted += model->uncompressedData(index);
    }
    else
        return U_UNKNOWN_EXTRACT_MODE;

    return U_SUCCESS;
}

USTATUS FfsOperations::replace(const UModelIndex & index, UByteArray & data, const UINT8 mode)
{
    U_UNUSED_PARAMETER(data);

    // Sanity check
    if (!index.isValid())
        return U_INVALID_PARAMETER;

    if (mode == REPLACE_MODE_AS_IS) {
        return U_NOT_IMPLEMENTED;
    }
    else if (mode == REPLACE_MODE_BODY) {
        return U_NOT_IMPLEMENTED;
    }

    return U_UNKNOWN_REPLACE_MODE;
}

USTATUS FfsOperations::remove(const UModelIndex & index)
{
    // Sanity check
    if (!index.isValid())
        return U_INVALID_PARAMETER;

    // Set remove action
    model->setAction(index, Actions::Remove);

    return U_SUCCESS;
}

USTATUS FfsOperations::rebuild(const UModelIndex & index)
{
    // Sanity check
    if (!index.isValid())
        return U_INVALID_PARAMETER;

    // On insert action, set insert action for children
    //if (action == Actions::Insert)
    //    for (int i = 0; i < item->childCount(); i++)
    //        setAction(index.child(i, 0), Actions::Insert);

    // Set rebuild action
    model->setAction(index, Actions::Rebuild);

    // Rebuild parent, if it has no action now
    UModelIndex parent = index.parent();
    if (parent.isValid() && model->type(parent) != Types::Root && model->action(parent) == Actions::NoAction)
        rebuild(parent);

    return U_SUCCESS;
}
