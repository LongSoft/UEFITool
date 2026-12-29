/* treecomparison.cpp

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#include "treecomparison.h"

#include <algorithm>
#include <cstddef>

#include "builderfields.h"
#include "bytereader.h"
#include "formats/ami/ami_hash_file.h"
#include "formats/coreboot/coreboot_cbfs.h"
#include "formats/hp/hp_version_block.h"
#include "formats/hp/hp_volume_blocks.h"
#include "formats/intel/intel_fit.h"
#include "formats/intel/intel_flash_descriptor.h"
#include "formats/intel/intel_microcode.h"
#include "formats/intel/intel_vbt.h"
#include "formats/phoenix/phoenix_volume.h"
#include "formats/uefi/uefi_acpi.h"
#include "formats/uefi/uefi_file.h"
#include "formats/uefi/uefi_pe.h"
#include "formats/uefi/uefi_section.h"
#include "formats/uefi/uefi_volume.h"
#include "newcode.h"
#include "packedstream.h"
#include "rebaseimage.h"
#include "records.h"
#include "renewedhashes.h"
#include "resolver.h"
#include "startorder.h"
#include "types.h"
#include "utility.h"

static const size_t MAX_DIFFERENCES = 20;

// All records of a group have the same result
static void collectRightHashes(const TreeModel & model, const UModelIndex & index, std::set<UINT32> & groups)
{
    const std::vector<ItemRecord> records = model.records(index, RecordKinds::Integrity);
    for (size_t i = 0; i < records.size(); i++) {
        INTEGRITY_RECORD integrityRecord = { };
        if (ByteReader(records[i].data).read(0, integrityRecord)
            && integrityRecord.result == IntegrityResults::Valid)
            groups.insert(integrityRecord.group);
    }
    for (int i = 0; i < model.rowCount(index); i++)
        collectRightHashes(model, model.index(i, 0, index), groups);
}

// Whether a change puts a microcode update next to one of the image
static bool isUpdateInsertion(const TreeModel & model, const ItemInsertion & insertion)
{
    return insertion.place != InsertPlaces::Into && model.type(insertion.index) == Types::IntelMicrocode;
}

// Where an entry of a FIT leads, and the reference that says so. False for all other items
static bool findEntryTarget(const TreeModel & model, const UModelIndex & entry, REFERENCE_RECORD & reference,
                            ReferenceTarget & target)
{
    return model.type(entry) == Types::IntelFitEntry
        && model.record(entry, reference)
        && resolveReference(&model, entry, reference, target);
}

static bool isStartOfUpdate(const TreeModel & model, const ReferenceTarget & target)
{
    return model.type(target.item) == Types::IntelMicrocode && target.offset == 0;
}

TreeComparison::TreeComparison(const TreeModel & before, const TreeModel & after, const ItemChanges & itemChanges,
                               const LoggedChanges & logged)
    : oldModel(before),
      newModel(after),
      changes(itemChanges),
      oldPlaces(&before),
      newReplaced(itemChanges.replacements.size()),
      newInserted(itemChanges.insertions.size()),
      hasOtherUpdates(false)
{
    collectSplitRests(oldModel.index(0, 0));
    collectMicrocodeHolders(oldModel, oldModel.index(0, 0));
    collectMicrocodeHolders(newModel, newModel.index(0, 0));
    collectRightHashes(oldModel, oldModel.index(0, 0), oldRightHashes);
    collectRightHashes(newModel, newModel.index(0, 0), newRightHashes);
    for (size_t i = 0; i < changes.replacements.size(); i++) {
        replacements[changes.replacements[i].index.internalPointer()] = i;
        markHolders(changes.replacements[i].index);
    }
    for (size_t i = 0; i < changes.removals.size(); i++) {
        removedItems.insert(changes.removals[i].internalPointer());
        hasOtherUpdates = hasOtherUpdates || oldModel.type(changes.removals[i]) == Types::IntelMicrocode;
        markHolders(changes.removals[i]);
    }
    for (size_t i = 0; i < changes.insertions.size(); i++) {
        const UModelIndex & index = changes.insertions[i].index;
        insertions[index.internalPointer()].push_back(i);
        hasOtherUpdates = hasOtherUpdates || isUpdateInsertion(oldModel, changes.insertions[i]);
        if (changes.insertions[i].place == InsertPlaces::Into)
            holders.insert(index.internalPointer());
        markHolders(index);
    }
    if (hasOtherUpdates)
        markFits(oldModel.index(0, 0));
    for (size_t i = 0; i < changes.kept.size(); i++)
        keptItems.insert(changes.kept[i].internalPointer());
    oldPlaces.keep(changes.kept);
    for (size_t i = 0; i < logged.otherOrders.size(); i++)
        reordered[logged.otherOrders[i].volume.internalPointer()] = logged.otherOrders[i];
    for (size_t i = 0; i < logged.movedCbfsFiles.size(); i++)
        movedCbfsFiles.insert(logged.movedCbfsFiles[i].internalPointer());
    for (size_t i = 0; i < logged.otherHeaders.size(); i++)
        otherHeaders.insert(logged.otherHeaders[i].internalPointer());
    for (size_t i = 0; i < logged.newVersions.size(); i++)
        newVersions.insert(logged.newVersions[i].internalPointer());
}

// With updates of the same size, a FIT can keep its bytes while its entries lead to other updates. So its entries
// are always compared by what they lead to, and never taken for the same by their rows
void TreeComparison::markFits(const UModelIndex & index)
{
    if (oldModel.type(index) == Types::IntelFit) {
        holders.insert(index.internalPointer());
        markHolders(index);
    }
    for (int i = 0; i < oldModel.rowCount(index); i++)
        markFits(oldModel.index(i, 0, index));
}

void TreeComparison::collectSplitRests(const UModelIndex & index)
{
    SPLIT_ITEM_REST_RECORD restRecord = { };
    if (oldModel.record(index, restRecord))
        splitRests[restRecord.itemBase] = index;
    for (int i = 0; i < oldModel.rowCount(index); i++)
        collectSplitRests(oldModel.index(i, 0, index));
}

// The bytes of a change in split data can be in the item at the other place as well
void TreeComparison::markHolders(const UModelIndex & index)
{
    for (UModelIndex holder = oldModel.parent(index); holder.isValid(); holder = oldModel.parent(holder)) {
        holders.insert(holder.internalPointer());
        SPLIT_ITEM_RECORD splitRecord = { };
        if (!oldModel.record(holder, splitRecord))
            continue;
        const std::map<UINT32, UModelIndex>::const_iterator rest = splitRests.find(oldModel.base(holder));
        if (rest != splitRests.end() && changedRests.insert(rest->second.internalPointer()).second)
            markHolders(rest->second);
    }
}

void TreeComparison::addDifference(const UModelIndex & oldItem, const UModelIndex & newItem, const UString & text)
{
    const TreeDifference difference = { oldItem, newItem, text };
    differences.push_back(difference);
}

void TreeComparison::collectMicrocodeHolders(const TreeModel & model, const UModelIndex & index)
{
    if (model.type(index) == Types::IntelMicrocode)
        microcodeHolders.insert(model.parent(index).internalPointer());
    for (int i = 0; i < model.rowCount(index); i++)
        collectMicrocodeHolders(model, model.index(i, 0, index));
}

// Updates move in the empty bytes of such an item
bool TreeComparison::isPaddingBesideMicrocode(const TreeModel & model, const UModelIndex & index) const
{
    return model.type(index) == Types::Padding
        && model.rowCount(index) == 0
        && microcodeHolders.count(model.parent(index).internalPointer()) > 0;
}

// The item in front of a padding, or of the ones around it that begin with it
static UModelIndex itemInFrontOfPadding(const TreeModel & model, const UModelIndex & index)
{
    if (model.type(index) != Types::Padding || model.rowCount(index) > 0)
        return UModelIndex();
    UModelIndex padding = index;
    while (padding.row() == 0 && model.type(model.parent(padding)) == Types::Padding)
        padding = model.parent(padding);
    if (padding.row() == 0)
        return UModelIndex();
    return model.index(padding.row() - 1, 0, model.parent(padding));
}

// A FIT with more or fewer entries takes some of the empty bytes behind it, or leaves more of them
bool TreeComparison::isPaddingBehindFit(const TreeModel & model, const UModelIndex & index) const
{
    return hasOtherUpdates && model.type(itemInFrontOfPadding(model, index)) == Types::IntelFit;
}

// A compressed BIOS binary that is new or has a change takes some of the empty bytes behind it, or leaves more of
// them. They can be the first ones of a padding that holds other items as well
bool TreeComparison::isPaddingBehindBinary(const TreeModel & model, const UModelIndex & index) const
{
    UModelIndex binary = itemInFrontOfPadding(model, index);
    if (!model.inImage(binary) || !isCompressedBios(&model, binary))
        return false;
    if (&model == &newModel)
        binary = oldModel.findByBase(newModel.base(binary));
    const void* const item = binary.internalPointer();
    return isCompressedBios(&oldModel, binary) && (holders.count(item) > 0 || replacements.count(item) > 0);
}

// Whether what is empty in a padding is room for something next to it
bool TreeComparison::canHoldRoom(const TreeModel & model, const UModelIndex & index) const
{
    return isPaddingBesideMicrocode(model, index)
        || isPaddingBehindBinary(model, index)
        || isPaddingBehindFit(model, index);
}

bool TreeComparison::isRoom(const TreeModel & model, const UModelIndex & index) const
{
    const UINT8 type = model.type(index);
    if (type == Types::CbfsFile)
        return isEmptyCbfsFile(model.full(index));
    const bool isPadFile = type == Types::File && model.subtype(index) == EFI_FV_FILETYPE_PAD;
    return type == Types::FreeSpace
        || ((isPadFile || canHoldRoom(model, index)) && isEmptyPlace(model.body(index)));
}

// The same for a whole file that isn't in a tree
static bool isEmptyPadFile(const UByteArray & file)
{
    EFI_FFS_FILE_HEADER header;
    if (!ByteReader(file).read(0, header) || header.Type != EFI_FV_FILETYPE_PAD)
        return false;
    size_t headerSize = sizeof(EFI_FFS_FILE_HEADER);
    if (header.Attributes & FFS_ATTRIB_LARGE_FILE)
        headerSize = sizeof(EFI_FFS_FILE_HEADER2);
    return isEmptyPlace(file.mid((int)headerSize));
}

// Whether an item stays one with other bytes in it, as something else than these bytes makes it an item
static bool isFileOrSection(const UINT8 type)
{
    const bool isInCbfs = type == Types::CbfsFile || type == Types::CbfsPayloadSegment;
    return type == Types::File || type == Types::Section || isInCbfs;
}

// The parser puts the pieces of data it doesn't understand into an item of their own, unless they are all that
// their parent holds. So it is the pieces that are compared, wherever they are
void TreeComparison::addContent(const TreeModel & model, const UModelIndex & parent, const bool withRoom,
                                std::vector<UModelIndex> & items) const
{
    for (int i = 0; i < model.rowCount(parent); i++) {
        const UModelIndex item = model.index(i, 0, parent);
        if (model.type(item) == Types::Padding && model.rowCount(item) > 0)
            addContent(model, item, withRoom, items);
        else if (withRoom || !isRoom(model, item))
            items.push_back(item);
    }
}

// Adds the new items that go to one place of an item, in the order of the list
void TreeComparison::addInsertions(const UModelIndex & index, const UINT8 place,
                                   std::vector<ExpectedItem> & items) const
{
    const std::map<const void*, std::vector<size_t>>::const_iterator found =
        insertions.find(index.internalPointer());
    if (found == insertions.end())
        return;
    for (size_t i = 0; i < found->second.size(); i++) {
        const size_t number = found->second[i];
        const ItemInsertion & insertion = changes.insertions[number];
        if (insertion.place != place || isEmptyPadFile(insertion.bytes))
            continue;
        const ExpectedItem item = { UModelIndex(), NULL, &insertion, number, false, UModelIndex() };
        items.push_back(item);
    }
}

// Whether a new update lies where an entry of a FIT led to an empty place before
bool TreeComparison::isAtListedPlace(const UModelIndex & fit, const ItemInsertion & insertion)
{
    const std::vector<EmptyMicrocodePlace> & emptyPlaces = oldPlaces.emptyMicrocodePlaces();
    for (size_t i = 0; i < emptyPlaces.size(); i++) {
        const UModelIndex found = newModel.findByBase(emptyPlaces[i].base);
        if (oldModel.parent(emptyPlaces[i].entry) == fit
            && newModel.type(found) == Types::IntelMicrocode
            && newModel.base(found) == emptyPlaces[i].base
            && newModel.full(found) == insertion.bytes)
            return true;
    }
    return false;
}

// Adds the entries for new updates next to the one that an entry leads to
void TreeComparison::addNewEntries(const UModelIndex & entry, const UModelIndex & update, const UINT8 place,
                                   std::vector<ExpectedItem> & items)
{
    std::vector<ExpectedItem> added;
    if (update.isValid())
        addInsertions(update, place, added);
    for (size_t i = 0; i < added.size(); i++) {
        if (isAtListedPlace(oldModel.parent(entry), *added[i].insertion))
            continue;
        added[i].besideEntry = entry;
        items.push_back(added[i]);
    }
}

static bool isUnusedEntry(const TreeModel & model, const UModelIndex & index)
{
    INTEL_FIT_ENTRY entry = { };
    const UByteArray bytes = model.header(index);
    return model.type(index) == Types::IntelFitEntry
        && ByteReader(bytes).read(0, entry)
        && entry.Type == INTEL_FIT_TYPE_EMPTY;
}

// Adds what a FIT has to have when updates come and go: its entries but for those of the ones that go, and one
// for each new update. Unused entries make room for these, from the last one on
void TreeComparison::addExpectedEntries(const UModelIndex & fit, std::vector<ExpectedItem> & items)
{
    const size_t count = (size_t)oldModel.rowCount(fit);
    for (int i = 0; i < oldModel.rowCount(fit); i++) {
        const ExpectedItem item = { oldModel.index(i, 0, fit), NULL, NULL, 0, false, UModelIndex() };
        REFERENCE_RECORD reference = { };
        ReferenceTarget target = ReferenceTarget();
        UModelIndex update;
        if (findEntryTarget(oldModel, item.index, reference, target) && isStartOfUpdate(oldModel, target))
            update = target.item;
        addNewEntries(item.index, update, InsertPlaces::Before, items);
        if (!update.isValid() || removedItems.count(update.internalPointer()) == 0)
            items.push_back(item);
        addNewEntries(item.index, update, InsertPlaces::Behind, items);
    }
    for (size_t i = items.size(); i > 0 && items.size() > count; i--) {
        if (isUnusedEntry(oldModel, items[i - 1].index))
            items.erase(items.begin() + (std::ptrdiff_t)(i - 1));
    }
}

// Adds what the new tree has to have of the items in a parent, and the new ones next to them
void TreeComparison::addExpected(const UModelIndex & parent, std::vector<ExpectedItem> & items)
{
    if (hasOtherUpdates && oldModel.type(parent) == Types::IntelFit) {
        addExpectedEntries(parent, items);
        return;
    }
    for (int i = 0; i < oldModel.rowCount(parent); i++) {
        ExpectedItem item = { oldModel.index(i, 0, parent), NULL, NULL, 0, false, UModelIndex() };
        const std::map<const void*, size_t>::const_iterator replacement =
            replacements.find(item.index.internalPointer());
        bool isLeftOut = removedItems.count(item.index.internalPointer()) > 0;
        if (replacement != replacements.end()) {
            item.number = replacement->second;
            item.replacement = &changes.replacements[item.number];
            UByteArray file = item.replacement->bytes;
            if (item.replacement->isBody)
                file = oldModel.header(item.index) + file;
            isLeftOut = (oldModel.type(item.index) == Types::File && isEmptyPadFile(file))
                || (oldModel.type(item.index) == Types::CbfsFile && isEmptyCbfsFile(file));
        }
        else if (isRoom(oldModel, item.index))
            isLeftOut = true;
        addInsertions(item.index, InsertPlaces::Before, items);
        const bool isPadding = oldModel.type(item.index) == Types::Padding && !item.replacement;
        if (isPadding && oldModel.rowCount(item.index) > 0)
            addExpected(item.index, items);
        else if (!isLeftOut)
            items.push_back(item);
        addInsertions(item.index, InsertPlaces::Behind, items);
    }
}

UByteArray TreeComparison::guidOf(const ExpectedItem & item) const
{
    const int size = (int)sizeof(EFI_GUID);
    if (item.insertion)
        return item.insertion->bytes.left(size);
    if (item.replacement && !item.replacement->isBody)
        return item.replacement->bytes.left(size);
    return oldModel.header(item.index).left(size);
}

// Finds the place of new items that go into their parent. In a volume the builder takes one with room, so the new
// tree tells it. A file with the same GUID can be there already, and is told apart by its place or its bytes
void TreeComparison::placeInto(const UModelIndex & oldParent, const std::vector<UModelIndex> & found,
                               std::vector<ExpectedItem> & expected) const
{
    std::vector<ExpectedItem> added;
    addInsertions(oldParent, InsertPlaces::Into, added);
    if (added.empty())
        return;
    size_t place = expected.size();
    bool isCertain = oldModel.type(oldParent) != Types::Volume;
    const UByteArray guid = guidOf(added[0]);
    for (size_t i = 0; i < found.size() && i <= expected.size() && !isCertain; i++) {
        if (newModel.header(found[i]).left(guid.size()) != guid
            || !holdsBytes(found[i], added[0].insertion->bytes, false))
            continue;
        isCertain = i == expected.size() || guidOf(expected[i]) != guid;
        if (isCertain || place == expected.size())
            place = i;
    }
    expected.insert(expected.begin() + (std::ptrdiff_t)place, added.begin(), added.end());
}

// All bytes of an item with the new data that a change gives it
static UByteArray bytesWith(const TreeModel & model, const ItemReplacement & replacement)
{
    if (!replacement.isBody)
        return replacement.bytes;
    return model.header(replacement.index) + replacement.bytes + model.tail(replacement.index);
}

// Whether a microcode update is replaced by another one, which the parser finds as such wherever it lies then
static bool isNewUpdate(const TreeModel & model, const ItemReplacement & replacement)
{
    return model.type(replacement.index) == Types::IntelMicrocode
        && isIntelMicrocodeUpdate(bytesWith(model, replacement));
}

// A new update can lie where an entry of a FIT led to an empty place, and not next to its neighbour. All of them
// are taken out before the first one gets its number, as each that goes shifts those behind it
void TreeComparison::followEmptyPlaces(std::vector<ExpectedItem> & expected,
                                       const std::vector<UModelIndex> & found)
{
    const std::vector<EmptyMicrocodePlace> & emptyPlaces = oldPlaces.emptyMicrocodePlaces();
    const size_t count = std::min(expected.size(), found.size());
    std::vector<std::pair<size_t, ExpectedItem>> placed; // By their numbers in the new image
    for (size_t i = 0; hasOtherUpdates && i < count; i++) {
        bool wasEmpty = false;
        for (size_t k = 0; k < emptyPlaces.size() && !wasEmpty; k++)
            wasEmpty = emptyPlaces[k].base == newModel.base(found[i]);
        size_t number = 0;
        while (number < expected.size()
               && (!expected[number].insertion
                   || !isUpdateInsertion(oldModel, *expected[number].insertion)
                   || expected[number].insertion->bytes != newModel.full(found[i])))
            number++;
        if (!wasEmpty || number == expected.size())
            continue;
        placed.push_back(std::make_pair(i, expected[number]));
        expected.erase(expected.begin() + (std::ptrdiff_t)number);
    }
    for (size_t i = 0; i < placed.size(); i++) {
        const size_t number = std::min(placed[i].first, expected.size());
        expected.insert(expected.begin() + (std::ptrdiff_t)number, placed[i].second);
    }
}

// In a raw area the parser can find any items in new bytes, and it joins paddings that follow each other
void TreeComparison::markLoose(std::vector<ExpectedItem> & items) const
{
    for (size_t i = 0; i < items.size(); i++)
        items[i].isLoose = items[i].replacement
            && !isFileOrSection(oldModel.type(items[i].index))
            && !isNewUpdate(oldModel, *items[i].replacement);
    const size_t count = items.size();
    for (size_t i = 1; i < count; i++) {
        ExpectedItem & item = items[i];
        item.isLoose = item.isLoose || (items[i - 1].isLoose && oldModel.type(item.index) == Types::Padding);
    }
    for (size_t i = count; i > 1; i--) {
        ExpectedItem & item = items[i - 2];
        item.isLoose = item.isLoose || (items[i - 1].isLoose && oldModel.type(item.index) == Types::Padding);
    }
}

// Where an item lies in one around it. Its base doesn't tell that in split data, which is in two places
static UINT32 offsetIn(const TreeModel & model, const UModelIndex & index, const UModelIndex & parent)
{
    UINT32 offset = 0;
    for (UModelIndex item = index; item.isValid() && item != parent; item = model.parent(item))
        offset += model.offset(item);
    return offset;
}

// The bytes that an item of a raw area has to have. The builder calculates the fields in the header of a volume,
// so the first bytes of one can be others
UByteArray TreeComparison::bytesFor(const ExpectedItem & item, UINT32 & firstBytes) const
{
    firstBytes = 0;
    if (!item.replacement)
        return oldModel.full(item.index);
    UByteArray bytes = bytesWith(oldModel, *item.replacement);
    if (item.replacement->isBody && oldModel.type(item.index) == Types::AcpiTable)
        (void)writeTableLength(oldModel.header(item.index), oldModel.fullSize(item.index), bytes);
    if (oldModel.type(item.index) == Types::Volume)
        firstBytes = std::min(oldModel.headerSize(item.index), (UINT32)bytes.size());
    return bytes;
}

// Whether an item has a hash at a place in its bytes that is right for everything it stands for
static bool hasRightHash(const TreeModel & model, const UModelIndex & index, const UINT32 place,
                         const std::set<UINT32> & rightGroups)
{
    bool isFound = false;
    const std::vector<ItemRecord> records = model.records(index, RecordKinds::StoredHash);
    for (size_t i = 0; i < records.size(); i++) {
        STORED_HASH_RECORD hashRecord = { };
        if (!ByteReader(records[i].data).read(0, hashRecord) || hashRecord.offset != place)
            continue;
        if (rightGroups.count(hashRecord.group) == 0)
            return false;
        isFound = true;
    }
    return isFound;
}

// Whether a table adds up to 0 with its checksum, and where that is
static bool isRightTable(const TreeModel & model, const UModelIndex & index, UINT32 & place)
{
    const UINT8 type = model.type(index);
    const bool hasNone = type == Types::AcpiTable && model.subtype(index) == Subtypes::FacsAcpiTable;
    if (hasNone || (type != Types::AcpiTable && type != Types::VideoBiosTable))
        return false;
    const UByteArray table = model.full(index);
    place = offsetof(EFI_ACPI_DESCRIPTION_HEADER, Checksum);
    if (type == Types::VideoBiosTable) {
        LE_UINT32 signature = 0;
        const bool isBlock = ByteReader(table).read(0, signature) && signature == VIDEO_BIOS_TABLE_BLOCK_SIGNATURE;
        place = offsetof(VIDEO_BIOS_TABLE_HEADER, Checksum);
        if (isBlock)
            place += sizeof(VIDEO_BIOS_TABLE_BLOCK_HEADER);
    }
    return calculateSum8(reinterpret_cast<const UINT8*>(table.constData()), (UINT32)table.size()) == 0;
}

// Whether the builder calculates bytes of an item in new data: the hash of a flash descriptor and the checksum of
// a table. Both have to be right before and now
bool TreeComparison::isCalculated(const UModelIndex & oldPart, const UModelIndex & newPart, UINT32 & place,
                                  UINT32 & size) const
{
    if (oldModel.type(oldPart) != newModel.type(newPart))
        return false;
    if (newModel.type(newPart) == Types::FlashDescriptor) {
        place = FLASH_DESCRIPTOR_HASH_OFFSET;
        size = FLASH_DESCRIPTOR_HASH_SIZE;
        return hasRightHash(oldModel, oldPart, place, oldRightHashes)
            && hasRightHash(newModel, newPart, place, newRightHashes);
    }
    UINT32 oldPlace = 0;
    size = sizeof(UINT8);
    return isRightTable(oldModel, oldPart, oldPlace) && isRightTable(newModel, newPart, place);
}

// An item and those in it, each with its place in the bytes of the item
static std::vector<std::pair<UModelIndex, UINT32>> partsOf(const TreeModel & model, const UModelIndex & index)
{
    std::vector<std::pair<UModelIndex, UINT32>> parts(1, std::make_pair(index, 0));
    for (int i = 0; model.hasEmptyUncompressedData(index) && i < model.rowCount(index); i++) {
        const UModelIndex child = model.index(i, 0, index);
        parts.push_back(std::make_pair(child, model.offset(child)));
    }
    return parts;
}

// New data for an item with the hashes and checksums that were calculated for it
UByteArray TreeComparison::withCalculatedParts(const UModelIndex & oldItem, const UModelIndex & newItem,
                                               const UByteArray & bytes) const
{
    const UByteArray found = newModel.full(newItem);
    if (found.size() != bytes.size())
        return bytes;
    const std::vector<std::pair<UModelIndex, UINT32>> oldParts = partsOf(oldModel, oldItem);
    const std::vector<std::pair<UModelIndex, UINT32>> newParts = partsOf(newModel, newItem);
    UByteArray expected = bytes;
    char* const expectedBytes = expected.data();
    size_t first = 0; // The first new part at the place of the old one, as both lists are in the order of places
    for (size_t i = 0; i < oldParts.size(); i++) {
        const UINT32 partStart = oldParts[i].second;
        while (first < newParts.size() && newParts[first].second < partStart)
            first++;
        for (size_t k = first; k < newParts.size() && newParts[k].second == partStart; k++) {
            UINT32 place = 0;
            UINT32 size = 0;
            if (!isCalculated(oldParts[i].first, newParts[k].first, place, size))
                continue;
            for (UINT32 at = partStart + place; at < partStart + place + size; at++)
                expectedBytes[at] = found.constData()[at];
        }
    }
    return expected;
}

// Finds the items of the new tree that lie between two offsets in an item, each as a whole. One that goes on in
// front of them or behind them counts too, but of a padding with items in it only those that lie there
void TreeComparison::addItemsBetween(const UINT32 start, const UINT32 end, const UModelIndex & around,
                                     const UModelIndex & parent, std::vector<UModelIndex> & items) const
{
    for (int i = 0; i < newModel.rowCount(parent); i++) {
        const UModelIndex item = newModel.index(i, 0, parent);
        const UINT32 itemStart = offsetIn(newModel, item, around);
        const UINT32 itemEnd = itemStart + newModel.fullSize(item);
        if (itemEnd <= start || itemStart >= end)
            continue;
        const bool isWhole = itemStart >= start && itemEnd <= end;
        if (!isWhole && newModel.type(item) == Types::Padding && newModel.rowCount(item) > 0)
            addItemsBetween(start, end, around, item, items);
        else
            items.push_back(item);
    }
}

// Compares a run of items whose place in the new tree other items can have. Takes those that are there from the
// ones found. The bytes have to be the right ones, whatever items they are in now. New data of another size moves
// what lies behind it, by the bytes that are counted here
void TreeComparison::compareRange(const std::vector<ExpectedItem> & run, const UModelIndex & oldParent,
                                  const UModelIndex & newParent, std::vector<UModelIndex> & found, INT64 & moved)
{
    std::vector<std::pair<UINT32, UINT32>> places; // The starts and ends of the items in the new parent
    for (size_t i = 0; i < run.size(); i++) {
        UINT32 firstBytes = 0;
        const UINT32 newSize = (UINT32)bytesFor(run[i], firstBytes).size();
        const UINT32 newStart = (UINT32)(offsetIn(oldModel, run[i].index, oldParent) + moved);
        places.push_back(std::make_pair(newStart, newStart + newSize));
        moved += (INT64)newSize - oldModel.fullSize(run[i].index);
    }
    const UINT32 start = places.front().first;
    const UINT32 end = places.back().second;
    std::vector<UModelIndex> pieces;
    addContent(newModel, newParent, true, pieces);
    UByteArray bytes;
    for (size_t i = 0; i < pieces.size(); i++) {
        const UINT32 offset = offsetIn(newModel, pieces[i], newParent);
        if (offset < start || offset >= end)
            continue;
        bytes += newModel.full(pieces[i]);
        for (size_t k = 0; k < run.size(); k++) {
            if (places[k].first <= offset)
                oldItems[pieces[i].internalPointer()] = run[k].index;
        }
        found.erase(std::remove(found.begin(), found.end(), pieces[i]), found.end());
    }
    for (size_t i = 0; i < run.size(); i++) {
        UINT32 firstBytes = 0;
        UByteArray wanted = bytesFor(run[i], firstBytes);
        std::vector<UModelIndex> newItems;
        addItemsBetween(places[i].first, places[i].second, newParent, newParent, newItems);
        UModelIndex newItem;
        if (!newItems.empty())
            newItem = newItems.front();
        if (run[i].replacement)
            wanted = withCalculatedParts(run[i].index, newItem, wanted);
        const UINT32 place = places[i].first - start + firstBytes;
        looseItems.insert(run[i].index.internalPointer());
        if (run[i].replacement)
            newReplaced[run[i].number] = newItems;
        if (bytes.mid((int)place, (int)((UINT32)wanted.size() - firstBytes)) != wanted.mid((int)firstBytes))
            addDifference(run[i].index, newItem,
                          usprintf("has another body, at %Xh", oldModel.base(run[i].index)));
    }
}

void TreeComparison::takeLoose(const UModelIndex & oldParent, const UModelIndex & newParent,
                               std::vector<ExpectedItem> & expected, std::vector<UModelIndex> & found)
{
    markLoose(expected);
    std::vector<ExpectedItem> others;
    std::vector<ExpectedItem> run;
    INT64 moved = 0;
    for (size_t i = 0; i < expected.size(); i++) {
        if (expected[i].isLoose)
            run.push_back(expected[i]);
        else
            others.push_back(expected[i]);
        const bool isEnd = i + 1 == expected.size() || !expected[i + 1].isLoose;
        if (!run.empty() && isEnd) {
            compareRange(run, oldParent, newParent, found, moved);
            run.clear();
        }
    }
    expected.swap(others);
}

// An image with nothing to relocate only states another base. The parser has a message for a wrong one
static bool hasOtherBaseOnly(const UByteArray & left, const UByteArray & right)
{
    const int from = (int)offsetof(EFI_IMAGE_TE_HEADER, ImageBase);
    const int to = from + (int)sizeof(UINT64);
    return left.size() == right.size() && left.left(from) == right.left(from) && left.mid(to) == right.mid(to);
}

static bool isTeImage(const UByteArray & image, EFI_IMAGE_TE_HEADER & header)
{
    return ByteReader(image).read(0, header) && header.Signature == EFI_IMAGE_TE_SIGNATURE;
}

// Whether an image is another one, linked for the address that its header states now
static bool isLinkedFrom(const UByteArray & original, const UByteArray & image)
{
    UINT64 oldBase = 0;
    UINT64 newBase = 0;
    if (!imageBaseOf(original, oldBase) || !imageBaseOf(image, newBase))
        return false;
    UByteArray linked = original;
    if (rebaseImage(linked, (UINT32)(newBase - oldBase)) && linked == image)
        return true;
    EFI_IMAGE_TE_HEADER header;
    const bool isTe = isTeImage(original, header);
    UINT32 strippedSize = 0;
    if (isTe)
        strippedSize = (UINT32)header.StrippedSize - (UINT32)sizeof(header);
    const UINT32 addresses[] = { (UINT32)newBase, (UINT32)newBase + strippedSize };
    for (size_t i = 0; i < 2; i++) {
        linked = original;
        if (linkImageAt(linked, addresses[i], i == 0) && linked == image)
            return true;
    }
    return isTe && hasOtherBaseOnly(original, image);
}

// How much longer the header of a new item is than in the bytes it came as. The builder exchanges one that can't
// hold the size
static int addedToHeader(const TreeModel & model, const UModelIndex & newItem, const UByteArray & bytes)
{
    const int added = (int)model.fullSize(newItem) - (int)bytes.size();
    int longer = 0;
    if (model.type(newItem) == Types::File)
        longer = (int)(sizeof(EFI_FFS_FILE_HEADER2) - sizeof(EFI_FFS_FILE_HEADER));
    else if (model.type(newItem) == Types::Section)
        longer = (int)(sizeof(EFI_COMMON_SECTION_HEADER2) - sizeof(EFI_COMMON_SECTION_HEADER));
    return added == longer ? longer : 0;
}

// Whether an item has the bytes that a change gives it. The builder calculates its header, and links the code in
// it for its place
bool TreeComparison::holdsBytes(const UModelIndex & newItem, const UByteArray & bytes, const bool isBody) const
{
    const UByteArray header = newModel.header(newItem);
    const UByteArray found = newModel.body(newItem);
    const int headerSize = (int)header.size();
    UByteArray expected = bytes;
    if (!isBody) {
        const int start = headerSize - addedToHeader(newModel, newItem, bytes);
        int size = (int)bytes.size() - start - (int)newModel.tailSize(newItem);
        if (newModel.type(newItem) == Types::CbfsFile)
            size = (int)cbfsDataEnd(bytes) - headerSize;
        expected = bytes.mid(start, std::max(0, size));
    }
    if (found == expected)
        return true;
    VOLUME_RECORD volumeRecord = { };
    if (found.size() != expected.size()
        || !newModel.record(newModel.findParentOfType(newItem, Types::Volume), volumeRecord))
        return false;
    UByteArray whole = header + expected;
    std::vector<NewImage> images;
    if (newModel.type(newItem) == Types::File)
        images = imagesInFile(whole, volumeRecord.ffsVersion, volumeRecord.revision);
    else
        images = imagesInSection(whole, volumeRecord.ffsVersion);
    for (size_t i = 0; i < images.size(); i++) {
        const int start = (int)images[i].offset;
        const int size = (int)images[i].size;
        const UByteArray oldImage = whole.mid(start, size);
        const UByteArray image = found.mid(start - headerSize, size);
        if (image != oldImage && isLinkedFrom(oldImage, image))
            putImage(whole, images[i], image, volumeRecord.ffsVersion);
    }
    return whole.mid(headerSize) == found;
}

// Whether a file of older Phoenix firmware has the type and the GUID of the one that replaces it
static bool isPhoenixFileOf(const UByteArray & header, const UByteArray & bytes)
{
    // The GUID follows the type and ends the header
    const int offset = (int)offsetof(PHOENIX_FILE_HEADER, Type);
    const int size = (int)sizeof(PHOENIX_FILE_HEADER) - offset;
    return header.mid(offset, size) == bytes.mid(offset, size);
}

// Whether an item is what a change makes it
bool TreeComparison::isOfKind(const ExpectedItem & item, const UModelIndex & newItem) const
{
    const UINT8 type = newModel.type(newItem);
    const UINT8 subtype = newModel.subtype(newItem);
    if ((item.replacement && isNewUpdate(oldModel, *item.replacement))
        || (item.insertion && isUpdateInsertion(oldModel, *item.insertion)))
        return type == Types::IntelMicrocode;
    if (item.replacement && item.replacement->isBody)
        return type == oldModel.type(item.index) && subtype == oldModel.subtype(item.index);
    if (item.replacement && isPhoenixFile(&oldModel, item.index))
        return isPhoenixFile(&newModel, newItem)
            && isPhoenixFileOf(newModel.header(newItem), item.replacement->bytes);
    if (item.replacement && oldModel.type(item.index) == Types::CbfsFile)
        return type == Types::CbfsFile
            && newModel.header(newItem).mid((int)offsetof(CBFS_FILE_HEADER, Type), (int)sizeof(UINT32))
            == item.replacement->bytes.mid((int)offsetof(CBFS_FILE_HEADER, Type), (int)sizeof(UINT32));
    UINT8 wantedType = Types::File;
    if (item.replacement)
        wantedType = oldModel.type(item.index);
    else if (newModel.type(newModel.parent(newItem)) != Types::Volume)
        wantedType = Types::Section;
    UByteArray bytes;
    if (item.replacement)
        bytes = item.replacement->bytes;
    else
        bytes = item.insertion->bytes;
    EFI_FFS_FILE_HEADER fileHeader;
    EFI_COMMON_SECTION_HEADER sectionHeader;
    const ByteReader reader(bytes);
    if (wantedType == Types::File && reader.read(0, fileHeader))
        return type == wantedType
            && subtype == fileHeader.Type
            && newModel.header(newItem).left(sizeof(EFI_GUID)) == bytes.left(sizeof(EFI_GUID));
    return reader.read(0, sectionHeader) && type == wantedType && subtype == sectionHeader.Type;
}

// The new body of an item, whose tables have checksums that follow it
UByteArray TreeComparison::newBodyOf(const ExpectedItem & item, const UModelIndex & newItem) const
{
    const UByteArray bytes = withCalculatedParts(item.index, newItem, bytesWith(oldModel, *item.replacement));
    return bytes.mid((int)oldModel.headerSize(item.index), (int)item.replacement->bytes.size());
}

void TreeComparison::compareNewItem(const ExpectedItem & item, const UModelIndex & newItem)
{
    if (!isOfKind(item, newItem)) {
        addDifference(item.index, newItem, UString("is of another kind"));
        return;
    }
    bool isSame = false;
    if (item.insertion) {
        newInserted[item.number] = newItem;
        if (isUpdateInsertion(oldModel, *item.insertion))
            isSame = newModel.full(newItem) == item.insertion->bytes;
        else
            isSame = holdsBytes(newItem, item.insertion->bytes, false);
    }
    else {
        newReplaced[item.number].assign(1, newItem);
        if (isNewUpdate(oldModel, *item.replacement))
            isSame = newModel.full(newItem) == bytesWith(oldModel, *item.replacement);
        else if (item.replacement->isBody)
            isSame = holdsBytes(newItem, newBodyOf(item, newItem), true);
        else
            isSame = holdsBytes(newItem, item.replacement->bytes, false);
    }
    if (!isSame)
        addDifference(item.index, newItem, usprintf("has another body, at %Xh", newModel.base(newItem)));
}

// Blocks of HP that can hold a checksum over their volume. Those without one have zeros at its place
static bool hasOtherChecksumOnly(const UINT8 type, const UByteArray & left, const UByteArray & right)
{
    int offset = 0;
    if (type == Types::HpVersionBlock)
        offset = (int)offsetof(HP_VERSION_BLOCK, Checksum);
    else if (type == Types::HpVolumeBlock)
        offset = (int)offsetof(HP_VOLUME_CHECKSUM_BLOCK, Checksum);
    else
        return false;
    const int behind = offset + (int)sizeof(UINT32);
    return left.size() == right.size()
        && left.left(offset) == right.left(offset)
        && left.mid(behind) == right.mid(behind);
}

// Whether an item that nobody changed has its bytes. Code that runs in place has other addresses in it when it
// moved, in its volume or with it
bool TreeComparison::hasBody(const UModelIndex & oldItem, const UModelIndex & newItem, const UByteArray & expected)
{
    const UByteArray found = newModel.body(newItem);
    if (hasOtherChecksumOnly(oldModel.type(oldItem), expected, found))
        return true;
    const UINT8 subtype = oldModel.subtype(oldItem);
    const bool isCode =
        oldModel.type(oldItem) == Types::Section && (subtype == EFI_SECTION_PE32 || subtype == EFI_SECTION_TE);
    if (!isCode)
        return found == expected;
    const UINT32 inImage = newModel.base(newItem) - oldModel.base(oldItem);
    const UINT32 inVolume = inImage
        - newModel.base(newModel.findParentOfType(newItem, Types::Volume))
        + oldModel.base(oldModel.findParentOfType(oldItem, Types::Volume));
    // Code linked for its place has to be linked for the new one, where it can be
    const UINT8 scope = oldPlaces.scopeOf(oldItem);
    UINT32 distance = 0;
    if (scope == LinkScopes::Image)
        distance = inImage;
    else if (scope == LinkScopes::Volume)
        distance = inVolume;
    UByteArray relinked = expected;
    if (distance != 0 && rebaseImage(relinked, distance))
        return relinked == found;
    if (found == expected)
        return true;
    const UINT32 distances[] = { inImage, inVolume };
    for (size_t i = 0; i < 2; i++) {
        UByteArray linked = expected;
        if (rebaseImage(linked, distances[i]) && linked == found)
            return true;
    }
    return subtype == EFI_SECTION_TE && hasOtherBaseOnly(expected, found);
}

// The difference between addresses and places around an item, or 0 where nothing tells it
static UINT64 addressDiffAround(const TreeModel & model, const UModelIndex & item)
{
    ADDRESS_MAPPING_RECORD mappingRecord = { };
    for (UModelIndex index = item; index.isValid(); index = model.parent(index)) {
        if (model.record(index, mappingRecord))
            return mappingRecord.addressDiff;
    }
    return 0;
}

// Whether two paddings differ only in the room for updates in front of their data, or behind it if updates come
// or go. The parser can't tell the room from data it doesn't know, so both are one item between two updates
bool TreeComparison::hasSameDataBesideRoom(const UModelIndex & oldItem, const UModelIndex & newItem) const
{
    if (!canHoldRoom(oldModel, oldItem) || !canHoldRoom(newModel, newItem))
        return false;
    const UByteArray oldBody = oldModel.body(oldItem);
    const UByteArray newBody = newModel.body(newItem);
    const UINT64 oldStart = oldModel.base(oldItem);
    const UINT64 newStart = newModel.base(newItem);
    const UINT64 oldEnd = oldStart + (UINT64)oldBody.size();
    const UINT64 newEnd = newStart + (UINT64)newBody.size();
    const UINT64 start = std::max(oldStart, newStart);
    const UINT64 end = std::min(oldEnd, newEnd);
    if (start >= end || (oldEnd != newEnd && !hasOtherUpdates))
        return false;
    const int oldFront = (int)(start - oldStart);
    const int newFront = (int)(start - newStart);
    const int common = (int)(end - start);
    const bool isRoomInFront = isEmptyPlace(oldBody.left(oldFront)) && isEmptyPlace(newBody.left(newFront));
    const bool isRoomBehind =
        isEmptyPlace(oldBody.mid(oldFront + common)) && isEmptyPlace(newBody.mid(newFront + common));
    return isRoomInFront && isRoomBehind && oldBody.mid(oldFront, common) == newBody.mid(newFront, common);
}

// The address and the size that have to follow a hash of AMI's whose range goes with the files of its volume.
// Empty for all others
UByteArray TreeComparison::newAmiRange(const UModelIndex & oldItem, const UINT32 offset) const
{
    const std::vector<RenewableHash> hashes = renewableHashes(&oldModel);
    for (size_t i = 0; i < hashes.size(); i++) {
        if (!hashes[i].endsBehindFiles || hashes[i].holder != oldItem || hashes[i].offset != offset)
            continue;
        const UByteArray oldBytes = oldModel.full(oldItem);
        AMI_HASH_FILE_RANGE range = { };
        if (!ByteReader(oldBytes).read(offset, range))
            break;
        const std::pair<UINT64, UINT64> covered = coveredIn(hashes[i], newModel.full(newModel.index(0, 0)))[0][0];
        range.Size = (UINT32)(covered.second - covered.first);
        const UByteArray bytes(reinterpret_cast<const char*>(&range), sizeof(range));
        return bytes.mid(sizeof(range.Hash));
    }
    return UByteArray();
}

// The header and body an item has to have now: its own, but with each hash that was right and is right again as it
// is in the new tree. The checksum of a file without sections follows such a hash
UByteArray TreeComparison::withNewHashes(const UModelIndex & oldItem, const UModelIndex & newItem) const
{
    UByteArray bytes = oldModel.header(oldItem) + oldModel.body(oldItem);
    const UByteArray found = newModel.header(newItem) + newModel.body(newItem);
    if (bytes.size() != found.size())
        return bytes;
    bool hasNewHash = false;
    const std::vector<ItemRecord> records = oldModel.records(oldItem, RecordKinds::StoredHash);
    for (size_t i = 0; i < records.size(); i++) {
        STORED_HASH_RECORD hashRecord = { };
        if (!ByteReader(records[i].data).read(0, hashRecord)
            || !hasRightHash(oldModel, oldItem, hashRecord.offset, oldRightHashes)
            || !hasRightHash(newModel, newItem, hashRecord.offset, newRightHashes))
            continue;
        const int start = (int)hashRecord.offset;
        int size = (int)hashOf(hashRecord.algorithm, UByteArray()).size();
        const UByteArray range = newAmiRange(oldItem, hashRecord.offset);
        if (!range.isEmpty() && found.mid(start + size, range.size()) == range)
            size += (int)range.size();
        const UByteArray newHash = found.mid(start, size);
        if (newHash == bytes.mid(start, size))
            continue;
        bytes = bytes.left(start) + newHash + bytes.mid(start + size);
        hasNewHash = true;
    }
    const int checksum = (int)offsetof(EFI_FFS_FILE_HEADER, IntegrityCheck.Checksum.File);
    if (hasNewHash && oldModel.type(oldItem) == Types::File && checksum < bytes.size())
        bytes[checksum] = found.at(checksum);
    return bytes;
}

void TreeComparison::compareLeaves(const UModelIndex & oldItem, const UModelIndex & newItem)
{
    if (hasSameDataBesideRoom(oldItem, newItem)) {
        looseItems.insert(oldItem.internalPointer());
        return;
    }
    const UByteArray expected = withNewHashes(oldItem, newItem);
    const int headerSize = (int)oldModel.headerSize(oldItem);
    if (!hasBody(oldItem, newItem, expected.mid(headerSize)))
        addDifference(oldItem, newItem, usprintf("has another body, at %Xh", newModel.base(newItem)));
    UByteArray oldHeader = expected.left(headerSize);
    const UByteArray newHeader = newModel.header(newItem);
    REFERENCE_RECORD reference = { };
    ReferenceTarget target = ReferenceTarget();
    // An address that led to an update follows it. Where it leads to is compared once all items are known
    if (findEntryTarget(oldModel, oldItem, reference, target) && isStartOfUpdate(oldModel, target)) {
        const int field = (int)reference.field;
        const int end = field + reference.width;
        oldHeader = oldHeader.left(field) + newHeader.mid(field, reference.width) + oldHeader.mid(end);
    }
    if (oldHeader != newHeader)
        addDifference(oldItem, newItem, UString("has another header"));
}

// The subtype that an item has to have now
UINT8 TreeComparison::subtypeNow(const UModelIndex & oldItem) const
{
    if (newVersions.count(oldItem.internalPointer()) > 0)
        return Subtypes::Ffs3Volume;
    return oldModel.subtype(oldItem);
}

static UString nameOfFileSystem(const UByteArray & guid)
{
    return guidToUString(readUnaligned(reinterpret_cast<const EFI_GUID*>(guid.constData())));
}

// The name that an item has to have now. A volume goes by its file system where it has no name of its own
UString TreeComparison::nameNow(const UModelIndex & oldItem) const
{
    const UString name = oldModel.name(oldItem);
    if (newVersions.count(oldItem.internalPointer()) > 0
        && name == nameOfFileSystem(EFI_FIRMWARE_FILE_SYSTEM2_GUID))
        return nameOfFileSystem(EFI_FIRMWARE_FILE_SYSTEM3_GUID);
    return name;
}

static UModelIndex itemBehind(const TreeModel & model, const UModelIndex & index)
{
    return model.index(index.row() + 1, 0, model.parent(index));
}

// Whether an item is a filler that the header of a section with a volume takes bytes from, or gives some back
bool TreeComparison::givesHeaderRoom(const UModelIndex & oldItem) const
{
    const UModelIndex next = itemBehind(oldModel, oldItem);
    return otherHeaders.count(oldItem.internalPointer()) > 0
        && otherHeaders.count(next.internalPointer()) > 0
        && oldModel.subtype(next) == EFI_SECTION_FIRMWARE_VOLUME_IMAGE;
}

// Such a filler has another size, but the same byte all over, and the volume begins as far behind it as before
void TreeComparison::compareFillers(const UModelIndex & oldItem, const UModelIndex & newItem)
{
    const UModelIndex oldNext = itemBehind(oldModel, oldItem);
    const UModelIndex newNext = itemBehind(newModel, newItem);
    const UINT32 oldDistance = oldModel.offset(oldNext) + oldModel.headerSize(oldNext) - oldModel.offset(oldItem);
    const UINT32 newDistance = newModel.offset(newNext) + newModel.headerSize(newNext) - newModel.offset(newItem);
    if (oldDistance != newDistance)
        addDifference(oldItem, newItem, UString("doesn't keep the volume behind it in its place"));
    const UByteArray filling = oldModel.body(oldItem) + newModel.body(newItem);
    if (!filling.isEmpty() && !isUniformByte(filling, (UINT8)filling.at(0)))
        addDifference(oldItem, newItem, UString("is filled with something else"));
}

void TreeComparison::compareItems(const UModelIndex & oldItem, const UModelIndex & newItem)
{
    if (oldModel.type(oldItem) != newModel.type(newItem)
        || subtypeNow(oldItem) != newModel.subtype(newItem)
        || nameNow(oldItem) != newModel.name(newItem)) {
        addDifference(oldItem, newItem, UString("is of another kind"));
        return;
    }
    if (givesHeaderRoom(oldItem)) {
        compareFillers(oldItem, newItem);
        return;
    }
    // The parser keeps the used space a volume states only where the files end
    const bool hadUsedSpace = !oldModel.records(oldItem, RecordKinds::VolumeUsedSpace).empty();
    if (hadUsedSpace && newModel.records(newItem, RecordKinds::VolumeUsedSpace).empty())
        addDifference(oldItem, newItem, UString("states another used space than its files take"));
    const void* const item = oldItem.internalPointer();
    const bool holdsChange = holders.count(item) > 0 || changedRests.count(item) > 0;
    const bool hasSameHeader = oldModel.header(oldItem) == newModel.header(newItem);
    if (!holdsChange && hasSameHeader && hasBody(oldItem, newItem, oldModel.body(oldItem))) {
        sameItems.insert(newItem.internalPointer());
        return;
    }
    // An item whose only update goes still has room for one
    const bool hadMicrocode = microcodeHolders.count(item) > 0;
    if (hadMicrocode)
        microcodeHolders.insert(newItem.internalPointer());
    if (hadMicrocode && newModel.rowCount(newItem) == 0 && !isEmptyPlace(newModel.body(newItem)))
        addDifference(oldItem, newItem, UString("has data in the place of its microcode"));
    const bool isLeaf = oldModel.rowCount(oldItem) == 0 && newModel.rowCount(newItem) == 0;
    if (!isLeaf)
        compareChildren(oldItem, newItem);
    else if (changedRests.count(item) == 0)
        compareLeaves(oldItem, newItem);
}

static std::string keyOfItem(const UINT8 type, const UINT8 subtype, const UByteArray & guid)
{
    return std::string(1, (char)type) + (char)subtype + std::string(guid.constData(), (size_t)guid.size());
}

// What an item of a volume is told by when it can be in any place
std::string TreeComparison::keyOf(const ExpectedItem & item) const
{
    EFI_FFS_FILE_HEADER header;
    UByteArray newFile;
    if (item.insertion)
        newFile = item.insertion->bytes;
    else if (item.replacement && !item.replacement->isBody)
        newFile = item.replacement->bytes;
    if (ByteReader(newFile).read(0, header))
        return keyOfItem(Types::File, header.Type, guidOf(item));
    return keyOfItem(oldModel.type(item.index), oldModel.subtype(item.index), guidOf(item));
}

bool TreeComparison::isIntoParent(const ExpectedItem & item)
{
    return item.insertion && item.insertion->place == InsertPlaces::Into;
}

// Takes the item that a found one is from those with its type and GUID, the last ones first: the first that is
// left, or a new file that only goes into the volume, which its bytes tell
size_t TreeComparison::takeCounterpart(const std::vector<ExpectedItem> & expected, const UModelIndex & newItem,
                                       std::vector<size_t> & same) const
{
    size_t chosen = same.size() - 1;
    for (size_t i = 0; i < same.size(); i++) {
        const ExpectedItem & item = expected[same[i]];
        if (isIntoParent(item) && holdsBytes(newItem, item.insertion->bytes, false))
            chosen = i;
    }
    const size_t number = same[chosen];
    same.erase(same.begin() + (std::ptrdiff_t)chosen);
    return number;
}

// Puts the items of a volume with another order next to those they became. Those with the same type and GUID come
// in their old order, and what has no counterpart is behind all others. Returns the old places of the others
std::vector<size_t> TreeComparison::followOrder(std::vector<ExpectedItem> & expected,
                                                std::vector<UModelIndex> & found) const
{
    std::map<std::string, std::vector<size_t>> left; // The last ones first
    for (size_t i = expected.size(); i > 0; i--)
        left[keyOf(expected[i - 1])].push_back(i - 1);
    std::vector<size_t> places;
    std::vector<UModelIndex> foundInOrder;
    std::vector<UModelIndex> unknown;
    std::vector<bool> isTaken(expected.size(), false);
    for (size_t i = 0; i < found.size(); i++) {
        const UByteArray guid = newModel.header(found[i]).left((int)sizeof(EFI_GUID));
        std::vector<size_t> & same = left[keyOfItem(newModel.type(found[i]), newModel.subtype(found[i]), guid)];
        if (same.empty()) {
            unknown.push_back(found[i]);
            continue;
        }
        const size_t number = takeCounterpart(expected, found[i], same);
        places.push_back(number);
        isTaken[number] = true;
        foundInOrder.push_back(found[i]);
    }
    std::vector<ExpectedItem> inOrder;
    for (size_t i = 0; i < places.size(); i++)
        inOrder.push_back(expected[places[i]]);
    for (size_t i = 0; i < expected.size(); i++) {
        if (!isTaken[i])
            inOrder.push_back(expected[i]);
    }
    foundInOrder.insert(foundInOrder.end(), unknown.begin(), unknown.end());
    expected.swap(inOrder);
    found.swap(foundInOrder);
    return places;
}

UString TreeComparison::nameOfCbfsFile(const ExpectedItem & item) const
{
    if (item.replacement && !item.replacement->isBody)
        return cbfsFileName(item.replacement->bytes);
    return oldModel.text(item.index);
}

// Puts the files of a CBFS next to those they became. Each has to be where it was, but for those that the build
// moved, which their names tell. What has no counterpart is kept for later when it can be in another part
void TreeComparison::pairCbfsFiles(std::vector<ExpectedItem> & expected, std::vector<UModelIndex> & found)
{
    std::vector<ExpectedItem> inOrder;
    std::vector<UModelIndex> foundInOrder;
    std::vector<UModelIndex> left = found;
    for (size_t i = 0; i < expected.size(); i++) {
        const UModelIndex & index = expected[i].index;
        const bool hasMoved = movedCbfsFiles.count(index.internalPointer()) > 0;
        const UString name = nameOfCbfsFile(expected[i]);
        size_t k = 0;
        for (; k < left.size(); k++) {
            const bool hasName = newModel.text(left[k]) == name;
            const bool isInPlace = newModel.offset(left[k]) == oldModel.offset(index);
            if ((hasMoved && hasName) || (!hasMoved && isInPlace))
                break;
        }
        if (k == left.size()) {
            if (hasMoved)
                goneCbfsFiles.push_back(expected[i]);
            else
                addDifference(index, UModelIndex(), usprintf("isn't in its place at %Xh", oldModel.offset(index)));
            continue;
        }
        inOrder.push_back(expected[i]);
        foundInOrder.push_back(left[k]);
        left.erase(left.begin() + (std::ptrdiff_t)k);
    }
    newCbfsFiles.insert(newCbfsFiles.end(), left.begin(), left.end());
    expected.swap(inOrder);
    found.swap(foundInOrder);
}

// A file that isn't in its part of a CBFS any more has to be in another part of the same one
void TreeComparison::compareMovedCbfsFiles()
{
    for (size_t i = 0; i < goneCbfsFiles.size(); i++) {
        const UModelIndex & index = goneCbfsFiles[i].index;
        const UINT32 oldPart = oldModel.base(oldModel.parent(index));
        size_t number = 0;
        for (; number < newCbfsFiles.size(); number++) {
            if (newModel.text(newCbfsFiles[number]) != nameOfCbfsFile(goneCbfsFiles[i]))
                continue;
            const std::vector<UModelIndex> parts = cbfsPartsOf(&newModel, newModel.parent(newCbfsFiles[number]));
            bool isSameCbfs = false;
            for (size_t k = 0; k < parts.size(); k++)
                isSameCbfs = isSameCbfs || newModel.base(parts[k]) == oldPart;
            if (isSameCbfs)
                break;
        }
        if (number == newCbfsFiles.size()) {
            addDifference(index, UModelIndex(), UString("isn't in any part of its CBFS"));
            continue;
        }
        compareExpected(goneCbfsFiles[i], newCbfsFiles[number]);
        newCbfsFiles.erase(newCbfsFiles.begin() + (std::ptrdiff_t)number);
    }
    for (size_t i = 0; i < newCbfsFiles.size(); i++)
        addDifference(UModelIndex(), newCbfsFiles[i], UString("wasn't there"));
}

// Whether a new file that goes in front of or behind another one is there. Only other new ones for the same place
// and what has to stay can come between them
bool TreeComparison::isBesideNeighbour(const std::vector<ExpectedItem> & expected,
                                       const std::vector<size_t> & places, const size_t number)
{
    const ItemInsertion* const insertion = expected[number].insertion;
    if (!insertion || insertion->place == InsertPlaces::Into)
        return true;
    size_t neighbour = 0;
    while (neighbour < places.size() && expected[neighbour].index != insertion->index)
        neighbour++;
    if (neighbour == places.size()) // It is gone, or was an empty pad file
        return true;
    if ((neighbour < number) != (insertion->place == InsertPlaces::Behind))
        return false;
    for (size_t i = std::min(neighbour, number) + 1; i < std::max(neighbour, number); i++) {
        const ItemInsertion* const other = expected[i].insertion;
        const bool isForSamePlace = other
            && other->index == insertion->index
            && other->place == insertion->place
            && (places[i] < places[number]) == (i < number);
        const bool stays = !other && oldPlaces.stayReason(expected[i].index).reason != StayReasons::None;
        if (!isForSamePlace && !stays)
            return false;
    }
    return true;
}

// Whether the items that are chosen come in the order they had
static bool isInOldOrder(const std::vector<size_t> & places, const std::vector<bool> & isChosen)
{
    size_t next = 0;
    for (size_t i = 0; i < places.size(); i++) {
        if (!isChosen[i])
            continue;
        if (places[i] < next)
            return false;
        next = places[i] + 1;
    }
    return true;
}

// Whether the files of a volume with another order come in one that a build can give it
bool TreeComparison::hasAllowedOrder(const std::vector<ExpectedItem> & expected,
                                     const std::vector<UModelIndex> & found, const std::vector<size_t> & places,
                                     const OtherOrder & order)
{
    const size_t count = places.size();
    std::vector<bool> stays(count, false);
    std::vector<bool> canPass(count, false);
    std::vector<bool> isStarted(count, false);
    std::vector<bool> isInFront(count, false);
    std::map<std::string, size_t> lastWithGuid;
    for (size_t i = 0; i < count; i++) {
        // The builder chooses the place of a new file that only goes into the volume
        if (isIntoParent(expected[i]))
            continue;
        if (!isBesideNeighbour(expected, places, i))
            return false;
        const UByteArray guid = guidOf(expected[i]);
        const std::string name(guid.constData(), (size_t)guid.size());
        const std::map<std::string, size_t>::iterator last = lastWithGuid.find(name);
        const bool isFile = newModel.type(found[i]) == Types::File;
        // Firmware takes the first one it finds
        if (isFile && last != lastWithGuid.end() && last->second > places[i])
            return false;
        if (isFile)
            lastWithGuid[name] = places[i];
        const bool isDriver = order.hasNewStartOrder && isMovableDriver(newModel, found[i]);
        isInFront[i] = !isDriver;
        stays[i] = !expected[i].insertion && oldPlaces.stayReason(expected[i].index).reason != StayReasons::None;
        canPass[i] = !stays[i] && !isDriver;
        isStarted[i] = !isDriver && isStartedFile(newModel, found[i]);
    }
    if (!order.hasPassed)
        return isInOldOrder(places, isInFront);
    return isInOldOrder(places, stays) && isInOldOrder(places, canPass) && isInOldOrder(places, isStarted);
}

// When firmware starts a file of a volume: its place in the a priori list, or the end of the list for one that
// isn't in it, and its place in the volume
typedef std::pair<size_t, size_t> StartTurn;

static size_t placeInList(const std::vector<std::string> & list, const std::string & guid)
{
    return (size_t)(std::find(list.begin(), list.end(), guid) - list.begin());
}

void TreeComparison::compareStartOrders(const UModelIndex & oldVolume, const UModelIndex & newVolume,
                                        const std::vector<ExpectedItem> & expected,
                                        const std::vector<UModelIndex> & found, const std::vector<size_t> & places)
{
    const std::vector<std::string> oldList = aprioriGuids(oldModel, oldVolume);
    const std::vector<std::string> newList = aprioriGuids(newModel, newVolume);
    StartOrderChange change = { oldVolume, 0, 0 };
    std::map<StartTurn, StartTurn> oldTurns; // By the new ones
    std::vector<StartTurn> sorted;
    for (size_t i = 0; i < places.size(); i++) {
        const UModelIndex & before = expected[i].index;
        if (!before.isValid() || !isStartedFile(oldModel, before) || !isStartedFile(newModel, found[i]))
            continue;
        const UByteArray guid = guidOf(expected[i]);
        const std::string name(guid.constData(), (size_t)guid.size());
        const StartTurn oldTurn(placeInList(oldList, name), places[i]);
        const StartTurn newTurn(placeInList(newList, name), i);
        change.drivers++;
        // One that isn't in the list waits for what it depends on
        if ((oldTurn.first == oldList.size()) != (newTurn.first == newList.size())) {
            change.changed++;
            continue;
        }
        oldTurns[newTurn] = oldTurn;
        sorted.push_back(oldTurn);
    }
    std::sort(sorted.begin(), sorted.end());
    std::vector<size_t> oldPlacesInOrder;
    for (std::map<StartTurn, StartTurn>::const_iterator i = oldTurns.begin(); i != oldTurns.end(); ++i)
        oldPlacesInOrder.push_back(
            (size_t)(std::lower_bound(sorted.begin(), sorted.end(), i->second) - sorted.begin()));
    change.changed += (UINT32)changedPlaces(oldPlacesInOrder);
    if (change.changed > 0)
        newStartOrders.push_back(change);
}

void TreeComparison::compareChildren(const UModelIndex & oldParent, const UModelIndex & newParent)
{
    std::vector<ExpectedItem> expected;
    std::vector<UModelIndex> found;
    addExpected(oldParent, expected);
    addContent(newModel, newParent, false, found);
    const std::map<const void*, OtherOrder>::const_iterator order = reordered.find(oldParent.internalPointer());
    const bool hasOtherList = oldModel.type(oldParent) == Types::Volume
        && aprioriGuids(oldModel, oldParent) != aprioriGuids(newModel, newParent);
    if (oldModel.type(oldParent) == Types::CbfsFileSystem) {
        pairCbfsFiles(expected, found);
    }
    else if (order == reordered.end()) {
        placeInto(oldParent, found, expected);
        takeLoose(oldParent, newParent, expected, found);
        followEmptyPlaces(expected, found);
        if (hasOtherList && expected.size() == found.size()) {
            std::vector<size_t> places;
            for (size_t i = 0; i < found.size(); i++)
                places.push_back(i);
            compareStartOrders(oldParent, newParent, expected, found, places);
        }
    }
    else {
        addInsertions(oldParent, InsertPlaces::Into, expected);
        takeLoose(oldParent, newParent, expected, found);
        const std::vector<size_t> places = followOrder(expected, found);
        if (!hasAllowedOrder(expected, found, places, order->second))
            addDifference(oldParent, newParent, UString("has its files in an order that nothing explains"));
        if (order->second.hasNewStartOrder || hasOtherList)
            compareStartOrders(oldParent, newParent, expected, found, places);
    }
    if (expected.size() != found.size())
        addDifference(oldParent, newParent,
                      usprintf("has %u items, not %u", (UINT32)found.size(), (UINT32)expected.size()));
    for (size_t i = 0; i < std::min(expected.size(), found.size()) && differences.size() < MAX_DIFFERENCES; i++)
        compareExpected(expected[i], found[i]);
}

// An entry for a new update is like the one next to it. It states a size only if that one does. Where it leads to
// is compared once all items are known
void TreeComparison::compareNewEntry(const ExpectedItem & item, const UModelIndex & newItem)
{
    INTEL_FIT_ENTRY beside = { };
    INTEL_FIT_ENTRY entry = { };
    const UByteArray besideBytes = oldModel.header(item.besideEntry);
    const UByteArray bytes = newModel.header(newItem);
    if (!isMicrocodeEntry(&newModel, newItem)
        || !ByteReader(besideBytes).read(0, beside)
        || !ByteReader(bytes).read(0, entry)) {
        addDifference(UModelIndex(), newItem, UString("is of another kind"));
        return;
    }
    UINT32 size = 0;
    if (beside.Size != 0)
        size = (UINT32)item.insertion->bytes.size() / (UINT32)sizeof(INTEL_FIT_ENTRY);
    if (entry.Version != beside.Version || entry.ChecksumValid != beside.ChecksumValid || entry.Size != size)
        addDifference(UModelIndex(), newItem, UString("isn't like the entry next to it"));
    const NewFitEntry added = { newItem, item.besideEntry, item.number };
    newFitEntries.push_back(added);
}

void TreeComparison::compareExpected(const ExpectedItem & item, const UModelIndex & newItem)
{
    if (item.index.isValid())
        oldItems[newItem.internalPointer()] = item.index;
    if (item.besideEntry.isValid())
        compareNewEntry(item, newItem);
    else if (item.insertion || item.replacement)
        compareNewItem(item, newItem);
    else
        compareItems(item.index, newItem);
}

static bool hasFixedPlace(const TreeModel & model, const UModelIndex & index)
{
    const std::vector<ItemRecord> pins = model.records(index, RecordKinds::Pin);
    for (size_t i = 0; i < pins.size(); i++) {
        PIN_RECORD pinRecord = { };
        if (ByteReader(pins[i].data).read(0, pinRecord) && pinRecord.reason != PinReasons::RunsInPlace)
            return true;
    }
    return false;
}

// Whether a padding has its bytes where they were, in one that begins earlier. What is empty in front of unknown
// data belongs to the same item
static bool isInLargerPadding(const TreeModel & oldModel, const UModelIndex & padding, const TreeModel & newModel)
{
    UINT32 offset = 0;
    const UModelIndex found = newModel.findByBase(oldModel.base(padding), UModelIndex(), &offset);
    const UByteArray bytes = oldModel.full(padding);
    return oldModel.type(padding) == Types::Padding
        && newModel.type(found) == Types::Padding
        && newModel.full(found).mid((int)offset, bytes.size()) == bytes;
}

// Looks the items that must not move up by their places
void TreeComparison::comparePlaces(const UModelIndex & index)
{
    const void* const item = index.internalPointer();
    const bool isChanged = replacements.count(item) > 0 || removedItems.count(item) > 0;
    const bool isKept = keptItems.count(item) > 0;
    if (!oldModel.inImage(index) || (isChanged && !isKept))
        return;
    // Those in a raw area with other data were compared by their places
    if (isKept || (looseItems.count(item) == 0 && hasFixedPlace(oldModel, index))) {
        const UINT32 base = oldModel.base(index);
        UModelIndex found = newModel.findByBase(base);
        while (found.isValid()
               && newModel.base(found) == base
               && (newModel.type(found) != oldModel.type(index) || newModel.subtype(found) != subtypeNow(index)))
            found = newModel.parent(found);
        bool isThere = found.isValid() && newModel.base(found) == base;
        // Where the order can differ, another file of the same type can lie there. Empty pad files have no
        // counterparts, as they are only room
        if (isThere && reordered.count(oldModel.parent(index).internalPointer()) > 0) {
            isThere = itemBefore(found) == index;
            if (isRoom(oldModel, index))
                isThere = newModel.full(found) == oldModel.full(index);
        }
        if (!isThere && !(isKept && isInLargerPadding(oldModel, index, newModel)))
            addDifference(index, found, usprintf("has to stay at %Xh, and isn't there", base));
    }
    for (int i = 0; i < oldModel.rowCount(index) && !isChanged; i++)
        comparePlaces(oldModel.index(i, 0, index));
}

// Whether an update is no such any more, or lies in an item with new data that can hold others
bool TreeComparison::isOtherData(const UModelIndex & update) const
{
    for (UModelIndex item = update; item.isValid(); item = oldModel.parent(item)) {
        const std::map<const void*, size_t>::const_iterator found = replacements.find(item.internalPointer());
        const bool isReplaced = found != replacements.end();
        if (removedItems.count(item.internalPointer()) > 0
            || (isReplaced && !isNewUpdate(oldModel, changes.replacements[found->second])))
            return true;
    }
    return false;
}

// Where an entry of a FIT leads now. The parser takes the addresses from the last volume top file, and can't tell
// them without it. The image keeps its size, so each address still means the same place, and the old target tells
// where that is
bool TreeComparison::findNewTarget(const UModelIndex & oldItem, const UModelIndex & newItem,
                                   const ReferenceTarget & oldTarget, ReferenceTarget & newTarget) const
{
    REFERENCE_RECORD reference = { };
    if (addressDiffAround(oldModel, oldItem) == addressDiffAround(newModel, newItem))
        return findEntryTarget(newModel, newItem, reference, newTarget);
    INTEL_FIT_ENTRY entry = { };
    const UByteArray bytes = newModel.header(newItem);
    if (!oldModel.record(oldItem, reference) || !ByteReader(bytes).read(0, entry))
        return false;
    const UINT32 oldPlace = oldModel.base(oldTarget.item) + oldTarget.offset;
    const UINT32 distance = (UINT32)(entry.Address - reference.value);
    newTarget.item = newModel.findByBase(oldPlace + distance, UModelIndex(), &newTarget.offset);
    return newTarget.item.isValid();
}

// Whether a new update begins at the place that an entry leads to
bool TreeComparison::isNewUpdateAt(const ReferenceTarget & target) const
{
    return target.offset == 0
        && std::find(newInserted.begin(), newInserted.end(), target.item) != newInserted.end();
}

// The processor takes its microcode from where the entries of the FIT lead. Each that led to an update has to lead
// to the same one, or to the one that replaced it. One that led to an empty place can lead to a new update there,
// but to no other one
void TreeComparison::compareFitEntries(const UModelIndex & newItem)
{
    for (int i = 0; i < newModel.rowCount(newItem); i++)
        compareFitEntries(newModel.index(i, 0, newItem));
    if (newModel.type(newItem) != Types::IntelFitEntry)
        return;
    const UModelIndex oldItem = itemBefore(newItem);
    REFERENCE_RECORD reference = { };
    ReferenceTarget oldTarget = ReferenceTarget();
    ReferenceTarget newTarget = ReferenceTarget();
    if (!findEntryTarget(oldModel, oldItem, reference, oldTarget) || isOtherData(oldTarget.item))
        return;
    const bool isFound = findNewTarget(oldItem, newItem, oldTarget, newTarget);
    const bool isSame = isFound && itemBefore(newTarget.item) == oldTarget.item;
    if (isStartOfUpdate(oldModel, oldTarget) && (!isSame || !isStartOfUpdate(newModel, newTarget)))
        addDifference(oldItem, newItem, UString("leads to something else than its old update"));
    else if (!isSame
             && isFound
             && newModel.type(newTarget.item) == Types::IntelMicrocode
             && !isNewUpdateAt(newTarget))
        addDifference(oldItem, newItem, UString("leads to an update now, and didn't before"));
}

void TreeComparison::compareNewFitEntries()
{
    for (size_t i = 0; i < newFitEntries.size(); i++) {
        const NewFitEntry & entry = newFitEntries[i];
        REFERENCE_RECORD reference = { };
        ReferenceTarget oldTarget = ReferenceTarget();
        ReferenceTarget newTarget = ReferenceTarget();
        const bool isFound = findEntryTarget(oldModel, entry.beside, reference, oldTarget)
            && findNewTarget(entry.beside, entry.index, oldTarget, newTarget);
        if (!isFound || newTarget.offset != 0 || newTarget.item != newInserted[entry.number])
            addDifference(UModelIndex(), entry.index, UString("doesn't lead to the new update"));
    }
}

std::vector<TreeDifference> TreeComparison::find()
{
    differences.clear();
    goneCbfsFiles.clear();
    newCbfsFiles.clear();
    newFitEntries.clear();
    compareChildren(UModelIndex(), UModelIndex());
    compareMovedCbfsFiles();
    comparePlaces(oldModel.index(0, 0));
    compareFitEntries(newModel.index(0, 0));
    compareNewFitEntries();
    if (differences.size() > MAX_DIFFERENCES)
        differences.resize(MAX_DIFFERENCES);
    return differences;
}

UModelIndex TreeComparison::replaced(const size_t number) const
{
    const std::vector<UModelIndex> items = replacedItems(number);
    return items.empty() ? UModelIndex() : items.front();
}

std::vector<UModelIndex> TreeComparison::replacedItems(const size_t number) const
{
    return number < newReplaced.size() ? newReplaced[number] : std::vector<UModelIndex>();
}

UModelIndex TreeComparison::inserted(const size_t number) const
{
    return number < newInserted.size() ? newInserted[number] : UModelIndex();
}

// The items in one that stayed the same have the same rows as before
UModelIndex TreeComparison::itemBefore(const UModelIndex & after) const
{
    std::vector<int> rows;
    UModelIndex item = after;
    while (item.isValid() && oldItems.count(item.internalPointer()) == 0) {
        rows.push_back(item.row());
        item = newModel.parent(item);
    }
    if (!item.isValid())
        return UModelIndex();
    UModelIndex found = oldItems.find(item.internalPointer())->second;
    if (sameItems.count(item.internalPointer()) == 0)
        return found;
    while (!rows.empty()) {
        const UModelIndex child = oldModel.index(rows.back(), 0, found);
        if (!child.isValid())
            break;
        found = child;
        rows.pop_back();
    }
    return found;
}
