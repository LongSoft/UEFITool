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
#include "compression/lz4.h"
#include "compression/packing.h"
#include "fitentries.h"
#include "formats/amd/amd_psp_file.h"
#include "formats/ami/ami_hash_file.h"
#include "formats/coreboot/coreboot_cbfs.h"
#include "formats/intel/intel_fit.h"
#include "formats/intel/intel_flash_descriptor.h"
#include "formats/intel/intel_microcode.h"
#include "formats/phoenix/phoenix_volume.h"
#include "formats/uefi/uefi_acpi.h"
#include "formats/uefi/uefi_file.h"
#include "formats/uefi/uefi_section.h"
#include "formats/uefi/uefi_volume.h"
#include "newcode.h"
#include "packedstream.h"
#include "protectedranges.h"
#include "rebaseimage.h"
#include "records.h"
#include "renewedhashes.h"
#include "resolver.h"
#include "startorder.h"
#include "types.h"
#include "utility.h"

// Files are aligned to 8 bytes in their volume, and sections to 4 bytes in what holds them
static const UINT32 FILE_ALIGNMENT = 8;
static const UINT32 SECTION_ALIGNMENT = 4;
// A file with microcode grows by multiples of it, so that what follows the updates keeps its alignment
static const UINT32 MICROCODE_FILE_STEP = 0x10;

// The offset of the first byte that differs between two pieces of data of the same size, or that size
static UINT32 firstDifference(const UByteArray & left, const UByteArray & right)
{
    const UINT32 size = (UINT32)left.size();
    const char* const leftBytes = left.constData();
    return (UINT32)(std::mismatch(leftBytes, leftBytes + size, right.constData()).first - leftBytes);
}

// Each round of linking moves less than the one before, if at all
static const size_t MAX_LINK_ROUNDS = 8;

FfsBuilder::FfsBuilder(const TreeModel* treeModel)
    : model(treeModel),
      lastRoomStep(RoomSteps::Window),
      buildCounts(),
      buildsAll(true),
      places(treeModel),
      hasNewCode(false),
      lacksRoomForFiles(false),
      hasNewCbfsParts(false)
{ }

// The volumes that a build gave another order
static std::vector<OtherOrder> otherOrdersIn(const TreeModel & model, const std::vector<BuildLogEntry> & log)
{
    std::vector<OtherOrder> orders;
    for (size_t i = 0; i < log.size(); i++) {
        const bool hasNewStartOrder = log[i].result == BuildResults::Reordered;
        if (!hasNewStartOrder && log[i].result != BuildResults::Passed)
            continue;
        OtherOrder order = { log[i].index, hasNewStartOrder, !hasNewStartOrder };
        if (model.type(order.volume) != Types::Volume)
            order.volume = model.parent(order.volume);
        size_t known = 0;
        while (known < orders.size() && orders[known].volume != order.volume)
            known++;
        if (known == orders.size())
            orders.push_back(order);
        orders[known].hasNewStartOrder = orders[known].hasNewStartOrder || hasNewStartOrder;
        orders[known].hasPassed = orders[known].hasPassed || !hasNewStartOrder;
    }
    return orders;
}

LoggedChanges changesIn(const TreeModel & model, const std::vector<BuildLogEntry> & log)
{
    LoggedChanges changes;
    changes.otherOrders = otherOrdersIn(model, log);
    for (size_t i = 0; i < log.size(); i++) {
        if (log[i].result == BuildResults::Moved && model.type(log[i].index) == Types::CbfsFile)
            changes.movedCbfsFiles.push_back(log[i].index);
        else if (log[i].result == BuildResults::OtherHeader)
            changes.otherHeaders.push_back(log[i].index);
        else if (log[i].result == BuildResults::NewVersion)
            changes.newVersions.push_back(log[i].index);
    }
    return changes;
}

void FfsBuilder::reset()
{
    clearResults();
    protectedBytes.clear();
    replacements.clear();
    newItems.clear();
    newPlaces.clear();
    insertions.clear();
    removedItems.clear();
    removedUpdates.clear();
    changedItems.clear();
    splitRests.clear();
    distances.clear();
    places.clear();
    newReferences.clear();
    fitEntryChanges.clear();
    newHashes.clear();
    packedBefore.clear();
    packedReordered.clear();
    widenedSections.clear();
    passingVolumes.clear();
    newOrders.clear();
    singlePackings.clear();
    movedCbfsFiles.clear();
    headerGrowths.clear();
    versionProblems.clear();
    largeDataIn.clear();
}

void FfsBuilder::clearResults()
{
    logEntries.clear();
    buildCounts = BuildCounts();
    splitData.clear();
    failure = ReplaceResult();
    distance = Distance();
    hasNewCode = false;
    lacksRoomForFiles = false;
    hasNewCbfsParts = false;
    movedUpdates.clear();
    newVersions.clear();
}

// Only the innermost item that can't be built tells the reason, those around it follow
void FfsBuilder::setFailure(const UINT8 error, const UModelIndex & index, const UString & text,
                            const UINT32 missing, const UModelIndex & blockedBy)
{
    std::vector<UModelIndex> causes;
    if (blockedBy.isValid())
        causes.push_back(blockedBy);
    // A build of everything goes on with the item as it was, and says so itself
    if (!buildsAll)
        addLogEntry(index, BuildResults::Failed, text, causes);
    if (failure.error != ReplaceErrors::None)
        return;
    failure.error = error;
    failure.index = index;
    failure.missing = missing;
    failure.blockedBy = blockedBy;
}

USTATUS FfsBuilder::rebuildAll(const UModelIndex & root, UByteArray & image)
{
    reset();
    buildsAll = true;
    image.clear();
    if (!root.isValid())
        return U_INVALID_PARAMETER;
    collectProtectedBytes(root);
    std::sort(protectedBytes.begin(), protectedBytes.end(),
              [](const ProtectedBytes & left, const ProtectedBytes & right) {
                  return std::make_pair(left.start, left.order) < std::make_pair(right.start, right.order);
              });
    (void)findLastEnds(0, protectedBytes.size());
    buildSplitItems(root);
    image = buildItem(root).bytes;
    return U_SUCCESS;
}

// Whether the build comes to an item: it lies in the root, and no item on the way there is left out
bool FfsBuilder::isInBuild(const UModelIndex & root, const UModelIndex & index) const
{
    for (UModelIndex current = index; current.isValid(); current = model->parent(current)) {
        if (model->action(current) == Actions::Remove)
            return false;
        if (current == root)
            return true;
    }
    return false;
}

// Whether an item is the free space of a volume with files, which is laid out anew, or lies behind it. The parser
// looks for no files there
bool FfsBuilder::isPastFiles(const UModelIndex & index) const
{
    const UModelIndex volume = model->parent(index);
    if (!holdsFiles(volume))
        return false;
    for (int i = 0; i <= index.row(); i++) {
        if (model->type(model->index(i, 0, volume)) == Types::FreeSpace)
            return true;
    }
    return false;
}

UINT8 FfsBuilder::checkReplacement(const UModelIndex & root, const ItemReplacement & change)
{
    if (!isInBuild(root, change.index))
        return ReplaceErrors::NoSuchItem;
    if (model->type(change.index) == Types::FreeSpace && isPastFiles(change.index))
        return ReplaceErrors::NotPlaceable;
    const void* const item = change.index.internalPointer();
    if (!replacements.insert(std::make_pair(item, &change)).second)
        return ReplaceErrors::Overlapping;
    changedItems.insert(item);
    return ReplaceErrors::None;
}

// Whether an item holds files that follow each other, or has room for the first one
bool FfsBuilder::holdsFiles(const UModelIndex & index) const
{
    VOLUME_RECORD volumeRecord = { };
    return model->type(index) == Types::Volume
        && model->record(index, volumeRecord)
        && volumeRecord.ffsVersion != 0;
}

// The same for sections
bool FfsBuilder::holdsSections(const UModelIndex & index) const
{
    const UINT8 type = model->type(index);
    SPLIT_ITEM_RECORD splitRecord = { };
    if ((type != Types::File && type != Types::Section) || model->record(index, splitRecord))
        return false;
    if (model->rowCount(index) == 0)
        return type == Types::File && model->bodySize(index) == 0;
    return model->type(model->index(0, 0, index)) == Types::Section;
}

// Whether an item is a microcode update among others that can move, so that some can come and go there
bool FfsBuilder::isUpdateWithPlace(const UModelIndex & index) const
{
    return model->type(index) == Types::IntelMicrocode && holdsMovableMicrocode(model, model->parent(index));
}

UINT8 FfsBuilder::checkInsertion(const UModelIndex & root, const ItemInsertion & insertion)
{
    const UModelIndex & index = insertion.index;
    if (!isInBuild(root, index))
        return ReplaceErrors::NoSuchItem;
    UModelIndex holder = index;
    if (insertion.place != InsertPlaces::Into)
        holder = model->parent(index);
    const bool isFile = holdsFiles(holder);
    size_t smallest = sizeof(EFI_COMMON_SECTION_HEADER);
    if (isFile)
        smallest = sizeof(EFI_FFS_FILE_HEADER);
    const bool isUpdate = insertion.place != InsertPlaces::Into && isUpdateWithPlace(index);
    if (isUpdate)
        smallest = sizeof(INTEL_MICROCODE_HEADER);
    const bool isInFront =
        insertion.place == InsertPlaces::Before && model->type(index) == Types::FreeSpace && isFile;
    if (insertion.place != InsertPlaces::Into && !isInFront && isPastFiles(index))
        return ReplaceErrors::NotPlaceable;
    const bool canHold = isFile || isUpdate || holdsSections(holder);
    if (!canHold || (size_t)insertion.bytes.size() < smallest)
        return ReplaceErrors::NotPlaceable;
    insertions[index.internalPointer()].push_back(newItems.size());
    newItems.push_back(&insertion);
    newPlaces.push_back(UINT32_MAX);
    changedItems.insert(holder.internalPointer());
    return ReplaceErrors::None;
}

UINT8 FfsBuilder::checkRemoval(const UModelIndex & root, const UModelIndex & index)
{
    if (!isInBuild(root, index))
        return ReplaceErrors::NoSuchItem;
    const UModelIndex holder = model->parent(index);
    const bool isFile = model->type(index) == Types::File && holdsFiles(holder);
    const bool isSection = model->type(index) == Types::Section && holdsSections(holder);
    const bool isUpdate = isUpdateWithPlace(index);
    if (!isFile && !isSection && !isUpdate)
        return ReplaceErrors::NotPlaceable;
    if (replacementOf(index) || !removedItems.insert(index.internalPointer()).second)
        return ReplaceErrors::Overlapping;
    if (isUpdate)
        removedUpdates.push_back(index);
    return ReplaceErrors::None;
}

// Whether an item gets other bytes or goes, so that a change in it would be lost
bool FfsBuilder::isOtherwiseChanged(const UModelIndex & index) const
{
    return replacementOf(index) || removedItems.count(index.internalPointer()) > 0;
}

// An item that goes, or that gets lost with other bytes around it, has no place to keep
UINT8 FfsBuilder::checkKept(const UModelIndex & root, const UModelIndex & index) const
{
    if (!isInBuild(root, index))
        return ReplaceErrors::NoSuchItem;
    if (model->type(index) == Types::FreeSpace && isPastFiles(index))
        return ReplaceErrors::NotPlaceable;
    if (removedItems.count(index.internalPointer()) > 0)
        return ReplaceErrors::Overlapping;
    for (UModelIndex holder = model->parent(index); holder.isValid(); holder = model->parent(holder)) {
        if (isOtherwiseChanged(holder))
            return ReplaceErrors::Overlapping;
    }
    return ReplaceErrors::None;
}

void FfsBuilder::collectSplitRests(const UModelIndex & index)
{
    SPLIT_ITEM_REST_RECORD restRecord = { };
    if (model->record(index, restRecord))
        splitRests[restRecord.itemBase] = index;
    for (int i = 0; i < model->rowCount(index); i++)
        collectSplitRests(model->index(i, 0, index));
}

// Marks the items that hold the bytes of another one, which are in two of them where split data goes on at another
// place. Returns false when one of them is replaced as well
bool FfsBuilder::markHolders(const UModelIndex & index)
{
    for (UModelIndex holder = model->parent(index); holder.isValid(); holder = model->parent(holder)) {
        if (isOtherwiseChanged(holder))
            return false;
        changedItems.insert(holder.internalPointer());
        SPLIT_ITEM_RECORD splitRecord = { };
        if (!model->record(holder, splitRecord))
            continue;
        const UModelIndex rest = splitRests[model->base(holder)];
        if (replacementOf(rest))
            return false;
        if (rest.isValid() && changedItems.insert(rest.internalPointer()).second && !markHolders(rest))
            return false;
    }
    return true;
}

const ItemReplacement* FfsBuilder::replacementOf(const UModelIndex & index) const
{
    const std::map<const void*, const ItemReplacement*>::const_iterator found =
        replacements.find(index.internalPointer());
    return found == replacements.end() ? NULL : found->second;
}

ReplaceResult FfsBuilder::replace(const UModelIndex & root, const std::vector<ItemReplacement> & changes,
                                  UByteArray & image)
{
    ItemChanges replacementsOnly;
    replacementsOnly.replacements = changes;
    return build(root, replacementsOnly, image);
}

// Checks each change against its item and those before it. The item of the result is the one a change is about
ReplaceResult FfsBuilder::collectItems(const UModelIndex & root, const ItemChanges & changes,
                                       std::vector<UModelIndex> & changed)
{
    ReplaceResult result = { ReplaceErrors::None, UModelIndex(), 0, UModelIndex(), 0, false };
    if (!root.isValid())
        result.error = ReplaceErrors::NoSuchItem;
    for (size_t i = 0; i < changes.replacements.size() && result.error == ReplaceErrors::None; i++) {
        result.index = changes.replacements[i].index;
        result.error = checkReplacement(root, changes.replacements[i]);
        changed.push_back(result.index);
    }
    for (size_t i = 0; i < changes.removals.size() && result.error == ReplaceErrors::None; i++) {
        result.index = changes.removals[i];
        result.error = checkRemoval(root, changes.removals[i]);
        changed.push_back(result.index);
    }
    for (size_t i = 0; i < changes.insertions.size() && result.error == ReplaceErrors::None; i++) {
        result.index = changes.insertions[i].index;
        result.error = checkInsertion(root, changes.insertions[i]);
        changed.push_back(result.index);
        if (changes.insertions[i].place == InsertPlaces::Into && isOtherwiseChanged(result.index))
            result.error = ReplaceErrors::Overlapping;
    }
    for (size_t i = 0; i < changes.kept.size() && result.error == ReplaceErrors::None; i++) {
        result.index = changes.kept[i];
        result.error = checkKept(root, changes.kept[i]);
    }
    return result;
}

// Checks the changes and finds the items to build
ReplaceResult FfsBuilder::collectChanges(const UModelIndex & root, const ItemChanges & changes)
{
    std::vector<UModelIndex> changed;
    ReplaceResult result = collectItems(root, changes, changed);
    places.keep(changes.kept);
    collectSplitRests(root);
    for (size_t i = 0; i < changed.size() && result.error == ReplaceErrors::None; i++) {
        result.index = changed[i];
        if (!markHolders(changed[i]))
            result.error = ReplaceErrors::Overlapping;
    }
    return result;
}

ReplaceResult FfsBuilder::check(const UModelIndex & root, const ItemChanges & changes)
{
    reset();
    return collectChanges(root, changes);
}

UINT8 FfsBuilder::checkAlone(const UModelIndex & root, const ItemChanges & changes)
{
    reset();
    std::vector<UModelIndex> changed;
    return collectItems(root, changes, changed).error;
}

ReplaceResult FfsBuilder::build(const UModelIndex & root, const ItemChanges & changes, UByteArray & image)
{
    reset();
    buildsAll = false;
    image.clear();
    const ReplaceResult result = collectChanges(root, changes);
    if (result.error != ReplaceErrors::None)
        return result;

    for (size_t i = 0; i < changes.largeDataIn.size(); i++)
        largeDataIn.insert(changes.largeDataIn[i].internalPointer());
    const BuildStart start = { changedItems, newPlaces };
    buildAndCheck(root, image);
    if (lacksRoomForFiles)
        buildWithMoreRoom(root, start, image);
    if (failure.error != ReplaceErrors::None)
        image.clear();
    return failure;
}

void FfsBuilder::buildAndCheck(const UModelIndex & root, UByteArray & image)
{
    buildUntilHashesStay(root, image);
    if (failure.error == ReplaceErrors::None)
        (void)checkPlaces(root, Distance(), root, false);
}

// Forgets where the items of a build came to lie, and what followed from that. What was packed can be used again
void FfsBuilder::startOver(const BuildStart & start)
{
    changedItems = start.changedItems;
    newPlaces = start.newPlaces;
    distances.clear();
    newReferences.clear();
    fitEntryChanges.clear();
    newHashes.clear();
    movedCbfsFiles.clear();
    headerGrowths.clear();
}

// Lets the sections in a volume that were packed anew have a larger window. Returns false if there are none that
// can get one
bool FfsBuilder::widenSectionsIn(const UModelIndex & volume)
{
    bool isAnyWider = false;
    PackedSections::const_iterator section = packedBefore.begin();
    for (; section != packedBefore.end(); ++section) {
        const UModelIndex & index = section->second.index;
        const UINT32 dataSize = (UINT32)section->second.usual.data.size();
        if (isInBuild(volume, index)
            && canWidenWindow(compressionOfSection(model, index), model->body(index), dataSize)
            && widenedSections.insert(index.internalPointer()).second)
            isAnyWider = true;
    }
    return isAnyWider;
}

// Lets the files of a volume pass those that have to stay. Nothing is known of what counts on the order next to
// the SEC and PEI cores
bool FfsBuilder::letFilesPassIn(const UModelIndex & volume, UString & reason)
{
    bool hasStaying = false;
    for (int i = 0; i < model->rowCount(volume); i++) {
        const UModelIndex file = model->index(i, 0, volume);
        const UINT8 type = model->subtype(file);
        if (model->type(file) != Types::File)
            continue;
        if (type == EFI_FV_FILETYPE_SECURITY_CORE || type == EFI_FV_FILETYPE_PEI_CORE) {
            reason = UString("not in a volume with a SEC or PEI core");
            return false;
        }
        hasStaying = hasStaying || places.stayReason(file).reason != StayReasons::None;
    }
    if (!hasStaying)
        reason = UString("nothing stays there");
    else
        passingVolumes.insert(volume.internalPointer());
    return hasStaying;
}

// What a build with more room for a volume ended with
namespace StepEnds {
enum : UINT8 {
    Fits = 0,
    OtherVolume = 1, // The volume has room now, and one that is built later lacks some
    LacksRoom = 2,
    Fails = 3 // For another reason, or in a volume that had room before
};
}

void FfsBuilder::addStep(RoomSearch & search, const UString & name, const UString & text) const
{
    BuildLogEntry entry = { };
    entry.index = search.best.failure.index;
    entry.result = BuildResults::Tried;
    entry.text = name + UString(": ") + text;
    search.steps.push_back(entry);
}

// Whether an item is built after another one: when it is around it, or behind it
static bool isBuiltAfter(const TreeModel* model, const UModelIndex & index, const UModelIndex & other)
{
    std::vector<int> rows;
    for (UModelIndex item = index; item.isValid(); item = model->parent(item))
        rows.insert(rows.begin(), item.row());
    std::vector<int> otherRows;
    for (UModelIndex item = other; item.isValid(); item = model->parent(item))
        otherRows.insert(otherRows.begin(), item.row());
    size_t level = 0;
    while (level < rows.size() && level < otherRows.size() && rows[level] == otherRows[level])
        level++;
    if (level < rows.size() && level < otherRows.size())
        return rows[level] > otherRows[level];
    return rows.size() < otherRows.size();
}

// Builds once more for the volume that lacks room, and says what that gained
UINT8 FfsBuilder::buildStep(RoomSearch & search, const UString & name, UByteArray & image)
{
    const UINT32 missing = search.best.failure.missing;
    startOver(search.start);
    buildAndCheck(search.root, image);
    if (failure.error == ReplaceErrors::None) {
        addStep(search, name, usprintf("fits, %Xh bytes were lacking", missing));
        return StepEnds::Fits;
    }
    if (!lacksRoomForFiles) {
        addStep(search, name, UString("fails for another reason than room"));
        return StepEnds::Fails;
    }
    const UModelIndex & lacking = search.best.failure.index;
    const bool isOtherVolume = failure.index != lacking;
    if (isOtherVolume && !isBuiltAfter(model, failure.index, lacking)) {
        addStep(search, name, usprintf("a volume that had room lacks %Xh bytes", failure.missing));
        return StepEnds::Fails;
    }
    if (isOtherVolume && isInBuild(failure.index, lacking))
        addStep(search, name, usprintf("fits here, but the volume around it lacks %Xh bytes", failure.missing));
    else if (isOtherVolume)
        addStep(search, name, usprintf("fits here, but another volume lacks %Xh bytes", failure.missing));
    else
        addStep(search, name, usprintf("lacks %Xh bytes, %Xh before", failure.missing, missing));
    if (isOtherVolume || failure.missing < missing) {
        const BuildEnd end = { failure, logEntries, buildCounts };
        search.best = end;
        if (failure.missing < search.fewest.failure.missing)
            search.fewest = end;
    }
    return isOtherVolume ? StepEnds::OtherVolume : StepEnds::LacksRoom;
}

UINT8 FfsBuilder::orderOf(const UModelIndex & volume) const
{
    const NewOrders::const_iterator found = newOrders.find(volume.internalPointer());
    return found == newOrders.end() ? (UINT8)FileOrders::Old : found->second.order;
}

bool FfsBuilder::holdsNewOrder(const UModelIndex & section) const
{
    NewOrders::const_iterator found = newOrders.begin();
    while (found != newOrders.end() && !isInBuild(section, found->second.volume))
        ++found;
    return found != newOrders.end();
}

// The volumes in an item whose drivers can get another order: those in packed data that hold a change
void FfsBuilder::collectPackedDrivers(const UModelIndex & index, const BuildStart & start, const bool isPacked,
                                      std::vector<UModelIndex> & volumes) const
{
    if (start.changedItems.count(index.internalPointer()) == 0 || isOtherwiseChanged(index))
        return;
    if (isPacked && holdsFiles(index) && holdsDriversOnly(*model, index))
        volumes.push_back(index);
    const bool isPackedIn = isPacked || packedBefore.count(index.internalPointer()) > 0;
    for (int i = 0; i < model->rowCount(index); i++)
        collectPackedDrivers(model->index(i, 0, index), start, isPackedIn, volumes);
}

// Packs the sections between two volumes only with what was best for the old order, as an order gains about the
// same with all settings, and most don't gain enough. Returns how many bytes all settings can gain at most
UINT32 FfsBuilder::packOnceAround(const UModelIndex & volume, const UModelIndex & around)
{
    UINT32 mostGain = 0;
    for (UModelIndex item = volume; item.isValid() && item != around; item = model->parent(item)) {
        const PackedSections::const_iterator before = packedBefore.find(item.internalPointer());
        if (before == packedBefore.end())
            continue;
        const PackedData & usual = before->second.usual.packed;
        const PackedData & widened = before->second.widened.packed;
        PackingChoice choice;
        choice.hasLargestWindow = !widened.bytes.isEmpty() && widened.bytes.size() < usual.bytes.size();
        choice.attempt = choice.hasLargestWindow ? widened.bestAttempt : usual.bestAttempt;
        singlePackings[item.internalPointer()] = choice;
        // Only LZMA has several, and none but the first is tried for a stream that has the room of the old one
        if (usual.window != 0 && usual.attempts.size() > 1)
            mostGain = std::max(mostGain, largestGain((UINT32)usual.bytes.size()));
    }
    return mostGain;
}

// Tries the orders for one volume, up to the first that fits. The one that lacks the fewest bytes is packed with
// all settings if they can make up for that, and kept if it lacks fewer than the one the volume had. That can be
// another one already, when a volume around it lacks room now
UINT8 FfsBuilder::reorderVolume(RoomSearch & search, const UModelIndex & volume, UByteArray & image)
{
    static const char* const names[] = { "", "by likeness", "by size", "by type and size" };
    const void* const item = volume.internalPointer();
    const UINT32 oldMissing = search.best.failure.missing;
    const UINT32 mostGain = packOnceAround(volume, search.best.failure.index);
    UINT32 fewest = UINT32_MAX;
    const NewOrder before = { volume, orderOf(volume) };
    NewOrder best = before;
    for (UINT8 order = FileOrders::ByLikeness; order <= FileOrders::ByTypeAndSize; order++) {
        const NewOrder tried = { volume, order };
        newOrders[item] = tried;
        const UString name = usprintf("Step 2, another order of drivers (%s)", names[order]);
        const UINT8 end = buildStep(search, name, image);
        if (end == StepEnds::Fits || end == StepEnds::OtherVolume)
            return end;
        if (end == StepEnds::LacksRoom && failure.missing < fewest) {
            fewest = failure.missing;
            best = tried;
        }
    }
    newOrders[item] = best;
    if (fewest <= mostGain) {
        singlePackings.clear();
        const UString name =
            usprintf("Step 2, another order of drivers (%s, with all settings)", names[best.order]);
        const UINT8 end = buildStep(search, name, image);
        if (end == StepEnds::Fits || end == StepEnds::OtherVolume)
            return end;
    }
    if (search.best.failure.missing >= oldMissing) {
        newOrders.erase(item);
        if (before.order != FileOrders::Old)
            newOrders[item] = before;
        singlePackings.clear();
    }
    return StepEnds::LacksRoom;
}

UINT8 FfsBuilder::reorderVolumes(RoomSearch & search, UByteArray & image)
{
    const UModelIndex lacking = search.best.failure.index;
    std::vector<UModelIndex> volumes;
    collectPackedDrivers(lacking, search.start, false, volumes);
    std::stable_sort(volumes.begin(), volumes.end(), [this](const UModelIndex & left, const UModelIndex & right) {
        return model->fullSize(left) > model->fullSize(right);
    });
    UINT8 end = StepEnds::LacksRoom;
    for (size_t i = 0; i < volumes.size() && end == StepEnds::LacksRoom; i++)
        end = reorderVolume(search, volumes[i], image);
    if (!volumes.empty() && end == StepEnds::LacksRoom)
        search.withOtherOrders.insert(lacking.internalPointer());
    return end;
}

UINT8 FfsBuilder::passFiles(RoomSearch & search, UByteArray & image)
{
    const UString name("Step 1, files pass those that stay");
    const UModelIndex lacking = search.best.failure.index;
    UString reason;
    if (!letFilesPassIn(lacking, reason)) {
        addStep(search, name, reason);
        return StepEnds::LacksRoom;
    }
    const UINT8 end = buildStep(search, name, image);
    if (end != StepEnds::OtherVolume)
        search.withOtherOrders.insert(lacking.internalPointer());
    return end;
}

// The last resort, as nothing in an image tells whether its unpacker takes a larger window. The user is asked
// about it, and about another order of drivers too. So the drivers first keep the old one, as that may be enough
UINT8 FfsBuilder::widenWindows(RoomSearch & search, UByteArray & image)
{
    const UString name("Step 3, a larger window");
    if (!widenSectionsIn(search.best.failure.index)) {
        addStep(search, name, UString("nothing here gains from it"));
        return StepEnds::LacksRoom;
    }
    singlePackings.clear();
    if (!newOrders.empty()) {
        const NewOrders orders = newOrders;
        newOrders.clear();
        const UINT8 end = buildStep(search, name + UString(" and the old order of drivers"), image);
        if (end == StepEnds::Fits || end == StepEnds::OtherVolume)
            return end;
        newOrders = orders;
    }
    return buildStep(search, name, image);
}

// Tries the steps for a volume that lacks room, until the image fits. Once it has room, the volume around it can
// lack some, and gets the steps as well. If the image never fits, the end is that of the build that lacked the
// fewest bytes. That can be the one before a volume grew, and then the one around it lacked many more
void FfsBuilder::buildWithMoreRoom(const UModelIndex & root, const BuildStart & start, UByteArray & image)
{
    const BuildEnd first = { failure, logEntries, buildCounts };
    RoomSearch search = { root, start, first, first, std::vector<BuildLogEntry>(), std::set<const void*>() };
    std::set<const void*> triedVolumes;
    triedVolumes.insert(failure.index.internalPointer());
    UINT8 step = RoomSteps::Passing;
    UINT8 end = StepEnds::LacksRoom;
    while (step <= lastRoomStep && end != StepEnds::Fits) {
        if (step == RoomSteps::Passing)
            end = passFiles(search, image);
        else if (step == RoomSteps::Order)
            end = reorderVolumes(search, image);
        else
            end = widenWindows(search, image);
        step++;
        const void* const volume = search.best.failure.index.internalPointer();
        if (end == StepEnds::OtherVolume && triedVolumes.insert(volume).second)
            step = RoomSteps::Passing;
    }
    if (end != StepEnds::Fits) {
        failure = search.fewest.failure;
        failure.hasOtherOrders = search.withOtherOrders.count(failure.index.internalPointer()) > 0;
        logEntries = search.fewest.log;
        buildCounts = search.fewest.counts;
    }
    logEntries.insert(logEntries.begin(), search.steps.begin(), search.steps.end());
}

UByteArray FfsBuilder::buildRoot(const UModelIndex & root)
{
    buildSplitItems(root);
    return buildItem(root).bytes;
}

// Code and the entries of FITs get their new addresses only once all sizes are known. Where code lies in packed
// data, its new addresses can give that another size, which may move items once more
void FfsBuilder::buildUntilPlacesStay(const UModelIndex & root, UByteArray & image)
{
    for (size_t i = 0; i < MAX_LINK_ROUNDS; i++) {
        const std::map<const void*, UINT32> oldDistances = distances;
        const std::vector<UINT32> oldPlaces = newPlaces;
        const std::map<const void*, UINT32> oldGrowths = headerGrowths;
        clearResults();
        image = buildRoot(root);
        const bool isBuilt = failure.error == ReplaceErrors::None;
        const bool hasMovedCode = isBuilt && markMovedCode(root, Distance());
        const bool hasNewReferences = isBuilt && markFitEntries();
        const bool hasNewParts = isBuilt && hasNewCbfsParts;
        const bool isRefused = isBuilt && failure.error != ReplaceErrors::None;
        const bool isAtSamePlaces =
            distances == oldDistances && newPlaces == oldPlaces && headerGrowths == oldGrowths;
        const bool isSettled = isAtSamePlaces && !hasNewReferences && !hasNewParts;
        const bool hasNewAddresses = hasMovedCode || hasNewCode || hasNewReferences || hasNewParts;
        if (isRefused || isSettled || !hasNewAddresses)
            return;
    }
    setFailure(ReplaceErrors::PlacesChange, root, UString("Items move anew each time code is linked"));
}

// An item that is replaced or goes, or that lies in one, has no bytes of its own to write
bool FfsBuilder::isInOtherChange(const UModelIndex & index) const
{
    for (UModelIndex item = index; item.isValid(); item = model->parent(item)) {
        if (isOtherwiseChanged(item))
            return true;
    }
    return false;
}

// The place of the first byte that differs in some ranges of two images, or false if there is none
static bool findFirstChange(const std::vector<ByteRanges> & covered, const UByteArray & oldImage,
                            const UByteArray & image, UINT32 & place)
{
    const UINT64 size = (UINT64)std::min(oldImage.size(), image.size());
    for (size_t i = 0; i < covered.size(); i++) {
        for (size_t j = 0; j < covered[i].size(); j++) {
            const UINT64 start = covered[i][j].first;
            const UINT64 end = std::min(covered[i][j].second, size);
            if (start >= end)
                continue;
            const char* const last = oldImage.constData() + end;
            const char* const found =
                std::mismatch(oldImage.constData() + start, last, image.constData() + start).first;
            if (found == last)
                continue;
            place = (UINT32)(found - oldImage.constData());
            return true;
        }
    }
    return false;
}

// Whether a new flash descriptor or its backup copy gets a hash. The user can want a descriptor without one, and a
// copy only has the hash of the descriptor when it has its other bytes too
static bool needsDescriptorHash(const TreeModel* model, const RenewableHash & hash, const UByteArray & image)
{
    const UModelIndex region = model->parent(hash.holder);
    const UByteArray descriptor = image.mid((int)model->base(region), FLASH_DESCRIPTOR_SIZE);
    return image.mid((int)model->base(hash.holder), FLASH_DESCRIPTOR_SIZE) == descriptor
        && isDescriptorHashSet(descriptor.mid(FLASH_DESCRIPTOR_HASH_OFFSET, FLASH_DESCRIPTOR_HASH_SIZE));
}

// Adds the address and the size of a range that grew to the new hash in front of them
void FfsBuilder::addNewRange(const RenewableHash & hash, const UByteArray & image, NewHash & wanted) const
{
    const std::pair<UINT64, UINT64> covered = coveredIn(hash, image)[0][0];
    const UINT32 size = (UINT32)(covered.second - covered.first);
    AMI_HASH_FILE_RANGE range = { };
    const UByteArray holder = model->full(hash.holder);
    if (!ByteReader(holder).read(hash.offset, range) || range.Size == size)
        return;
    wanted.growth = usprintf(", size %Xh, was %Xh", size, range.Size);
    range.Size = size;
    const int hashSize = sizeof(range.Hash);
    const UByteArray bytes(reinterpret_cast<const char*>(&range), sizeof(range));
    wanted.bytes += bytes.mid(hashSize);
}

// Notes the value a hash needs for the image as it was built. Returns whether it has to change for that. One that
// covers no change keeps its bytes, and so does one that can't be right for all it stands for. New data for the
// item that holds a hash has the one the user wants, except for a flash descriptor: every change to one goes
// through its hash
bool FfsBuilder::markNewHash(const RenewableHash & hash, const UByteArray & oldImage, const UByteArray & image)
{
    const bool isDescriptor = hash.form == StoredHashForms::FlashDescriptor;
    // The data of a file of a CBFS can get another size, so that its hash is calculated with the file
    SPLIT_ITEM_RECORD splitRecord = { };
    if (hash.form == StoredHashForms::CbfsData && !model->record(hash.holder, splitRecord))
        return false;
    if (!isDescriptor && isInOtherChange(hash.holder))
        return false;
    if (isDescriptor && !needsDescriptorHash(model, hash, image))
        return false;
    std::map<UINT32, NewHash> & hashes = newHashes[hash.holder.internalPointer()];
    const std::map<UINT32, NewHash>::const_iterator known = hashes.find(hash.offset);
    const bool isKnown = known != hashes.end();
    NewHash wanted = { hash.holder, UByteArray(), hash.mechanism, UModelIndex(), UString() };
    UINT32 place = 0;
    // A file that comes to a CBFS changes nothing of what the hash covered before
    std::vector<ByteRanges> covered = hash.covered;
    if (hash.form == StoredHashForms::CbfsHeaders)
        covered.push_back(cbfsHeaderRanges(image, hash.cbfsStart));
    if (findFirstChange(covered, oldImage, image, place)) {
        wanted.bytes = hashOver(hash, image);
        wanted.cause = model->findByBase(place);
        if (hash.endsBehindFiles && !wanted.bytes.isEmpty())
            addNewRange(hash, image, wanted);
    }
    if (wanted.bytes.isEmpty()) {
        hashes.erase(hash.offset);
        return isKnown;
    }
    if (isKnown && known->second.bytes == wanted.bytes)
        return false;
    hashes[hash.offset] = wanted;
    changedItems.insert(hash.holder.internalPointer());
    (void)markHolders(hash.holder);
    return true;
}

// The hashes that no signature covers follow the changes under them. A new hash changes the checksums around it
// and the hashes over it, so the image is built until none has to change. One that never settles stays wrong, and
// whoever compares the image with the old one finds that
void FfsBuilder::buildUntilHashesStay(const UModelIndex & root, UByteArray & image)
{
    buildUntilPlacesStay(root, image);
    if (failure.error != ReplaceErrors::None || model->parent(root).isValid())
        return;
    const std::vector<RenewableHash> hashes = renewableHashes(model);
    if (hashes.empty())
        return;
    const UByteArray oldImage = model->full(root);
    for (size_t i = 0; i < MAX_HASH_LEVELS && failure.error == ReplaceErrors::None; i++) {
        bool hasNewHashes = false;
        for (size_t j = 0; j < hashes.size(); j++) {
            if (markNewHash(hashes[j], oldImage, image))
                hasNewHashes = true;
        }
        if (!hasNewHashes)
            return;
        buildUntilPlacesStay(root, image);
    }
}

// How far an item moves with all that is around it
FfsBuilder::Distance FfsBuilder::distanceOf(const UModelIndex & index, const Distance & around) const
{
    Distance own = around;
    const std::map<const void*, UINT32>::const_iterator moved = distances.find(index.internalPointer());
    if (moved != distances.end()) {
        own.inImage += moved->second;
        own.inVolume += moved->second;
    }
    return own;
}

// How far the items in an item move, with it and by its header. Packed data is unpacked to the same address
// wherever it lies
FfsBuilder::Distance FfsBuilder::distanceIn(const UModelIndex & index, const Distance & own) const
{
    Distance inside = own;
    inside.inImage += headerGrowthOf(index);
    inside.inVolume += headerGrowthOf(index);
    if (model->type(index) == Types::Volume)
        inside.inVolume = 0;
    if (isPacked(model, index))
        inside = Distance();
    return inside;
}

// How far the addresses in an item have to move, 0 for all but code that runs in place
UINT32 FfsBuilder::linkDistance(const UModelIndex & index, const Distance & own)
{
    const UINT8 scope = places.scopeOf(index);
    if (scope == LinkScopes::Image)
        return own.inImage;
    return scope == LinkScopes::Volume ? own.inVolume : 0;
}

// Finds the code that runs in place in items that moved, so that the next build links it. What was replaced stays
// as it is
bool FfsBuilder::markMovedCode(const UModelIndex & index, const Distance & around)
{
    const Distance own = distanceOf(index, around);
    const bool isMoved = own.inImage != 0 || own.inVolume != 0;
    if ((!isMoved && changedItems.count(index.internalPointer()) == 0) || replacementOf(index))
        return false;
    bool isFound = linkDistance(index, own) != 0;
    for (int i = 0; i < model->rowCount(index); i++) {
        if (markMovedCode(model->index(i, 0, index), distanceIn(index, own)))
            isFound = true;
    }
    if (isFound)
        changedItems.insert(index.internalPointer());
    return isFound;
}

// Prepares an entry of a FIT for a change that an update needs, or tells why it can't have one
bool FfsBuilder::refuseFitChange(const UModelIndex & update, const UModelIndex & entry, const char* what)
{
    if (!isOtherwiseChanged(entry) && !isOtherwiseChanged(model->parent(entry)) && markHolders(entry)) {
        changedItems.insert(entry.internalPointer());
        return false;
    }
    setFailure(ReplaceErrors::HasToStay, update,
               UString(what) + UString(", but the entry of a FIT that leads to it can't be corrected"), 0, entry);
    return true;
}

// Finds the new addresses for the entries of FITs whose updates moved
bool FfsBuilder::markMovedUpdates()
{
    for (size_t i = 0; i < movedUpdates.size(); i++) {
        const UModelIndex & update = movedUpdates[i].first;
        const std::vector<UModelIndex> entries = places.entriesLeadingTo(update);
        for (size_t k = 0; k < entries.size(); k++) {
            NewReference change = { };
            (void)model->record(entries[k], change.reference); // Without it, nothing would lead to the update
            if (refuseFitChange(update, entries[k], "Would move"))
                return false;
            change.value = valueForMoved(change.reference, distances[update.internalPointer()]);
            change.cause = movedUpdates[i].second;
            newReferences[entries[k].internalPointer()] = change;
        }
    }
    return true;
}

// Whether a FIT leads to a place that had no update
bool FfsBuilder::listsEmptyPlace(const UModelIndex & fit, const UINT32 base)
{
    const std::vector<EmptyMicrocodePlace> & emptyPlaces = places.emptyMicrocodePlaces();
    for (size_t i = 0; i < emptyPlaces.size(); i++) {
        if (emptyPlaces[i].base == base && model->parent(emptyPlaces[i].entry) == fit)
            return true;
    }
    return false;
}

// Finds the entries that FITs get for new updates: one next to each that leads to the update beside a new one
bool FfsBuilder::markNewUpdates()
{
    for (size_t i = 0; i < newItems.size(); i++) {
        const UModelIndex & neighbour = newItems[i]->index;
        if (!isUpdateWithPlace(neighbour))
            continue;
        const std::vector<UModelIndex> entries = places.entriesLeadingTo(neighbour);
        const UINT32 base = model->base(model->parent(neighbour)) + newPlaces[i];
        for (size_t k = 0; k < entries.size(); k++) {
            REFERENCE_RECORD reference = { };
            (void)model->record(entries[k], reference);
            if (listsEmptyPlace(model->parent(entries[k]), base))
                continue;
            if (refuseFitChange(neighbour, entries[k], "Gets a new update beside it"))
                return false;
            const UINT64 address = valueForMoved(reference, base - model->base(neighbour));
            const NewFitEntry entry = { newItems[i]->place, address, i };
            fitEntryChanges[entries[k].internalPointer()].added.push_back(entry);
        }
    }
    return true;
}

bool FfsBuilder::markRemovedUpdates()
{
    for (size_t i = 0; i < removedUpdates.size(); i++) {
        const std::vector<UModelIndex> entries = places.entriesLeadingTo(removedUpdates[i]);
        for (size_t k = 0; k < entries.size(); k++) {
            if (refuseFitChange(removedUpdates[i], entries[k], "Would go"))
                return false;
            fitEntryChanges[entries[k].internalPointer()].removedWith = removedUpdates[i];
        }
    }
    return true;
}

// Finds what FITs need for the updates that moved, came or go, so that the next build writes it. Returns whether
// that is something else than this one had
bool FfsBuilder::markFitEntries()
{
    const std::map<const void*, NewReference> oldReferences = newReferences;
    const FitEntryChanges oldChanges = fitEntryChanges;
    newReferences.clear();
    fitEntryChanges.clear();
    const bool isMarked = markMovedUpdates() && markNewUpdates() && markRemovedUpdates();
    return isMarked && (newReferences != oldReferences || fitEntryChanges != oldChanges);
}

// The alignment a volume asks for, or 1. The parser checks the alignment of volumes of revision 2 at their places
// in the image, unless they are weakly aligned or of an unknown file system
static UINT32 volumeAlignment(const TreeModel* model, const UModelIndex & index)
{
    VOLUME_RECORD volumeRecord = { };
    if (model->type(index) != Types::Volume || !model->record(index, volumeRecord))
        return 1;
    const bool isChecked = volumeRecord.revision == 2
        && !volumeRecord.isWeakAligned
        && model->subtype(index) != Subtypes::UnknownVolume;
    if (!isChecked || volumeRecord.alignment == 0)
        return 1;
    return volumeRecord.alignment;
}

// The same for the volume in the new data of a section
static UINT32 newVolumeAlignment(const ItemReplacement & replacement)
{
    static const UINT32 ALIGNMENT_SHIFT = 16;
    const ByteReader reader(replacement.bytes);
    UINT32 offset = 0;
    if (!replacement.isBody) {
        EFI_COMMON_SECTION_HEADER sectionHeader = { };
        if (!reader.read(0, sectionHeader) || sectionHeader.Type != EFI_SECTION_FIRMWARE_VOLUME_IMAGE)
            return 1;
        offset = sizeof(EFI_COMMON_SECTION_HEADER);
        if (uint24ToUint32(sectionHeader.Size) == EFI_SECTION2_IS_USED)
            offset = sizeof(EFI_COMMON_SECTION_HEADER2);
    }
    EFI_FIRMWARE_VOLUME_HEADER header = { };
    const bool isVolume = reader.read(offset, header) && header.Signature == EFI_FV_SIGNATURE;
    if (!isVolume || header.Revision != 2 || (header.Attributes & EFI_FVB2_WEAK_ALIGNMENT) != 0)
        return 1;
    return 1U << ((header.Attributes & EFI_FVB2_ALIGNMENT) >> ALIGNMENT_SHIFT);
}

// The section alignment that a PE32 image running in place loses when it moves, or 0. Firmware doesn't load one
// at an address that its alignment doesn't allow. One that didn't have it before has nothing to lose
UINT32 FfsBuilder::lostCodeAlignment(const UModelIndex & index, const Distance & own)
{
    const UINT32 moved = linkDistance(index, own);
    if (moved == 0 || model->type(index) != Types::Section)
        return 0;
    const UByteArray image = model->body(index);
    const UINT32 alignment = imageAlignment(image);
    if (alignment <= 1 || moved % alignment == 0)
        return 0;
    UINT64 base = 0;
    if (!imageBaseOf(image, base) || base % alignment != 0)
        return 0;
    return alignment;
}

// A new volume in a section moves with that. It has to keep the alignment that the old one had there, as long as
// it asks for it too. Its other data are the user's to get right
bool FfsBuilder::checkNewVolume(const UModelIndex & index, const ItemReplacement & replacement,
                                const Distance & around)
{
    if (model->type(index) != Types::Section || model->rowCount(index) == 0)
        return true;
    const UModelIndex volume = model->index(0, 0, index);
    const UINT32 alignment = std::min(volumeAlignment(model, volume), newVolumeAlignment(replacement));
    const Distance inside = distanceIn(index, distanceOf(index, around));
    if (inside.inImage % alignment == 0)
        return true;
    setFailure(ReplaceErrors::HasToStay, volume,
               usprintf("Would move, but has to keep its alignment of %Xh", alignment));
    return false;
}

// The layout keeps the files in place that have to stay, or finds no room. A section can still move in its file,
// the last file of a volume begins elsewhere when it gets another size, and the files of a volume in a section
// move with it, where no layout placed them. Moved is the outermost item that went the same way. An item with new
// data only has to stay when it is to be kept, as the other reasons were those of its old data
bool FfsBuilder::checkPlaces(const UModelIndex & index, const Distance & around, const UModelIndex & moved,
                             const bool isInCore)
{
    const ItemReplacement* const replacement = replacementOf(index);
    if (removedItems.count(index.internalPointer()) > 0)
        return true;
    if (replacement && !places.isKept(index))
        return checkNewVolume(index, *replacement, around);
    const Distance own = distanceOf(index, around);
    const bool isMoved = own.inImage != 0 || own.inVolume != 0;
    if (!isMoved && changedItems.count(index.internalPointer()) == 0)
        return true;
    const bool isFile = model->type(index) == Types::File;
    UModelIndex movedWith = moved;
    const bool isMovedAlone = own.inImage != around.inImage || own.inVolume != around.inVolume;
    if (isMovedAlone)
        movedWith = index;
    // The entries that lead to an update follow it, but only out of an item that stays
    const bool isMovedUpdate = isMovedAlone && around.inImage == 0 && places.canMoveAlone(index);
    if (isMoved && !isMovedUpdate && (!isFile || !isMovedAlone)) {
        StayReason reason = places.ownStayReason(index, movedWith);
        const UINT8 subtype = model->subtype(index);
        const bool isCode =
            model->type(index) == Types::Section && (subtype == EFI_SECTION_PE32 || subtype == EFI_SECTION_TE);
        if (reason.reason == StayReasons::None && isInCore && isCode) {
            reason.reason = StayReasons::Core;
            reason.item = index;
        }
        if (reason.reason != StayReasons::None) {
            setFailure(ReplaceErrors::HasToStay, index,
                       UString("Would move, but has to stay, as ") + places.stayReasonToUString(reason), 0,
                       reason.source);
            return false;
        }
        UINT32 alignment = volumeAlignment(model, index);
        if (own.inImage % alignment == 0)
            alignment = lostCodeAlignment(index, own);
        if (alignment != 0) {
            setFailure(ReplaceErrors::HasToStay, index,
                       usprintf("Would move, but has to keep its alignment of %Xh", alignment));
            return false;
        }
    }
    if (replacement)
        return true;
    const UINT8 fileType = model->subtype(index);
    const bool isCore =
        isFile && (fileType == EFI_FV_FILETYPE_SECURITY_CORE || fileType == EFI_FV_FILETYPE_PEI_CORE);
    const bool holdsCore = (isInCore || isCore) && !isPacked(model, index);
    for (int i = 0; i < model->rowCount(index); i++) {
        if (!checkPlaces(model->index(i, 0, index), distanceIn(index, own), movedWith, holdsCore))
            return false;
    }
    return true;
}

void FfsBuilder::setDistance(const UModelIndex & index, const UINT32 from, const UINT32 to)
{
    if (from == to)
        distances.erase(index.internalPointer());
    else
        distances[index.internalPointer()] = to - from;
}

// Links code for the address it moved to
void FfsBuilder::linkCode(const UModelIndex & index, BuiltBytes & item)
{
    const UINT32 headerSize = model->headerSize(index);
    UByteArray body = item.bytes.mid((int)headerSize, (int)model->bodySize(index));
    const UINT32 linkedFurther = linkDistance(index, distance);
    if (linkedFurther == 0 || !rebaseImage(body, linkedFurther))
        return;
    item.bytes = item.bytes.left((int)headerSize) + body + item.bytes.mid((int)headerSize + body.size());
    UString text = usprintf("Linked for an address %Xh further up", linkedFurther);
    if (linkedFurther > INT32_MAX)
        text = usprintf("Linked for an address %Xh further down", 0 - linkedFurther);
    std::vector<UModelIndex> causes;
    if (item.changed.isValid())
        causes.push_back(item.changed);
    else
        item.changed = index;
    addLogEntry(index, BuildResults::Linked, text, causes);
}

// Whether an image states the base that the one at the same offset of the item it replaces stated. That one was
// linked for its place, so this one is too, as when some bytes of a module changed. Code too broken to state a
// base, where the old code was as broken, runs where it did too
static bool keepsOldBase(const UByteArray & oldItem, const std::vector<NewImage> & oldImages,
                         const NewImage & image, const UByteArray & bytes)
{
    UINT64 base = 0;
    const bool hasBase = imageBaseOf(bytes, base);
    for (size_t i = 0; i < oldImages.size(); i++) {
        if (oldImages[i].offset != image.offset)
            continue;
        UINT64 oldBase = 0;
        const bool hadBase = imageBaseOf(oldItem.mid((int)oldImages[i].offset, (int)oldImages[i].size), oldBase);
        if (hasBase == hadBase && oldBase == base)
            return true;
    }
    return false;
}

// Links the code in a new item that gets a place. The images next to it tell for which address. Those that can't
// be linked stay as they are, and so does code in packed data, which firmware unpacks elsewhere and relocates
void FfsBuilder::linkNewCode(const UModelIndex & index, const UModelIndex & holder, const UINT32 place,
                             const bool isFile, UByteArray & item)
{
    if (isPacked(model, holder))
        return;
    UModelIndex volume = holder;
    if (model->type(holder) != Types::Volume)
        volume = volumeWithBytesOf(model, holder);
    VOLUME_RECORD volumeRecord = { };
    if (!model->record(volume, volumeRecord) || volumeRecord.ffsVersion == 0)
        return;
    std::vector<NewImage> images;
    std::vector<NewImage> oldImages;
    UModelIndex replaced;
    UByteArray oldItem;
    if (replacementOf(index)) {
        replaced = index;
        oldItem = model->full(index);
    }
    UINT8 fileType = 0;
    EFI_FFS_FILE_HEADER header;
    if (isFile && ByteReader(item).read(0, header)) {
        images = imagesInFile(item, versionOf(volume), volumeRecord.revision);
        oldImages = imagesInFile(oldItem, volumeRecord.ffsVersion, volumeRecord.revision);
        fileType = header.Type;
    }
    else if (!isFile) {
        UModelIndex file = holder;
        while (model->type(file) != Types::File && file != volume)
            file = model->parent(file);
        images = imagesInSection(item, versionOf(volume));
        oldImages = imagesInSection(oldItem, volumeRecord.ffsVersion);
        fileType = model->subtype(file);
    }
    if (images.empty() || !canRunInPlace(fileType))
        return;
    const VolumeLink link = places.linkIn(volume, replaced);
    if (link.scope == LinkScopes::Nothing)
        return;
    hasNewCode = true;
    // How far the item moves, for the code it keeps from the item it replaces
    UINT32 moved = distance.inVolume;
    if (link.scope == LinkScopes::Image)
        moved = distance.inImage;
    const UINT32 address = place + link.distance + moved;
    for (size_t i = 0; i < images.size(); i++) {
        UByteArray image = item.mid((int)images[i].offset, (int)images[i].size);
        const bool isLinkedBefore = keepsOldBase(oldItem, oldImages, images[i], image);
        if (isLinkedBefore && moved == 0)
            continue;
        const UByteArray oldImage = image;
        const UINT32 start = address + images[i].offset;
        const UINT32 alignment = imageAlignment(image);
        // Code that keeps its linking loses an alignment only if it had it
        const bool hadAlignment = !isLinkedBefore || alignment <= 1 || (start - moved) % alignment == 0;
        const bool isUnaligned = alignment > 1 && start % alignment != 0 && hadAlignment;
        bool isLinked = false;
        if (isLinkedBefore)
            isLinked = rebaseImage(image, moved);
        else
            isLinked = linkImageAt(image, start, link.statesPlace);
        // Code without relocations can come from somebody who linked it for this very place
        if (!isLinked && isLinkedAt(image, start, link.statesPlace))
            continue;
        if (!isLinked) {
            addLogEntry(index, BuildResults::NotLinked,
                        usprintf("Code at %Xh of the new bytes: would run at %Xh, but can't be linked for it",
                                 images[i].offset, start));
            continue;
        }
        if (!isLinkedBefore && link.otherWay.isValid()) {
            setFailure(ReplaceErrors::LinkedTwoWays, index,
                       usprintf("Code at %Xh of the new bytes: the volume has code linked in more than one way, "
                                "and nothing tells which one this code needs",
                                images[i].offset),
                       0, link.otherWay);
            continue;
        }
        if (image != oldImage)
            putImage(item, images[i], image, versionOf(volume));
        const UString text = usprintf("Code at %Xh of the new bytes: linked for %Xh", images[i].offset, start);
        if (isUnaligned)
            addLogEntry(index, BuildResults::Unaligned,
                        text + usprintf(", but asks for an alignment of %Xh", alignment));
        else if (image != oldImage)
            addLogEntry(index, BuildResults::Linked, text);
    }
}

// A hash that is wrong already protects nothing, while one that can't be checked may well be right. A change to
// the bytes of a signature makes it as invalid as one to the bytes it covers
void FfsBuilder::collectProtectedBytes(const UModelIndex & index)
{
    ByteRanges ranges;
    std::set<UINT32> groups;
    const std::vector<ItemRecord> hashes = model->records(index, RecordKinds::Integrity);
    for (size_t i = 0; i < hashes.size(); i++) {
        INTEGRITY_RECORD integrityRecord = { };
        if (!ByteReader(hashes[i].data).read(0, integrityRecord)
            || integrityRecord.result == IntegrityResults::Invalid)
            continue;
        groups.insert(integrityRecord.group);
        const UINT64 start = integrityRecord.offset;
        if (integrityRecord.size > 0)
            ranges.push_back(std::make_pair(start, start + integrityRecord.size));
    }
    const std::vector<ItemRecord> blocks = model->records(index, RecordKinds::SignatureBlock);
    for (size_t i = 0; i < blocks.size(); i++) {
        SIGNATURE_BLOCK_RECORD blockRecord = { };
        if (!ByteReader(blocks[i].data).read(0, blockRecord) || groups.count(blockRecord.group) == 0)
            continue;
        const UINT64 start = blockRecord.offset;
        ranges.push_back(std::make_pair(start, start + blockRecord.size));
    }
    if (hasDroppedRecords(model, index))
        ranges.push_back(std::make_pair((UINT64)0, UINT64_MAX));
    ranges = joined(ranges);
    for (size_t i = 0; i < ranges.size(); i++) {
        const ProtectedBytes bytes = { ranges[i].first, ranges[i].second, 0, protectedBytes.size(), index };
        protectedBytes.push_back(bytes);
    }
    for (int i = 0; i < model->rowCount(index); i++)
        collectProtectedBytes(model->index(i, 0, index));
}

// The ranges are sorted by their start. The one in the middle also keeps the last end of them all, and so do those
// in the middle of each half, down to single ones, so a search leaves out every half that ends too early
UINT64 FfsBuilder::findLastEnds(const size_t first, const size_t last)
{
    if (first >= last)
        return 0;
    const size_t middle = first + (last - first) / 2;
    const UINT64 lastEnd = std::max(findLastEnds(first, middle), findLastEnds(middle + 1, last));
    protectedBytes[middle].lastEnd = std::max(lastEnd, protectedBytes[middle].end);
    return protectedBytes[middle].lastEnd;
}

// Finds the ranges that hold some of the bytes from start to end, as many as a field names
void FfsBuilder::findProtectedBytes(const size_t first, const size_t last, const UINT64 start, const UINT64 end,
                                    std::vector<const ProtectedBytes*> & found) const
{
    if (first >= last || found.size() >= MAX_FIELD_PROTECTORS)
        return;
    const size_t middle = first + (last - first) / 2;
    const ProtectedBytes & bytes = protectedBytes[middle];
    if (bytes.lastEnd <= start)
        return;
    findProtectedBytes(first, middle, start, end, found);
    if (bytes.start >= end)
        return;
    if (start < bytes.end && found.size() < MAX_FIELD_PROTECTORS)
        found.push_back(&bytes);
    findProtectedBytes(middle + 1, last, start, end, found);
}

// The items whose hashes and signatures cover some bytes at the places, each once, in the order of the tree
std::vector<UModelIndex> FfsBuilder::protectorsOf(const ByteRanges & places) const
{
    std::vector<const ProtectedBytes*> found;
    for (size_t i = 0; i < places.size(); i++)
        findProtectedBytes(0, protectedBytes.size(), places[i].first, places[i].second, found);
    std::sort(found.begin(), found.end(),
              [](const ProtectedBytes* left, const ProtectedBytes* right) { return left->order < right->order; });
    std::vector<UModelIndex> holders;
    for (size_t i = 0; i < found.size(); i++) {
        if (holders.empty() || !(holders.back() == found[i]->holder))
            holders.push_back(found[i]->holder);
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
    entry.packedSize = 0;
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
    if (!buildsAll && (replacementOf(index) || changedItems.count(index.internalPointer()) == 0))
        return;
    SPLIT_ITEM_RECORD splitRecord = { };
    BuiltBytes data;
    if (model->record(index, splitRecord) && buildItemsIn(index, data))
        splitData[model->base(index)] = data;
}

FfsBuilder::BuiltBytes FfsBuilder::asIs(const UModelIndex & index) const
{
    BuiltBytes item;
    item.bytes = model->full(index);
    item.tailSize = model->tailSize(index);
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

// The bits of the state of a file are inverted where empty bytes are FFh, and a new file can come with either
// form. One with another state, such as a file that was deleted where it comes from, gets that of a file in use,
// as firmware would leave it out, and perhaps those behind it. The text for the log tells of that
static UString fitState(UByteArray & file, const UINT8 emptyByte)
{
    const int offset = (int)offsetof(EFI_FFS_FILE_HEADER, State);
    if (file.size() <= offset)
        return UString();
    const UINT8 state = (UINT8)file.at(offset);
    const UINT8 inverted = (UINT8)~state;
    if (isValidFileState(state, emptyByte))
        return UString();
    if (isValidFileState(inverted, emptyByte)) {
        file[offset] = (char)inverted;
        return UString();
    }
    const UINT8 inUse = emptyByte ^ (EFI_FILE_HEADER_CONSTRUCTION | EFI_FILE_HEADER_VALID | EFI_FILE_DATA_VALID);
    file[offset] = (char)inUse;
    return usprintf("State: %02Xh, was %02Xh", inUse, state);
}

// A new file or section with its sizes and checksums calculated, as they can't be known before
UByteArray FfsBuilder::buildNewItem(const UModelIndex & index, const UModelIndex & holder, const size_t number)
{
    UByteArray item = newItems[number]->bytes;
    if (isUpdateWithPlace(index))
        return item;
    VOLUME_RECORD volumeRecord = volumeAround(holder);
    const bool isFile = model->type(holder) == Types::Volume;
    if (isFile)
        (void)model->record(holder, volumeRecord);
    const UModelIndex volume = isFile ? holder : model->findParentOfType(holder, Types::Volume);
    if (!fitNewHeader(index, volume, isFile, item))
        return item;
    FieldFacts facts = { };
    facts.ffsVersion = volume.isValid() ? versionOf(volume) : volumeRecord.ffsVersion;
    facts.volumeRevision = volumeRecord.revision;
    std::vector<FieldCalculator> fields = sectionFields();
    if (isFile) {
        fields = fileFields();
        readFileSizes(item, facts);
        const UString state = fitState(item, volumeRecord.emptyByte);
        if (!state.isEmpty())
            addLogEntry(index, BuildResults::Tried, UString("New item: ") + state);
    }
    else {
        readSectionSizes(item, facts);
    }
    if (newPlaces[number] == UINT32_MAX)
        hasNewCode = true; // Perhaps, which the next build tells
    else
        linkNewCode(index, holder, model->base(holder) + newPlaces[number], isFile, item);
    for (size_t i = 0; i < fields.size(); i++) {
        DerivedField field = { };
        if (!fields[i](item, facts, field))
            continue;
        if (field.width < sizeof(UINT64) && field.value >> (8 * field.width) != 0) {
            setFailure(
                ReplaceErrors::SizeTooLarge, index,
                usprintf("New item: %s: %llXh is too large for it", field.name, (unsigned long long)field.value));
            continue;
        }
        const UINT64 stored = storedValue(item, field);
        if (stored == field.value)
            continue;
        writeField(item, field);
        addLogEntry(index, BuildResults::Tried,
                    usprintf("New item: %s: %0*llXh, was %0*llXh", field.name, field.digits,
                             (unsigned long long)field.value, field.digits, (unsigned long long)stored));
    }
    return item;
}

static const char* insertPlaceName(const UINT8 place)
{
    switch (place) {
        case InsertPlaces::Before: return "in front of it";
        case InsertPlaces::Behind: return "behind it";
    }
    return "in it";
}

// Adds the new items that go to one place of an item
bool FfsBuilder::insertItems(const UModelIndex & index, const UINT8 place, std::vector<VolumePart> & parts)
{
    const std::map<const void*, std::vector<size_t>>::const_iterator found =
        insertions.find(index.internalPointer());
    if (found == insertions.end())
        return false;
    UModelIndex holder = index;
    if (place != InsertPlaces::Into)
        holder = model->parent(index);
    const size_t count = parts.size();
    for (size_t i = 0; i < found->second.size(); i++) {
        const size_t number = found->second[i];
        if (newItems[number]->place != place)
            continue;
        VolumePart part = { UModelIndex(), buildNewItem(index, holder, number), number, UModelIndex() };
        if (place != InsertPlaces::Into)
            part.neighbour = index;
        parts.push_back(part);
        addLogEntry(index, BuildResults::Inserted,
                    usprintf("New item of %Xh bytes ", (UINT32)part.bytes.size())
                        + UString(insertPlaceName(place)));
    }
    return parts.size() > count;
}

// Whether a new item goes between two that follow each other
bool FfsBuilder::insertsBetween(const UModelIndex & first, const UModelIndex & second) const
{
    const struct {
        UModelIndex index;
        UINT8 place;
    } sides[] = { { first, InsertPlaces::Behind }, { second, InsertPlaces::Before } };
    for (size_t i = 0; i < sizeof(sides) / sizeof(sides[0]); i++) {
        const std::map<const void*, std::vector<size_t>>::const_iterator found =
            insertions.find(sides[i].index.internalPointer());
        for (size_t k = 0; found != insertions.end() && k < found->second.size(); k++) {
            if (newItems[found->second[k]]->place == sides[i].place)
                return true;
        }
    }
    return false;
}

// Adds the new items that go into an item behind the last section, or where a volume has room
bool FfsBuilder::insertInto(const UModelIndex & index, std::vector<VolumePart> & parts)
{
    std::vector<VolumePart> added;
    if (!insertItems(index, InsertPlaces::Into, added))
        return false;
    size_t position = parts.size();
    UINT32 mostRoom = 0;
    for (size_t i = 0; i < parts.size() && model->type(index) == Types::Volume; i++) {
        if (!parts[i].index.isValid())
            continue;
        if (model->type(parts[i].index) == Types::FreeSpace) {
            position = i;
            break;
        }
        const bool isPad = model->subtype(parts[i].index) == EFI_FV_FILETYPE_PAD;
        if (isPad && (UINT32)parts[i].bytes.size() > mostRoom) {
            mostRoom = (UINT32)parts[i].bytes.size();
            position = i + 1;
        }
    }
    parts.insert(parts.begin() + (std::ptrdiff_t)position, added.begin(), added.end());
    return true;
}

// Whether an update that is to go can, as nothing but entries of FITs leads to it
bool FfsBuilder::checkUpdateGoes(const UModelIndex & update)
{
    if (places.canMoveAlone(update))
        return true;
    const StayReason reason = places.ownStayReason(update, update);
    setFailure(ReplaceErrors::HasToStay, update,
               UString("Can't go, but has to stay, as ") + places.stayReasonToUString(reason), 0, reason.source);
    return false;
}

bool FfsBuilder::hasFitEntryChanges(const UModelIndex & index) const
{
    if (model->type(index) != Types::IntelFit)
        return false;
    for (int i = 0; i < model->rowCount(index); i++) {
        if (fitEntryChanges.count(model->index(i, 0, index).internalPointer()) > 0)
            return true;
    }
    return false;
}

// Adds the entries for new updates that go to one side of an entry. They are like that one but for the address
void FfsBuilder::addFitEntries(const UModelIndex & entry, const UINT8 place, std::vector<UByteArray> & entries)
{
    const FitEntryChanges::const_iterator change = fitEntryChanges.find(entry.internalPointer());
    if (change == fitEntryChanges.end())
        return;
    REFERENCE_RECORD reference = { };
    (void)model->record(entry, reference);
    for (size_t i = 0; i < change->second.added.size(); i++) {
        const NewFitEntry & added = change->second.added[i];
        if (added.place != place)
            continue;
        UByteArray bytes = model->full(entry);
        const DerivedField address = { "Address", reference.field, reference.width, 0, false, added.address };
        writeField(bytes, address);
        describeMicrocode(bytes, newItems[added.newItem]->bytes);
        entries.push_back(bytes);
        buildCounts.changed += 1;
        addLogEntry(entry, BuildResults::Inserted,
                    UString("New entry ")
                        + UString(insertPlaceName(place))
                        + usprintf(", with the address %016llXh", (unsigned long long)added.address),
                    std::vector<UModelIndex>(1, newItems[added.newItem]->index));
    }
}

// Puts the entries of a FIT together when some come or go. Unused ones make room for new ones
void FfsBuilder::buildFitBody(const UModelIndex & index, BuiltBytes & data)
{
    const size_t oldCount = (size_t)model->rowCount(index);
    std::vector<UByteArray> entries;
    for (int i = 0; i < model->rowCount(index); i++) {
        const UModelIndex entry = model->index(i, 0, index);
        addFitEntries(entry, InsertPlaces::Before, entries);
        const FitEntryChanges::const_iterator change = fitEntryChanges.find(entry.internalPointer());
        if (change != fitEntryChanges.end() && change->second.removedWith.isValid())
            addLogEntry(entry, BuildResults::Removed, UString("Removed with its update"),
                        std::vector<UModelIndex>(1, change->second.removedWith));
        else
            entries.push_back(buildItem(entry).bytes);
        addFitEntries(entry, InsertPlaces::Behind, entries);
        if (change != fitEntryChanges.end() && !data.changed.isValid())
            data.changed = entry;
    }
    const std::vector<UModelIndex> causes(1, data.changed);
    const size_t dropped = dropUnusedEntries(entries, oldCount);
    if (dropped > 0)
        addLogEntry(index, BuildResults::Tried,
                    usprintf("Unused entries that give their places to new ones: %u", (UINT32)dropped), causes);
    for (size_t i = 0; i < entries.size(); i++)
        data.bytes += entries[i];
    data.header = fitHeaderFor(model->header(index), entries.size());
    if (entries.size() == oldCount)
        return;
    buildCounts.changed += 1;
    addLogEntry(index, BuildResults::Changed,
                usprintf("Number of entries: %u, was %u", (UINT32)entries.size(), (UINT32)oldCount), causes);
}

// Whether FITs have another size, and no other item does
static bool onlyFitsHaveOtherSizes(const TreeModel* model, const std::vector<VolumePart> & parts)
{
    size_t fits = 0;
    for (size_t i = 0; i < parts.size(); i++) {
        const UModelIndex & item = parts[i].index;
        if ((UINT32)parts[i].bytes.size() == model->fullSize(item))
            continue;
        if (model->type(item) != Types::IntelFit)
            return false;
        fits++;
    }
    return fits > 0;
}

// Puts the items in an item one after the other, with the bytes that align them. Returns false when there are
// none, or when they don't fill the item
bool FfsBuilder::buildItemsIn(const UModelIndex & index, BuiltBytes & data)
{
    data = BuiltBytes();
    if (hasFitEntryChanges(index)) {
        buildFitBody(index, data);
        return true;
    }
    std::vector<VolumePart> parts;
    bool hasOtherSizes = false;
    bool hasOtherItems = false;
    for (int i = 0; i < model->rowCount(index); i++) {
        const UModelIndex child = model->index(i, 0, index);
        if (model->action(child) == Actions::Remove)
            continue;
        const bool isRemoved = removedItems.count(child.internalPointer()) > 0;
        const bool isInserted = insertItems(child, InsertPlaces::Before, parts);
        if ((isRemoved || isInserted) && !data.changed.isValid())
            data.changed = child;
        hasOtherItems = hasOtherItems || isRemoved || isInserted;
        if (isRemoved) {
            addLogEntry(child, BuildResults::Removed, UString("Removed"));
            // The ones behind an update move into its place
            const VolumePart gap = { child, UByteArray(), 0, UModelIndex() };
            if (isUpdateWithPlace(child) && !checkUpdateGoes(child))
                return false;
            if (isUpdateWithPlace(child))
                parts.push_back(gap);
            (void)insertItems(child, InsertPlaces::Behind, parts);
            continue;
        }
        const BuiltBytes item = buildItem(child);
        const VolumePart part = { child, item.bytes, 0, UModelIndex() };
        parts.push_back(part);
        // With another header, the data begin elsewhere even in an item of the same size
        hasOtherSizes =
            hasOtherSizes || (UINT32)item.bytes.size() != model->fullSize(child) || headerGrowthOf(child) != 0;
        data.bytes += item.bytes;
        data.bytes += buildAlignmentBytes(child, (UINT32)data.bytes.size());
        if (!data.changed.isValid())
            data.changed = item.changed;
        if (insertItems(child, InsertPlaces::Behind, parts)) {
            hasOtherItems = true;
            if (!data.changed.isValid())
                data.changed = child;
        }
    }
    if (insertInto(index, parts)) {
        hasOtherItems = true;
        if (!data.changed.isValid())
            data.changed = index;
    }
    if (parts.empty() && !hasOtherItems)
        return false;
    // A file from another part of a CBFS can be the only change
    for (size_t i = 0; i < movedCbfsFiles.size(); i++) {
        if (movedCbfsFiles[i].part != index)
            continue;
        hasOtherSizes = true;
        if (!data.changed.isValid())
            data.changed = movedCbfsFiles[i].changed;
    }
    hasOtherSizes = hasOtherSizes || hasOtherItems || orderOf(index) != FileOrders::Old;
    if (hasOtherSizes && failure.error != ReplaceErrors::None)
        return false;
    // The rules for places are those of FFS files, and nothing is known to move in volumes with anything else. A
    // FIT among other data in a volume isn't a file
    const bool changesFitsOnly = !hasOtherItems && onlyFitsHaveOtherSizes(model, parts);
    if (hasOtherSizes && holdsFiles(index) && !changesFitsOnly)
        return placeFiles(index, parts, data);
    // The ones below only look at items that have another size, and here a file can come from elsewhere
    if (hasOtherSizes && !hasOtherItems && model->type(index) == Types::CbfsFileSystem)
        return placeCbfsFiles(index, parts, data);
    if (hasOtherSizes && canPlaceMicrocode(index, parts))
        return placeMicrocode(index, parts, data);
    if (hasOtherSizes && !hasOtherItems && canUsePaddingBehind(index, parts))
        return usePaddingBehind(parts, data);
    if (hasOtherSizes && !hasOtherItems && holdsCbfsSegments(model, index))
        return joinSegments(index, parts, data);
    if (hasOtherSizes)
        return joinItems(index, parts, data);
    for (size_t i = 0; i < parts.size(); i++)
        distances.erase(parts[i].index.internalPointer());
    const UINT32 size = (UINT32)model->wholeBody(index).size();
    if ((UINT32)data.bytes.size() != size) {
        addLogEntry(index, BuildResults::Copied,
                    usprintf("Copied, its items have %Xh bytes of its %Xh", (UINT32)data.bytes.size(), size));
        setFailure(ReplaceErrors::ItemsDontFill, index,
                   usprintf("Its items have %Xh bytes of its %Xh", (UINT32)data.bytes.size(), size));
        return false;
    }
    return true;
}

void FfsBuilder::logLayout(const UModelIndex & index, const std::vector<VolumePart> & parts,
                           const VolumeLayout & layout)
{
    for (size_t i = 0; i < layout.staying.size(); i++) {
        const StayReason & reason = layout.staying[i].reason;
        std::vector<UModelIndex> causes;
        if (reason.item != parts[layout.staying[i].part].index)
            causes.push_back(reason.item);
        if (reason.source.isValid())
            causes.push_back(reason.source);
        UString text = UString("Stays, as ") + places.stayReasonToUString(reason);
        if (!places.isKnownToParser(reason))
            text += UString(", which the parser has no pin for");
        addLogEntry(parts[layout.staying[i].part].index, BuildResults::Stays, text, causes);
    }
    addLogEntry(index, BuildResults::Tried,
                usprintf("Laid out anew: items %u, staying %u, room in empty pad files %Xh", (UINT32)parts.size(),
                         (UINT32)layout.staying.size(), layout.oldRoom));
}

// How many bytes at the end would be enough. Files that may pass one that has to stay don't need the room in front
// of it
static UINT32 missingRoomIn(const VolumeLayout & layout)
{
    return layout.missing > 0 && layout.missingAtEnd > 0 ? layout.missingAtEnd : layout.missing;
}

// How many fewer bytes would be enough on one of both sides of an item that stays
static UINT32 fewestMissingIn(const VolumeLayout & layout)
{
    return std::min(layout.missing, missingRoomIn(layout));
}

// Files that are on the other side of one that has to stay now, which is the reason. A new one isn't in the tree,
// so its volume stands for it
void FfsBuilder::logPassed(const UModelIndex & index, const std::vector<VolumePart> & parts,
                           const VolumeLayout & layout)
{
    for (size_t i = 0; i < layout.passed.size(); i++) {
        const PassedPart & passed = layout.passed[i];
        const UModelIndex & file = parts[passed.part].index;
        size_t number = 0;
        while (number < layout.moved.size() && layout.moved[number].part != passed.part)
            number++;
        if (number == layout.moved.size())
            continue;
        const MovedPart & moved = layout.moved[number];
        const char* const place = passed.isBehind ? "behind" : "in front of";
        const std::vector<UModelIndex> causes(1, parts[passed.stayingPart].index);
        if (file.isValid())
            addLogEntry(file, BuildResults::Passed,
                        usprintf("Moved from %Xh to %Xh, %s one that stays", moved.from, moved.to, place), causes);
        else
            addLogEntry(index, BuildResults::Passed,
                        usprintf("New item: placed at %Xh, %s one that stays", moved.to, place), causes);
    }
}

// How many of the parts of a volume are files, without its pad files
static UINT32 filesIn(const TreeModel* model, const std::vector<VolumePart> & parts)
{
    UINT32 files = 0;
    for (size_t i = 0; i < parts.size(); i++) {
        const UModelIndex & index = parts[i].index;
        const bool isFile = !index.isValid() || model->type(index) == Types::File;
        if (isFile && (!index.isValid() || model->subtype(index) != EFI_FV_FILETYPE_PAD))
            files++;
    }
    return files;
}

// Whether a volume ends at 4 GB, where the processor starts. Its addresses count from there, so with another size
// it would begin at another one, while its volume top file and its code still have the old
static bool endsAt4GB(const TreeModel* model, const UModelIndex & volume)
{
    UINT32 distance = 0;
    if (model->compressed(volume) || !findAddress(model, volume, distance))
        return false;
    return (UINT32)(model->base(volume) + model->fullSize(volume) + distance) == 0;
}

// Gives the files of a volume their places after one of them got another size. A volume in a file grows when it
// has too little room, by whole blocks
bool FfsBuilder::placeFiles(const UModelIndex & index, const std::vector<VolumePart> & parts, BuiltBytes & data)
{
    const UINT8 around = model->type(model->parent(index));
    const bool isInFile = around == Types::Section || around == Types::File;
    const bool canGrow = isInFile && !endsAt4GB(model, index);
    EFI_FV_BLOCK_MAP_ENTRY blocks = { };
    const UByteArray header = model->header(index);
    (void)ByteReader(header).read(sizeof(EFI_FIRMWARE_VOLUME_HEADER), blocks);
    const UINT32 oldSize = model->bodySize(index);
    UINT64 size = oldSize;
    LayoutFreedom freedom;
    freedom.canPass = passingVolumes.count(index.internalPointer()) > 0;
    freedom.order = orderOf(index);
    freedom.ffsVersion = versionOf(index);
    VolumeLayout layout = layOutVolume(model, places, index, parts, oldSize, freedom);
    logLayout(index, parts, layout);
    if (layout.missing > 0 && isInFile && !canGrow)
        addLogEntry(index, BuildResults::Tried,
                    UString("Can't grow, as it ends at 4 GB, and would begin at another address"));
    while (layout.missing > 0 && canGrow && blocks.Length != 0) {
        const UINT32 missing = missingRoomIn(layout);
        addLogEntry(index, BuildResults::Tried, usprintf("Body of %Xh bytes: lacks %Xh", (UINT32)size, missing));
        size += ((UINT64)missing + blocks.Length - 1) / blocks.Length * blocks.Length;
        if (size > INT32_MAX)
            break;
        // More room at the end is no help when the item in the way lies in front of it
        const VolumeLayout larger = layOutVolume(model, places, index, parts, (UINT32)size, freedom);
        if (missingRoomIn(larger) >= missing)
            break;
        layout = larger;
    }
    if (layout.keepsSize.isValid()) {
        UString text("Has to end with its volume, so its size has to be a multiple of 8 bytes");
        if (layout.endProblem == EndProblems::Unaligned)
            text = UString("Has to end with its volume, so its size can change only by the alignment of its data");
        else if (layout.endProblem == EndProblems::Pinned)
            text = UString("Has to end with its volume and stay where it begins, so it has to keep its size");
        setFailure(ReplaceErrors::OtherSize, layout.keepsSize, text);
        return false;
    }
    if (layout.missing > 0) {
        UString text = usprintf("Lacks %Xh bytes in front of its end", layout.missing);
        if (layout.blockedBy.isValid())
            text = usprintf("Lacks %Xh bytes in front of an item that stays", layout.missing);
        const UINT32 fewest = fewestMissingIn(layout);
        if (fewest < layout.missing)
            text += usprintf(", and %Xh with files behind it", fewest);
        lacksRoomForFiles = failure.error == ReplaceErrors::None;
        setFailure(ReplaceErrors::NoRoom, index, text, fewest, layout.blockedBy);
        return false;
    }
    data.bytes = layout.body;
    data.usedSpace = layout.usedSpace;
    addLogEntry(index, BuildResults::Tried,
                usprintf("Fits, %Xh bytes between items are empty now", layout.newRoom));
    const std::vector<UModelIndex> causes(1, data.changed);
    for (size_t i = 0; i < layout.shortened.size(); i++) {
        const MovedPart & pad = layout.shortened[i];
        addLogEntry(parts[pad.part].index, BuildResults::Tried,
                    usprintf("Gives %Xh bytes of room in front of what something points at", pad.to - pad.from),
                    causes);
    }
    if (layout.reordered > 0) {
        static const char* const names[] = { "", "likeness", "size", "type and size" };
        const char* const words = layout.reordered == 1 ? "changes places" : "change places";
        addLogEntry(index, BuildResults::Reordered,
                    usprintf("Files in another order, by %s: %u of %u %s", names[freedom.order],
                             (UINT32)layout.reordered, filesIn(model, parts), words),
                    causes);
    }
    logPassed(index, parts, layout);
    std::set<size_t> passedParts;
    for (size_t i = 0; i < layout.passed.size(); i++)
        passedParts.insert(layout.passed[i].part);
    for (size_t i = 0; i < layout.moved.size(); i++) {
        const MovedPart & moved = layout.moved[i];
        if (!parts[moved.part].index.isValid()) {
            newPlaces[parts[moved.part].newItem] = moved.to;
            addLogEntry(index, BuildResults::Tried, usprintf("New item: placed at %Xh", moved.to));
            continue;
        }
        setDistance(parts[moved.part].index, moved.from, moved.to);
        if (passedParts.count(moved.part) == 0)
            addLogEntry(parts[moved.part].index, BuildResults::Moved,
                        usprintf("Moved from %Xh to %Xh", moved.from, moved.to), causes);
    }
    if (size != oldSize)
        addLogEntry(index, BuildResults::Grown, usprintf("Body grown from %Xh to %Xh", oldSize, (UINT32)size),
                    causes);
    return true;
}

// The item of a part, or for a new one the item it is next to
static UModelIndex itemOf(const VolumePart & part)
{
    if (part.index.isValid())
        return part.index;
    return part.neighbour;
}

// Whether an item has places for microcode updates, and only those in it got another size, or a FIT there did
bool FfsBuilder::canPlaceMicrocode(const UModelIndex & index, const std::vector<VolumePart> & parts) const
{
    for (size_t i = 0; i < parts.size(); i++) {
        const UModelIndex & item = parts[i].index;
        if (item.isValid() && (UINT32)parts[i].bytes.size() == model->fullSize(item))
            continue;
        const UINT8 type = model->type(itemOf(parts[i]));
        if (type != Types::IntelMicrocode && type != Types::IntelFit)
            return false;
    }
    return holdsMovableMicrocode(model, index);
}

void FfsBuilder::refuseMicrocode(const UModelIndex & index, const MicrocodeLayout & layout, const UINT32 largest)
{
    if (failure.error == ReplaceErrors::None)
        failure.largest = largest;
    if (layout.isUpdateInTheWay) {
        const StayReason reason = places.ownStayReason(layout.blockedBy, layout.blockedBy);
        setFailure(ReplaceErrors::HasToStay, layout.blockedBy,
                   usprintf("Would move for %Xh bytes in front of it, but has to stay, as ", layout.missing)
                       + places.stayReasonToUString(reason),
                   layout.missing, reason.source);
        return;
    }
    if (layout.isAtSwapBlock) {
        setFailure(ReplaceErrors::OtherBootBlock, index,
                   usprintf("Lacks %Xh bytes in front of a block that a top swap exchanges", layout.missing),
                   layout.missing);
        return;
    }
    UString text = usprintf("Lacks %Xh bytes in front of its end", layout.missing);
    if (layout.blockedBy.isValid())
        text = usprintf("Lacks %Xh bytes in front of an item that stays", layout.missing);
    if (model->type(layout.blockedBy) == Types::IntelFitEntry)
        text = usprintf("Lacks %Xh bytes in front of the place that an entry of a FIT leads to", layout.missing);
    setFailure(ReplaceErrors::NoRoom, index, text, layout.missing, layout.blockedBy);
}

// Gives the microcode updates in an item their places after one of them got another size. Only a file or section
// grows when it has too little room, and what is behind it then moves as for any other one
bool FfsBuilder::placeMicrocode(const UModelIndex & index, const std::vector<VolumePart> & parts,
                                BuiltBytes & data)
{
    const UINT8 type = model->type(index);
    const UINT32 oldSize = model->bodySize(index);
    UINT64 size = oldSize;
    UINT32 triedSize = oldSize;
    MicrocodeLayout layout = layOutMicrocode(model, places, index, parts, oldSize);
    const bool isAtEnd = layout.missing > 0 && !layout.blockedBy.isValid() && !layout.isAtSwapBlock;
    if (isAtEnd && (type == Types::File || type == Types::Section)) {
        addLogEntry(index, BuildResults::Tried,
                    usprintf("Body of %Xh bytes: lacks %Xh for its microcode", oldSize, layout.missing));
        size += ((UINT64)layout.missing + MICROCODE_FILE_STEP - 1) / MICROCODE_FILE_STEP * MICROCODE_FILE_STEP;
        if (size <= INT32_MAX)
            triedSize = (UINT32)size;
        layout = layOutMicrocode(model, places, index, parts, triedSize);
    }
    if (layout.missing > 0) {
        refuseMicrocode(index, layout, largestMicrocodeThatFits(model, places, index, parts, triedSize));
        return false;
    }
    data.bytes = layout.body;
    const std::vector<UModelIndex> causes(1, data.changed);
    for (size_t i = 0; i < parts.size(); i++)
        distances.erase(parts[i].index.internalPointer());
    for (size_t i = 0; i < layout.moved.size(); i++) {
        const MovedPart & moved = layout.moved[i];
        const UModelIndex & item = parts[moved.part].index;
        setDistance(item, moved.from, moved.to);
        movedUpdates.push_back(std::make_pair(item, data.changed));
        addLogEntry(item, BuildResults::Moved, usprintf("Moved from %Xh to %Xh", moved.from, moved.to), causes);
    }
    for (size_t i = 0; i < layout.added.size(); i++) {
        const AddedPart & added = layout.added[i];
        newPlaces[parts[added.part].newItem] = added.place;
        UString text = usprintf("New item: placed at %Xh", added.place);
        std::vector<UModelIndex> entries;
        if (added.entry.isValid()) {
            text += UString(", where an entry of a FIT leads to already");
            entries.push_back(added.entry);
        }
        addLogEntry(parts[added.part].neighbour, BuildResults::Tried, text, entries);
    }
    for (size_t i = 0; i < layout.taken.size(); i++) {
        const TakenRoom & room = layout.taken[i];
        addLogEntry(parts[room.part].index, BuildResults::Tried,
                    usprintf("Gives %Xh of the %Xh empty bytes in front of its data", room.taken, room.room),
                    causes);
    }
    if (size != oldSize)
        addLogEntry(index, BuildResults::Grown, usprintf("Body grown from %Xh to %Xh", oldSize, (UINT32)size),
                    causes);
    return true;
}

// Whether only compressed BIOS binaries and FITs have other sizes, in an item that keeps its own. Directories tell
// the PSP where to find everything there, and firmware finds a FIT by its address, so nothing moves. A file or
// section grows with a binary at its end
bool FfsBuilder::canUsePaddingBehind(const UModelIndex & index, const std::vector<VolumePart> & parts) const
{
    const UINT8 type = model->type(index);
    const bool canGrow = type == Types::File || type == Types::Section;
    for (size_t i = 0; i < parts.size(); i++) {
        const UModelIndex & item = parts[i].index;
        if ((UINT32)parts[i].bytes.size() == model->fullSize(item) && headerGrowthOf(item) == 0)
            continue;
        const bool isFit = model->type(item) == Types::IntelFit;
        const bool isLast = i + 1 == parts.size();
        if (!isFit && (!isCompressedBios(model, item) || (canGrow && isLast)))
            return false;
    }
    return true;
}

// The padding of empty bytes that a part begins with, if no change is about it. The parser puts files that lie in
// a padding into one around them
static UModelIndex emptyPaddingAt(const TreeModel* model, const VolumePart & part)
{
    UModelIndex padding = part.index;
    while (model->type(padding) == Types::Padding && model->rowCount(padding) > 0)
        padding = model->index(0, 0, padding);
    const UByteArray bytes = model->full(padding);
    const bool isEmpty =
        model->type(padding) == Types::Padding && isEmptyPlace(bytes) && part.bytes.left(bytes.size()) == bytes;
    return isEmpty ? padding : UModelIndex();
}

// How many empty bytes lie behind a part in a padding, up to the first one that something points at, and what ends
// them
UINT32 FfsBuilder::roomBehind(const std::vector<VolumePart> & parts, const size_t part, UModelIndex & padding,
                              UModelIndex & blockedBy)
{
    padding = UModelIndex();
    blockedBy = UModelIndex();
    if (part + 1 == parts.size())
        return 0;
    const UModelIndex & next = parts[part + 1].index;
    blockedBy = next;
    padding = emptyPaddingAt(model, parts[part + 1]);
    if (!padding.isValid() || places.isKept(next) || places.isKept(padding) || places.isPinned(padding))
        return 0;
    blockedBy = UModelIndex();
    if (padding != next)
        blockedBy = model->index(padding.row() + 1, 0, model->parent(padding));
    else if (part + 2 < parts.size())
        blockedBy = parts[part + 2].index;
    return places.firstReferencedByte(padding, &blockedBy);
}

// The changes that gave a compressed BIOS binary another size: those that its data was packed again for, as the
// log has them, or its own
std::vector<UModelIndex> FfsBuilder::causesOfSize(const UModelIndex & index) const
{
    for (size_t i = logEntries.size(); i > 0; i--) {
        const UINT8 result = logEntries[i - 1].result;
        const bool isCause = result == BuildResults::Packed
            || (result == BuildResults::Changed && model->type(index) == Types::IntelFit);
        if (logEntries[i - 1].index == index && isCause && !logEntries[i - 1].causes.empty())
            return logEntries[i - 1].causes;
    }
    return std::vector<UModelIndex>(1, index);
}

// Gives a compressed BIOS binary or a FIT the empty bytes it needs. The padding behind it begins later then
bool FfsBuilder::takeBytesBehind(const std::vector<VolumePart> & parts, const size_t part)
{
    const UModelIndex & binary = parts[part].index;
    const UINT32 needed = (UINT32)parts[part].bytes.size() - model->fullSize(binary);
    UModelIndex padding;
    UModelIndex blockedBy;
    const UINT32 room = roomBehind(parts, part, padding, blockedBy);
    if (needed <= room) {
        addLogEntry(binary, BuildResults::Grown,
                    usprintf("Grown into the empty padding behind it, %Xh of its %Xh bytes", needed,
                             model->fullSize(padding)),
                    causesOfSize(binary));
        logEntries.back().written = placesOf(model, padding, 0, needed);
        return true;
    }
    const bool isPointedAt = room > 0 && room < model->fullSize(padding);
    if (isPointedAt)
        addLogEntry(blockedBy, BuildResults::Stays,
                    usprintf("Stays, and leads to the empty bytes at %Xh", model->base(padding) + room));
    const UINT32 missing = needed - room;
    setFailure(ReplaceErrors::NoRoom, binary, usprintf("Lacks %Xh bytes behind it", missing), missing, blockedBy);
    return false;
}

// Compressed BIOS binaries and FITs take bytes from the empty paddings behind them, or leave more there. All else
// stays
bool FfsBuilder::usePaddingBehind(const std::vector<VolumePart> & parts, BuiltBytes & data)
{
    data.bytes.clear();
    UINT32 taken = 0; // From the start of the next part
    for (size_t i = 0; i < parts.size(); i++) {
        const UModelIndex & item = parts[i].index;
        const UINT32 oldSize = model->fullSize(item);
        const UINT32 size = (UINT32)parts[i].bytes.size();
        distances.erase(item.internalPointer());
        data.bytes += parts[i].bytes.mid((int)taken);
        taken = 0;
        if (size > oldSize) {
            if (!takeBytesBehind(parts, i))
                return false;
            taken = size - oldSize;
            continue;
        }
        if (size < oldSize) {
            const bool isBeforeEmpty = i + 1 < parts.size() && emptyPaddingAt(model, parts[i + 1]).isValid();
            const char empty = isBeforeEmpty ? parts[i + 1].bytes.at(0) : (char)ERASED_BYTE;
            data.bytes += UByteArray((int)(oldSize - size), empty);
            addLogEntry(item, BuildResults::Shrunk,
                        usprintf("Leaves %Xh more empty bytes behind it", oldSize - size), causesOfSize(item));
            logEntries.back().written = placesOf(model, item, size, oldSize - size);
        }
        data.bytes += buildAlignmentBytes(item, (UINT32)data.bytes.size());
    }
    return true;
}

// Whether a file or section can get another size with one of its items. What follows a microcode update would move
// with it: the code around it in an executable, or other updates that no FIT leads to. So it has to be the last
// item of raw data. A variable can't take along the store around it, whose end firmware finds by the size
bool FfsBuilder::canJoin(const UModelIndex & index, const std::vector<VolumePart> & parts, const size_t part) const
{
    const UModelIndex & item = parts[part].index;
    const UINT8 type = model->type(itemOf(parts[part]));
    const bool isUpdate = type == Types::IntelMicrocode || type == Types::AmdMicrocode;
    const bool isVariable = type == Types::NvarEntry;
    if (!isUpdate && !isVariable)
        return true;
    if (item.isValid() && (UINT32)parts[part].bytes.size() == model->fullSize(item))
        return true;
    if (isVariable)
        return false;
    const UINT8 subtype = model->subtype(index);
    const bool isRaw =
        model->type(index) == Types::File ? subtype == EFI_FV_FILETYPE_RAW : subtype == EFI_SECTION_RAW;
    return isRaw && part + 1 == parts.size();
}

// Names the parts whose sizes can't be others. Compressed BIOS binaries come last, as they could have one without
// the changes of the others
void FfsBuilder::refuseSizes(const std::vector<VolumePart> & parts, const std::vector<size_t> & stuck)
{
    for (int isForBinaries = 0; isForBinaries < 2; isForBinaries++) {
        for (size_t i = 0; i < stuck.size(); i++) {
            const VolumePart & part = parts[stuck[i]];
            if (isCompressedBios(model, part.index) != (isForBinaries != 0))
                continue;
            setFailure(ReplaceErrors::OtherSize, itemOf(part),
                       usprintf("Has %Xh bytes now, but the item around it can't move what follows",
                                (UINT32)part.bytes.size()));
        }
    }
}

// Puts sections, or what else a file or section holds, one after the other, so that the item around them gets
// another size. Nothing else can
bool FfsBuilder::joinItems(const UModelIndex & index, const std::vector<VolumePart> & parts, BuiltBytes & data)
{
    const UINT8 type = model->type(index);
    SPLIT_ITEM_RECORD splitRecord = { };
    const bool isPart = type == Types::File || type == Types::Section;
    const bool canGrow = isPart && !model->record(index, splitRecord);
    bool isJoined = canGrow;
    std::vector<size_t> stuck;
    for (size_t i = 0; i < parts.size(); i++) {
        if (canGrow && canJoin(index, parts, i))
            continue;
        isJoined = false;
        if ((UINT32)parts[i].bytes.size() != model->fullSize(parts[i].index))
            stuck.push_back(i);
    }
    refuseSizes(parts, stuck);
    if (!isJoined)
        return false;
    data.bytes.clear();
    const bool isLastPadded = !model->records(index, RecordKinds::LastSectionPadding).empty();
    for (size_t i = 0; i < parts.size(); i++) {
        const UModelIndex & item = parts[i].index;
        const bool isNew = !item.isValid();
        const UByteArray bytes = partBeforeHeader(parts, i);
        UByteArray oldBytes;
        bool isAsItWas = false;
        if (!isNew) {
            const UINT32 position = model->offset(item) - model->headerSize(index); // As it was
            oldBytes = model->alignmentBytes(item);
            isAsItWas = (UINT32)data.bytes.size() == position && bytes == model->full(item);
            setDistance(item, position, (UINT32)data.bytes.size());
        }
        else {
            newPlaces[parts[i].newItem] = model->headerSize(index) + (UINT32)data.bytes.size();
        }
        data.bytes += bytes;
        const UINT32 end = (UINT32)data.bytes.size();
        // The last section is followed by such bytes only in some files, and firmware takes no section from a file
        // with others behind its last one. A section that wasn't the last can have some that go with the next one
        const bool wasLast = !isNew && item.row() + 1 == model->rowCount(index);
        bool isFollowed = i + 1 < parts.size() || isLastPadded;
        if (wasLast && !oldBytes.isEmpty())
            isFollowed = true;
        const UINT32 toBoundary = ALIGN4(end) - end;
        if (isAsItWas && isFollowed && (UINT32)oldBytes.size() == toBoundary)
            data.bytes += oldBytes;
        else if ((isNew || model->type(item) == Types::Section) && isFollowed)
            data.bytes += UByteArray((int)toBoundary, '\0');
    }
    return true;
}

// Puts the segments of a payload one after the other, with what lies between them. The list of them is in the
// header of the file
bool FfsBuilder::joinSegments(const UModelIndex & index, const std::vector<VolumePart> & parts, BuiltBytes & data)
{
    const UByteArray header = model->header(index);
    const UINT32 list = cbfsDataOffset(header);
    const UINT32 listSize = (UINT32)header.size() - list;
    std::vector<std::pair<UINT32, UINT32>> places;
    data.bytes.clear();
    for (size_t i = 0; i < parts.size(); i++) {
        const UModelIndex & item = parts[i].index;
        const UINT32 oldOffset = model->offset(item) - list;
        const UINT32 oldSize = model->fullSize(item);
        const UINT32 offset = listSize + (UINT32)data.bytes.size();
        const UINT32 size = (UINT32)parts[i].bytes.size();
        setDistance(item, oldOffset, offset);
        data.bytes += parts[i].bytes;
        if (model->type(item) != Types::CbfsPayloadSegment)
            continue;
        places.push_back(std::make_pair(offset, size));
        if (offset == oldOffset && size == oldSize)
            continue;
        buildCounts.changed += 1;
        addLogEntry(item, BuildResults::Changed,
                    usprintf("Segment: %Xh bytes at %Xh, was %Xh at %Xh", size, offset, oldSize, oldOffset),
                    std::vector<UModelIndex>(1, data.changed));
        logEntries.back().written = placesOf(model, index, list, listSize);
    }
    data.header = cbfsPayloadHeader(header, places);
    return true;
}

// Why a file has to keep its place in a CBFS, or nothing if it can move. Its new bytes tell it, as a whole new
// file can have another header
UString FfsBuilder::reasonToStayInCbfs(const VolumePart & part)
{
    const StayReason reason = places.stayReason(part.index);
    if (reason.reason != StayReasons::None)
        return places.stayReasonToUString(reason);
    if (hasCbfsPlace(part.bytes))
        return UString("its header gives it a place");
    if (!isPackedCbfsFile(part.bytes))
        return UString("its data isn't packed and can be used there");
    // Firmware takes the first one it finds
    if (hasCbfsNamesake(model, part.index, cbfsFileName(part.bytes)))
        return UString("another file has the same name");
    return UString();
}

FfsBuilder::MovedCbfsFile* FfsBuilder::movedCbfsFile(const UModelIndex & file)
{
    for (size_t i = 0; i < movedCbfsFiles.size(); i++) {
        if (movedCbfsFiles[i].index == file)
            return &movedCbfsFiles[i];
    }
    return NULL;
}

// What the layout has to know of a file. One that goes into another part leaves its place empty
CbfsPart FfsBuilder::cbfsPartOf(const VolumePart & part)
{
    const UINT32 oldSize = model->fullSize(part.index);
    const UINT32 size = (UINT32)part.bytes.size();
    const MovedCbfsFile* const moved = movedCbfsFile(part.index);
    const bool isAway = moved && moved->part.isValid();
    const bool isEmpty =
        isAway || (isEmptyCbfsFile(part.bytes) && places.stayReason(part.index).reason == StayReasons::None);
    const bool canMove = !isEmpty && size != oldSize && reasonToStayInCbfs(part).isEmpty();
    const CbfsPart file = { model->offset(part.index), oldSize, size, isEmpty, canMove, false };
    return file;
}

void FfsBuilder::addCbfsFilesFromElsewhere(const UModelIndex & system, std::vector<VolumePart> & parts,
                                           std::vector<CbfsPart> & files)
{
    for (size_t i = 0; i < movedCbfsFiles.size(); i++) {
        const MovedCbfsFile & moved = movedCbfsFiles[i];
        if (moved.part != system)
            continue;
        const VolumePart part = { moved.index, moved.bytes, 0, UModelIndex() };
        const CbfsPart file = { 0, 0, (UINT32)moved.bytes.size(), false, true, true };
        parts.push_back(part);
        files.push_back(file);
    }
}

// Finds another part of a CBFS with room for a file, and sends it there in the next round. A part that has a
// change of its own can lack room for it then, and the file goes on to one that it wasn't in. Returns false if
// there is none, with the fewest bytes that are missing
bool FfsBuilder::findCbfsPart(const UModelIndex & system, const VolumePart & file, const UModelIndex & changed,
                              UINT32 & missing)
{
    MovedCbfsFile* moved = movedCbfsFile(file.index);
    if (!moved) {
        const MovedCbfsFile first = { file.index, UModelIndex(), std::vector<UModelIndex>(), file.bytes, changed };
        movedCbfsFiles.push_back(first);
        moved = &movedCbfsFiles.back();
    }
    moved->fullParts.push_back(system);
    moved->part = UModelIndex();
    const std::vector<UModelIndex> others = cbfsPartsOf(model, system);
    for (size_t i = 0; i < others.size(); i++) {
        const UModelIndex & other = others[i];
        const std::vector<UModelIndex> & full = moved->fullParts;
        if (std::find(full.begin(), full.end(), other) != full.end() || isInOtherChange(other))
            continue;
        std::vector<VolumePart> parts;
        std::vector<CbfsPart> files;
        for (int k = 0; k < model->rowCount(other); k++) {
            const UModelIndex item = model->index(k, 0, other);
            VolumePart part = { item, model->full(item), 0, UModelIndex() };
            const ItemReplacement* const replacement = replacementOf(item);
            if (replacement && !replacement->isBody && isEmptyCbfsFile(replacement->bytes))
                part.bytes = replacement->bytes;
            files.push_back(cbfsPartOf(part));
        }
        addCbfsFilesFromElsewhere(other, parts, files);
        const CbfsPart added = { 0, 0, (UINT32)file.bytes.size(), false, true, true };
        files.push_back(added);
        const CbfsLayout layout = layOutCbfs(files, model->bodySize(other));
        if (layout.lacking != NO_CBFS_PART) {
            missing = std::min(missing, layout.missing);
            continue;
        }
        if (!markHolders(other))
            continue;
        changedItems.insert(other.internalPointer());
        moved->part = other;
        hasNewCbfsParts = true;
        return true;
    }
    return false;
}

bool FfsBuilder::refuseCbfsFile(const VolumePart & file, const UINT32 missing)
{
    const UModelIndex system = model->parent(file.index);
    UModelIndex behind;
    for (int i = file.index.row() + 1; i < model->rowCount(system) && !behind.isValid(); i++) {
        const UModelIndex other = model->index(i, 0, system);
        if (!isEmptyCbfsFile(model->full(other)) || places.stayReason(other).reason != StayReasons::None)
            behind = other;
    }
    const UString reason = reasonToStayInCbfs(file);
    if (!reason.isEmpty())
        addLogEntry(file.index, BuildResults::Stays, UString("Stays, as ") + reason);
    setFailure(ReplaceErrors::NoRoom, file.index, usprintf("Lacks %Xh bytes", missing), missing, behind);
    return false;
}

// Gives the files of a CBFS, or of a part of one, their places after some of them got another size
bool FfsBuilder::placeCbfsFiles(const UModelIndex & index, const std::vector<VolumePart> & ownParts,
                                BuiltBytes & data)
{
    std::vector<VolumePart> parts = ownParts;
    std::vector<CbfsPart> files;
    for (size_t i = 0; i < ownParts.size(); i++) {
        MovedCbfsFile* const moved = movedCbfsFile(ownParts[i].index);
        if (moved && moved->bytes != ownParts[i].bytes) {
            moved->bytes = ownParts[i].bytes;
            hasNewCbfsParts = true;
        }
        files.push_back(cbfsPartOf(ownParts[i]));
    }
    addCbfsFilesFromElsewhere(index, parts, files);
    CbfsLayout layout = layOutCbfs(files, model->bodySize(index));
    while (layout.lacking != NO_CBFS_PART) {
        const size_t lacking = layout.lacking;
        const VolumePart file = parts[lacking];
        UINT32 missing = layout.missing;
        UModelIndex changed = data.changed;
        if (const MovedCbfsFile* const moved = movedCbfsFile(file.index))
            changed = moved->changed;
        if (!files[lacking].canMove || !findCbfsPart(index, file, changed, missing))
            return refuseCbfsFile(file, missing);
        if (files[lacking].isNew) {
            parts.erase(parts.begin() + (std::ptrdiff_t)lacking);
            files.erase(files.begin() + (std::ptrdiff_t)lacking);
        }
        else {
            files[lacking] = cbfsPartOf(file);
        }
        layout = layOutCbfs(files, model->bodySize(index));
    }

    data.bytes.clear();
    for (size_t i = 0; i < layout.places.size(); i++) {
        const CbfsPlace & place = layout.places[i];
        // A file that a change made an empty one can have any size, and one that went away has no bytes here
        const bool isOld = place.part != NO_CBFS_PART && !movedAway(parts[place.part].index, index);
        if (!isOld || (UINT32)parts[place.part].bytes.size() != place.size) {
            data.bytes += emptyCbfsFile(place.size);
            addLogEntry(index, BuildResults::Shrunk,
                        usprintf("Has an empty file of %Xh bytes at %Xh now", place.size, place.offset),
                        std::vector<UModelIndex>(1, data.changed));
            logEntries.back().written = placesOf(model, index, place.offset, place.size);
            continue;
        }
        const UModelIndex & item = parts[place.part].index;
        data.bytes += parts[place.part].bytes;
        logCbfsPlace(item, index, place, data.changed);
    }
    return true;
}

// Whether a file goes into another part than this one
bool FfsBuilder::movedAway(const UModelIndex & file, const UModelIndex & system)
{
    const MovedCbfsFile* const moved = movedCbfsFile(file);
    return moved && moved->part.isValid() && moved->part != system;
}

void FfsBuilder::logCbfsPlace(const UModelIndex & file, const UModelIndex & system, const CbfsPlace & place,
                              const UModelIndex & changed)
{
    const UModelIndex oldSystem = model->parent(file);
    const UINT32 oldOffset = model->offset(file);
    UString text = usprintf("Moved from %Xh to %Xh", oldOffset, place.offset);
    UINT32 further = 0; // That the part lies behind the one it was in
    if (oldSystem != system) {
        further = model->base(system) - model->base(oldSystem);
        text += usprintf(" of the part at %Xh", model->base(system));
    }
    setDistance(file, oldOffset, place.offset + further);
    if (oldSystem == system && place.offset == oldOffset)
        return;
    UModelIndex cause = changed;
    if (const MovedCbfsFile* const moved = movedCbfsFile(file))
        cause = moved->changed;
    addLogEntry(file, BuildResults::Moved, text, std::vector<UModelIndex>(1, cause));
    logEntries.back().written = placesOf(model, system, place.offset, place.size);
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

UINT32 FfsBuilder::headerGrowthOf(const UModelIndex & index) const
{
    const std::map<const void*, UINT32>::const_iterator growth = headerGrowths.find(index.internalPointer());
    return growth == headerGrowths.end() ? 0 : growth->second;
}

// The version of the file system that a volume has now, 0 for one of another format
UINT8 FfsBuilder::versionOf(const UModelIndex & volume) const
{
    VOLUME_RECORD volumeRecord = { };
    if (newVersions.count(volume.internalPointer()) > 0)
        return FFS_VERSION_3;
    return model->record(volume, volumeRecord) ? volumeRecord.ffsVersion : 0;
}

// Whether a section or file has the longer header of version 3. In a volume of version 2, the same bytes can have
// another meaning, so they have to state the right size there
static bool hasLongHeader(const UByteArray & header, const UINT64 size, const bool isFile, const UINT8 ffsVersion)
{
    const ByteReader reader(header);
    EFI_FFS_FILE_HEADER2 fileHeader = { };
    EFI_COMMON_SECTION_HEADER2 sectionHeader = { };
    bool isMarked = false;
    UINT64 statedSize = 0;
    if (isFile) {
        isMarked = reader.read(0, fileHeader) && (fileHeader.Attributes & FFS_ATTRIB_LARGE_FILE) != 0;
        statedSize = fileHeader.ExtendedSize;
    }
    else {
        isMarked = reader.read(0, sectionHeader) && uint24ToUint32(sectionHeader.Size) == EFI_SECTION2_IS_USED;
        statedSize = sectionHeader.ExtendedSize;
    }
    return isMarked && (ffsVersion == FFS_VERSION_3 || statedSize == size);
}

// Whether a file has the large header that only version 2 has, or a tail, which revision 1 marks the same way
static bool isInOldForm(const UByteArray & item, const bool isLong, const bool isFile)
{
    EFI_FFS_FILE_HEADER header = { };
    return isFile
        && !isLong
        && ByteReader(item).read(0, header)
        && (header.Attributes & FFS_ATTRIB_LARGE_FILE) != 0;
}

// Whether the changes bring a file into a volume with the large header that only version 2 has
bool FfsBuilder::getsOldLargeFile(const UModelIndex & volume) const
{
    std::vector<const UByteArray*> files;
    std::map<const void*, const ItemReplacement*>::const_iterator replacement = replacements.begin();
    for (; replacement != replacements.end(); ++replacement) {
        const ItemReplacement & change = *replacement->second;
        if (!change.isBody && model->parent(change.index) == volume)
            files.push_back(&change.bytes);
    }
    for (size_t i = 0; i < newItems.size(); i++) {
        const UModelIndex & index = newItems[i]->index;
        const bool isInto = newItems[i]->place == InsertPlaces::Into;
        if ((isInto && index == volume) || (!isInto && model->parent(index) == volume))
            files.push_back(&newItems[i]->bytes);
    }
    for (size_t i = 0; i < files.size(); i++) {
        const UByteArray & file = *files[i];
        const bool isLong = hasLongHeader(file, (UINT64)file.size(), true, FFS_VERSION_2);
        if (isInOldForm(file, isLong, true))
            return true;
    }
    return false;
}

// Collects the cores that something changes in, wherever they are in an item
void FfsBuilder::collectChangingCores(const UModelIndex & index, std::set<const void*> & cores) const
{
    const UINT8 type = model->subtype(index);
    const bool isCore = model->type(index) == Types::File
        && (type == EFI_FV_FILETYPE_PEI_CORE || type == EFI_FV_FILETYPE_DXE_CORE);
    if (isCore && (changedItems.count(index.internalPointer()) > 0 || isInOtherChange(index)))
        cores.insert(index.internalPointer());
    for (int i = 0; i < model->rowCount(index); i++)
        collectChangingCores(model->index(i, 0, index), cores);
}

// Lets a volume be one of version 3 for an item that needs a longer header. Returns false when it can't become one
bool FfsBuilder::getVersion3(const UModelIndex & index, const UModelIndex & volume, const bool isNew)
{
    if (versionOf(volume) == FFS_VERSION_3)
        return true;
    const void* const key = volume.internalPointer();
    if (versionProblems.count(key) == 0) {
        std::set<const void*> changingCores;
        collectChangingCores(model->index(0, 0), changingCores);
        VersionProblem found = problemOfVersion3(*model, volume, changingCores);
        if (found.text.isEmpty() && getsOldLargeFile(volume)) {
            found.item = volume;
            found.text = UString("A new file has the large header that only FFSv2 has");
        }
        versionProblems[key] = found;
    }
    const VersionProblem & problem = versionProblems[key];
    if (!problem.text.isEmpty()) {
        UString text("Needs a longer header, which only FFSv3 has");
        if (index == volume)
            text = UString("Gets data with a longer header, which only FFSv3 has");
        addLogEntry(index, BuildResults::Tried, text);
        setFailure(ReplaceErrors::NeedsVersion3, index, problem.text, 0, problem.item);
        return false;
    }
    newVersions[key] = isNew ? UModelIndex() : index;
    return true;
}

// The section right in front of one with a volume, if it only aligns that and the changes leave both next to each
// other. It has to have so many bytes to give. Invalid if there is none
UModelIndex FfsBuilder::fillerInFrontOf(const UModelIndex & section, const UINT32 room) const
{
    if (section.row() == 0)
        return UModelIndex();
    const UModelIndex filler = model->index(section.row() - 1, 0, model->parent(section));
    const bool isRaw = model->type(filler) == Types::Section && model->subtype(filler) == EFI_SECTION_RAW;
    if (!isRaw || changedItems.count(filler.internalPointer()) > 0)
        return UModelIndex();
    const UByteArray body = model->body(filler);
    if ((UINT32)body.size() < room || (!body.isEmpty() && !isUniformByte(body, (UINT8)body.at(0))))
        return UModelIndex();
    if (removedItems.count(filler.internalPointer()) > 0 || insertsBetween(filler, section))
        return UModelIndex();
    return filler;
}

// How much longer the longer header is
static UINT32 longHeaderGrowth(const bool isFile)
{
    if (isFile)
        return sizeof(EFI_FFS_FILE_HEADER2) - sizeof(EFI_FFS_FILE_HEADER);
    return sizeof(EFI_COMMON_SECTION_HEADER2) - sizeof(EFI_COMMON_SECTION_HEADER);
}

// Whether the size of an item only fits into the longer header
static bool needsLongHeader(const UByteArray & item, const bool isLong, const bool isFile)
{
    UINT64 shortSize = (UINT64)item.size();
    if (isLong)
        shortSize -= longHeaderGrowth(isFile);
    return isFile ? needsLongFileHeader(shortSize) : needsLongSectionHeader(shortSize);
}

static UByteArray withHeader(UByteArray item, const bool isLong, const bool wasLong, const bool isFile)
{
    if (isFile)
        return withFileHeader(item, isLong);
    // A size cut off to 24 bits can look like the mark of the longer header
    if (!wasLong && item.size() > 0)
        item[0] = 0;
    return withSectionHeader(item, isLong);
}

// Gives a section or file of another size the header it needs, and takes the longer one back where that isn't
// needed any more. The volume in a section keeps its place by the filler in front of it, so there has to be one.
// What the user brings as a whole only gets a longer header. Returns false when an item can't have the one it
// needs
bool FfsBuilder::fitHeader(const UModelIndex & index, const bool isWhole, BuiltBytes & item)
{
    const UINT8 type = model->type(index);
    const UModelIndex volume = model->findParentOfType(index, Types::Volume);
    VOLUME_RECORD volumeRecord = { };
    headerGrowths.erase(index.internalPointer());
    const bool isFile = type == Types::File;
    if ((!isFile && type != Types::Section) || !model->record(volume, volumeRecord))
        return true;
    const UINT8 ffsVersion = volumeRecord.ffsVersion;
    const bool isLong = hasLongHeader(item.bytes, (UINT64)item.bytes.size(), isFile, ffsVersion);
    const bool wasLong = hasLongHeader(model->header(index), model->fullSize(index), isFile, ffsVersion);
    const bool isAsLarge = !isWhole && (UINT32)item.bytes.size() == model->fullSize(index);
    if (ffsVersion == 0 || isAsLarge || isInOldForm(item.bytes, isLong, isFile))
        return true;

    const bool isLongNeeded = needsLongHeader(item.bytes, isLong, isFile);
    // Nothing makes version 2 read such a header, and nothing small is worth another version
    if (isLong && !isLongNeeded && ffsVersion == FFS_VERSION_2)
        return true;
    const UINT32 difference = longHeaderGrowth(isFile);
    const bool holdsVolume = !isFile && model->subtype(index) == EFI_SECTION_FIRMWARE_VOLUME_IMAGE;
    bool getsLong = isLongNeeded || (isLong && isWhole);
    if (isLong && !getsLong && holdsVolume)
        getsLong = !fillerInFrontOf(index, 0).isValid();
    if (getsLong && !getVersion3(index, volume, false))
        return false;
    if (getsLong && !wasLong && holdsVolume && !fillerInFrontOf(index, difference).isValid()) {
        setFailure(ReplaceErrors::SizeTooLarge, index,
                   usprintf("Needs a header of %u bytes, and no filler in front of it can give up %u",
                            (UINT32)sizeof(EFI_COMMON_SECTION_HEADER2), difference));
        return false;
    }
    if (getsLong != isLong)
        item.bytes = withHeader(item.bytes, getsLong, isLong, isFile);
    if (getsLong == wasLong)
        return true;
    const UINT32 growth = getsLong ? difference : 0U - difference;
    const UINT32 oldSize = model->headerSize(index);
    headerGrowths[index.internalPointer()] = growth;
    addLogEntry(index, BuildResults::OtherHeader,
                usprintf("Header of %Xh bytes for its size of %Xh, was %Xh", oldSize + growth,
                         (UINT32)item.bytes.size(), oldSize),
                std::vector<UModelIndex>(1, item.changed));
    logEntries.back().written = placesOf(model, index, 0, oldSize);
    return true;
}

// The same for a new section or file. The user sees to what is around it
bool FfsBuilder::fitNewHeader(const UModelIndex & index, const UModelIndex & volume, const bool isFile,
                              UByteArray & item)
{
    VOLUME_RECORD volumeRecord = { };
    if (!model->record(volume, volumeRecord) || volumeRecord.ffsVersion == 0)
        return true;
    const bool isLong = hasLongHeader(item, (UINT64)item.size(), isFile, volumeRecord.ffsVersion);
    if (!needsLongHeader(item, isLong, isFile) || isInOldForm(item, isLong, isFile))
        return true;
    if (!getVersion3(index, volume, true))
        return false;
    if (!isLong)
        item = withHeader(item, true, false, isFile);
    return true;
}

// The bytes of a part of a file or section. The filler in front of a volume whose section has another header now
// is as much shorter as that is longer
UByteArray FfsBuilder::partBeforeHeader(const std::vector<VolumePart> & parts, const size_t part)
{
    const UByteArray & bytes = parts[part].bytes;
    if (part + 1 == parts.size() || !parts[part + 1].index.isValid())
        return bytes;
    const UModelIndex & next = parts[part + 1].index;
    const UINT32 growth = headerGrowthOf(next);
    if (growth == 0 || model->subtype(next) != EFI_SECTION_FIRMWARE_VOLUME_IMAGE)
        return bytes;
    const UModelIndex filler = fillerInFrontOf(next, 0);
    if (!filler.isValid())
        return bytes;
    const UINT32 headerSize = model->headerSize(filler);
    const UByteArray body = model->body(filler);
    const char filling = body.isEmpty() ? '\0' : body.at(0);
    const UINT32 size = (UINT32)body.size() - growth;
    UByteArray changed = bytes.left((int)headerSize) + UByteArray((int)size, filling);
    FieldFacts facts = { };
    facts.headerSize = headerSize;
    facts.ffsVersion = volumeAround(filler).ffsVersion;
    const std::vector<FieldCalculator> fields = sectionFields();
    for (size_t i = 0; i < fields.size(); i++) {
        DerivedField field = { };
        if (fields[i](changed, facts, field))
            writeField(changed, field);
    }
    addLogEntry(filler, BuildResults::OtherHeader,
                usprintf("Has %Xh bytes in front of the header behind it, was %Xh", size, (UINT32)body.size()),
                std::vector<UModelIndex>(1, next));
    logEntries.back().written = placesOf(model, filler, 0, model->fullSize(filler));
    return changed;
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
    const ItemReplacement* const replacement = replacementOf(index);
    const bool hasOtherHeader = replacement && !replacement->isBody;
    if (isUefiVolume) {
        // The tree doesn't show where the free space of a new volume begins
        VOLUME_USED_SPACE_RECORD usedSpaceRecord = { };
        facts.hasAppleCrc32 = volumeRecord.hasAppleCrc32 != FALSE;
        if (hasOtherHeader)
            facts.hasAppleCrc32 = facts.hasAppleCrc32 && statesAppleCrc32(replacement->bytes);
        facts.hasUsedSpace = !replacement && model->record(index, usedSpaceRecord);
        facts.usedSpace = startOfFreeSpace(index);
        return volumeFields();
    }
    if (isPhoenixFile(model, index))
        return phoenixFileFields();
    if (type == Types::File && volumeRecord.ffsVersion != 0) {
        if (hasOtherHeader)
            readFileSizes(replacement->bytes, facts);
        return fileFields();
    }
    if (type == Types::Section) {
        if (hasOtherHeader)
            readSectionSizes(replacement->bytes, facts);
        return sectionFields();
    }
    if (type == Types::IntelFit)
        return fitFields();
    if (isCompressedBios(model, index))
        return compressedBiosFields();
    if (type == Types::CbfsFile) {
        if (hasOtherHeader)
            readCbfsFileSizes(replacement->bytes, facts);
        return cbfsFileFields();
    }
    return std::vector<FieldCalculator>();
}

// What the build found out about an item and the tree doesn't know
void FfsBuilder::addBuiltFacts(const UModelIndex & index, const BuiltBytes & item, FieldFacts & facts) const
{
    if (item.usedSpace != 0)
        facts.usedSpace = item.usedSpace;
    facts.hasOtherSize = (UINT32)item.bytes.size() != model->fullSize(index);
    const UINT8 type = model->type(index);
    const ItemReplacement* const replacement = replacementOf(index);
    const bool isWhole = replacement && !replacement->isBody;
    const bool hasNewHeader = headerGrowthOf(index) != 0 || isWhole;
    const UModelIndex volume = model->findParentOfType(index, Types::Volume);
    if (hasNewHeader && versionOf(volume) != 0) {
        facts.ffsVersion = versionOf(volume);
        if (type == Types::File)
            readFileSizes(item.bytes, facts);
        else if (type == Types::Section && isWhole)
            readSectionSizes(item.bytes, facts);
        else if (type == Types::Section)
            facts.headerSize += headerGrowthOf(index);
    }
    if (type == Types::CbfsFile)
        facts.tailSize = item.tailSize;
    if (type == Types::Section || type == Types::CbfsFile) {
        facts.hasOtherSize = item.unpackedSize != 0;
        facts.unpackedSize = item.unpackedSize;
        facts.unpackerMemory = item.unpackerMemory;
    }
}

// Whether the item had the field before the change. Some only begin to exist with one, such as a checksum that
// says it isn't set until it is
bool FfsBuilder::hadField(const UModelIndex & index, const FieldCalculator calculate,
                          const FieldFacts & facts) const
{
    DerivedField original = { };
    return calculate(model->full(index), facts, original);
}

// Whether a value of a field was the right one for the bytes of an item as the parser found them
bool FfsBuilder::wasRight(const UModelIndex & index, const FieldCalculator calculate, const FieldFacts & facts,
                          const UINT64 value) const
{
    DerivedField original = { };
    return calculate(model->full(index), facts, original) && original.value == value;
}

// Calculates the fields of an item in their order, each over the ones in front of it, and writes those that
// differ. A field that was right for the bytes as they were names the item that changed them, and so does one
// that is right only now. Returns false when a field has to follow a change and can't, as a hash covers it. The
// entry says which one then
bool FfsBuilder::buildFields(const UModelIndex & index, BuiltBytes & item, BuildLogEntry & blocked)
{
    const ItemReplacement* const replacement = replacementOf(index);
    const bool isOtherItem = replacement && !replacement->isBody;
    // A volume has less than its header states where the data ends early, or where the next volume begins. The
    // parser sees the second case by what else is wrong in the header, so a right checksum would hide the wrong
    // length. A new volume gets a right length as well
    const UINT64 statedLength = statedVolumeLength(index);
    if (!isOtherItem && statedLength > model->fullSize(index)) {
        if (buildsAll)
            addLogEntry(index, BuildResults::Copied,
                        usprintf("Header copied, it states %llXh bytes of a volume of %Xh",
                                 (unsigned long long)statedLength, model->fullSize(index)));
        return true;
    }
    // Its vendor's way of stating its size tells nothing about how it states another one
    const bool hasOtherSize = (UINT32)item.bytes.size() != model->fullSize(index);
    const bool isFfsFile = model->type(index) == Types::File && !isPhoenixFile(model, index);
    if (hasOtherSize && isFfsFile && statesTooLittle(model->full(index))) {
        setFailure(ReplaceErrors::OtherSize, index,
                   usprintf("Has %Xh bytes now, but states less than its size, in a way that can't follow it",
                            (UINT32)item.bytes.size()));
        return true;
    }
    FieldFacts facts = { };
    const std::vector<FieldCalculator> fields = fieldsOf(index, facts);
    const FieldFacts oldFacts = facts;
    addBuiltFacts(index, item, facts);
    UModelIndex cause = item.changed;
    for (size_t i = 0; i < fields.size(); i++) {
        DerivedField field = { };
        if (!fields[i](item.bytes, facts, field))
            continue;
        if (field.width < sizeof(UINT64) && field.value >> (8 * field.width) != 0) {
            setFailure(ReplaceErrors::SizeTooLarge, index,
                       usprintf("%s: %llXh is too large for it", field.name, (unsigned long long)field.value));
            continue;
        }
        const UINT64 stored = storedValue(item.bytes, field);
        const std::vector<UModelIndex> firstChange(1, cause);
        if (stored == field.value) {
            buildCounts.same += 1;
            // The size is the first field, and a new header came with it
            if (i == 0 && headerGrowthOf(index) != 0)
                continue;
            if (cause.isValid() && !isOtherItem && !wasRight(index, fields[i], oldFacts, stored))
                addLogEntry(
                    index, BuildResults::RightNow,
                    usprintf("%s: %0*llXh is right now", field.name, field.digits, (unsigned long long)stored),
                    firstChange);
            else if (cause.isValid() && !buildsAll)
                addLogEntry(
                    index, BuildResults::Unchanged,
                    usprintf("%s: %0*llXh is still right", field.name, field.digits, (unsigned long long)stored));
            continue;
        }
        // A change that doesn't give the field another value lies outside of what it covers
        if (!buildsAll && !isOtherItem && wasRight(index, fields[i], oldFacts, field.value)) {
            if (cause.isValid())
                addLogEntry(index, BuildResults::Unchanged,
                            usprintf("%s: left at %0*llXh, as wrong as it was, %0*llXh would be right", field.name,
                                     field.digits, (unsigned long long)stored, field.digits,
                                     (unsigned long long)field.value));
            continue;
        }
        const ByteRanges places = placesOf(model, index, field.offset, field.width);
        const std::vector<UModelIndex> protectors = protectorsOf(places);
        if (!protectors.empty()) {
            // Wrong for the bytes as they were, so it has another value only because of a change
            if (!wasRight(index, fields[i], oldFacts, field.value)) {
                blocked.text = usprintf("Copied, its %s can't follow a change", field.name);
                blocked.causes = protectors;
                return false;
            }
            buildCounts.kept += 1;
            addLogEntry(index, BuildResults::Kept,
                        usprintf("%s: kept %0*llXh, calculated %0*llXh", field.name, field.digits,
                                 (unsigned long long)stored, field.digits, (unsigned long long)field.value),
                        protectors);
            continue;
        }
        writeField(item.bytes, field);
        buildCounts.changed += 1;
        std::vector<UModelIndex> causes;
        const bool isNew = !hadField(index, fields[i], oldFacts);
        if (!isOtherItem && (isNew || wasRight(index, fields[i], oldFacts, stored)))
            causes = firstChange;
        addLogEntry(index, BuildResults::Changed,
                    usprintf("%s: %0*llXh, was %0*llXh", field.name, field.digits, (unsigned long long)field.value,
                             field.digits, (unsigned long long)stored),
                    causes);
        logEntries.back().written = places;
        if (!cause.isValid())
            cause = index;
    }
    item.changed = cause;
    return true;
}

// The first bytes of a hash as text, which are enough to tell it from others in a line of the log
static UByteArray startOfHash(const UByteArray & hash)
{
    const int shownBytes = 4;
    return hash.left(shownBytes).toHex();
}

// An entry of a FIT whose update moved
FfsBuilder::BuiltBytes FfsBuilder::buildFitEntry(const UModelIndex & index, const NewReference & change)
{
    BuiltBytes item = asIs(index);
    const UINT8 width = change.reference.width;
    const DerivedField field = {
        "Address", change.reference.field, width, (UINT8)(2 * width), false, change.value
    };
    const UINT64 stored = storedValue(item.bytes, field);
    if (stored == field.value)
        return item;
    writeField(item.bytes, field);
    item.changed = index;
    buildCounts.changed += 1;
    addLogEntry(index, BuildResults::Changed,
                usprintf("%s: %0*llXh, was %0*llXh", field.name, field.digits, (unsigned long long)field.value,
                         field.digits, (unsigned long long)stored),
                std::vector<UModelIndex>(1, change.cause));
    logEntries.back().written = placesOf(model, index, field.offset, field.width);
    return item;
}

// Writes the hash at an offset in its holder to a place in the bytes of an item
void FfsBuilder::writeNewHash(const NewHash & hash, const UINT32 offset, const UINT32 place, BuiltBytes & item)
{
    const int start = (int)place;
    const int size = (int)hash.bytes.size();
    const UByteArray stored = item.bytes.mid(start, size);
    if (stored.size() != size || stored == hash.bytes)
        return;
    item.bytes = item.bytes.left(start) + hash.bytes + item.bytes.mid(start + size);
    if (!item.changed.isValid())
        item.changed = hash.holder;
    buildCounts.changed += 1;
    const UString text = integrityMechanismToUString(hash.mechanism)
        + usprintf(": calculated anew, %s..., was %s...", startOfHash(hash.bytes).constData(),
                   startOfHash(stored).constData())
        + hash.growth;
    addLogEntry(hash.holder, BuildResults::Renewed, text, std::vector<UModelIndex>(1, hash.cause));
    logEntries.back().written = placesOf(model, hash.holder, offset, (UINT32)size);
}

// The hashes in new data for a flash descriptor, or for the region around it
void FfsBuilder::writeDescriptorHashes(const UModelIndex & index, BuiltBytes & item)
{
    std::map<const void*, std::map<UINT32, NewHash>>::const_iterator holder = newHashes.begin();
    for (; holder != newHashes.end(); ++holder) {
        std::map<UINT32, NewHash>::const_iterator hash = holder->second.begin();
        for (; hash != holder->second.end(); ++hash) {
            if (isInBuild(index, hash->second.holder))
                writeNewHash(hash->second, hash->first,
                             model->base(hash->second.holder) - model->base(index) + hash->first, item);
        }
    }
}

void FfsBuilder::writeNewHashes(const UModelIndex & index, BuiltBytes & item)
{
    const std::map<const void*, std::map<UINT32, NewHash>>::const_iterator found =
        newHashes.find(index.internalPointer());
    if (found == newHashes.end())
        return;
    std::map<UINT32, NewHash>::const_iterator hash = found->second.begin();
    for (; hash != found->second.end(); ++hash)
        writeNewHash(hash->second, hash->first, hash->first, item);
}

static std::vector<FieldCalculator> fieldsOfTable(const UINT8 type)
{
    if (type == Types::AcpiTable)
        return acpiTableFields();
    if (type == Types::VideoBiosTable)
        return videoBiosTableFields();
    return std::vector<FieldCalculator>();
}

// Corrects the checksums of the tables in an item with a new body, or of the table that got one. Many tables are
// wrong as they come from their vendor, so only one that was right before is, as long as there is one of its kind
// in its place still
void FfsBuilder::correctTables(const UModelIndex & index, UByteArray & bytes)
{
    std::vector<std::pair<UModelIndex, UINT32>> tables(1, std::make_pair(index, 0));
    for (int i = 0; model->hasEmptyUncompressedData(index) && i < model->rowCount(index); i++) {
        const UModelIndex child = model->index(i, 0, index);
        tables.push_back(std::make_pair(child, model->offset(child) + headerGrowthOf(index)));
    }
    const UINT32 end = (UINT32)bytes.size() - model->tailSize(index);
    for (size_t i = 0; i < tables.size(); i++) {
        const UModelIndex & table = tables[i].first;
        const std::vector<FieldCalculator> fields = fieldsOfTable(model->type(table));
        const UINT32 start = tables[i].second;
        if (fields.empty() || start >= end)
            continue;
        const UByteArray original = model->full(table);
        UByteArray changed = bytes.mid((int)start, (int)(end - start));
        DerivedField before = { };
        DerivedField field = { };
        if (!fields[0](original, FieldFacts(), before) || !fields[0](changed, FieldFacts(), field))
            continue;
        const UINT64 oldValue = storedValue(original, before);
        const UINT64 stored = storedValue(changed, field);
        // Firmware fills in the checksum of an ACPI table that comes with none
        const bool isLeftOut = model->type(table) == Types::AcpiTable && stored == 0 && oldValue != 0;
        if (oldValue != before.value || stored == field.value || isLeftOut)
            continue;
        writeField(changed, field);
        bytes = bytes.left((int)start) + changed + bytes.mid((int)end);
        buildCounts.changed += 1;
        addLogEntry(table, BuildResults::Changed,
                    usprintf("%s: %0*llXh, was %0*llXh", field.name, field.digits, (unsigned long long)field.value,
                             field.digits, (unsigned long long)stored),
                    std::vector<UModelIndex>(1, index));
        logEntries.back().written = placesOf(model, table, field.offset, field.width);
    }
}

// The entry of a compressed BIOS binary in its directory states how much it unpacks to, and the processor starts
// at the end of that data. So a new one with more or less in it can't be used. One that doesn't unpack is no such
// binary for the parser, which the comparison of the trees finds
void FfsBuilder::checkUnpackedSize(const UModelIndex & index, const UByteArray & bytes)
{
    UByteArray data;
    if (!isCompressedBios(model, index) || decompressBios(bytes, data) != U_SUCCESS)
        return;
    const UINT32 oldSize = (UINT32)model->uncompressedData(index).size();
    if ((UINT32)data.size() != oldSize)
        setFailure(ReplaceErrors::OtherUnpackedSize, index,
                   usprintf("Unpacks to %Xh bytes instead of %Xh", (UINT32)data.size(), oldSize));
}

// A new body of a packed section unpacks to another size than the old one, and some kinds of sections state that
// size in the header, which the user doesn't bring. Data that can't be unpacked is left to the parser's messages
void FfsBuilder::readUnpackedSize(const UModelIndex & index, const UByteArray & data, BuiltBytes & item) const
{
    const UByteArray header = model->header(index);
    UINT32 oldSize = (UINT32)model->uncompressedData(index).size();
    UByteArray unpacked;
    EFI_COMPRESSION_SECTION compression;
    if (compressionOfSection(model, index) == COMPRESSION_ALGORITHM_BROTLI) {
        UINT64 needed = 0;
        UINT64 limit = 0;
        if (brotliDecompress(data, unpacked, &needed) != U_SUCCESS)
            return;
        (void)brotliMemoryLimit(model->body(index), statedUnpackerMemory(model, index), limit);
        item.unpackerMemory = brotliMemoryToState(needed, limit);
    }
    else if (model->subtype(index) == EFI_SECTION_COMPRESSION
             && (size_t)header.size() >= sizeof(EFI_COMMON_SECTION_HEADER) + sizeof(compression)
             && ByteReader(header).read((size_t)header.size() - sizeof(compression), compression)) {
        UINT8 algorithm = compressionOfSection(model, index);
        UINT32 dictionarySize = 0;
        if (compression.CompressionType == EFI_NOT_COMPRESSED) {
            unpacked = data;
            oldSize = model->bodySize(index);
        }
        else if (decompress(data, compression.CompressionType, algorithm, dictionarySize, unpacked) != U_SUCCESS) {
            return;
        }
    }
    else {
        return; // Only the stream states it, if anything does
    }
    if ((UINT32)unpacked.size() != oldSize)
        item.unpackedSize = (UINT32)unpacked.size();
}

// Whether coreboot never unpacks one of the streams. Then the firmware of the image has another unpacker
static bool hasFaultyStream(const std::vector<CbfsStream> & streams)
{
    for (size_t i = 0; i < streams.size(); i++) {
        if (!cbfsStreamFault(streams[i]).isEmpty())
            return true;
    }
    return false;
}

// Data that the user brings for a CBFS, which coreboot has to be able to unpack into the memory for them. The
// parser has a message for those that nothing unpacks here
void FfsBuilder::checkCbfsStreams(const UModelIndex & index, const std::vector<CbfsStream> & streams,
                                  const std::vector<CbfsStream> & before)
{
    for (size_t i = 0; i < streams.size(); i++) {
        const CbfsStream & stream = streams[i];
        const UString fault = cbfsStreamFault(stream);
        if (!fault.isEmpty() && !hasFaultyStream(before)) {
            setFailure(ReplaceErrors::UnusableStream, index, fault);
            return;
        }
        UByteArray unpacked;
        if (!unpackCbfsData(stream.bytes, stream.algorithm, unpacked))
            continue;
        const UINT32 size = (UINT32)unpacked.size();
        if (size > stream.memorySize) {
            setFailure(ReplaceErrors::OtherUnpackedSize, index,
                       usprintf("Has %Xh bytes of code, but memory for %Xh", size, stream.memorySize));
            return;
        }
        checkUnpacksInPlace(index, stream);
    }
}

// New data for a file or a segment of a CBFS. An FSP states its size in its own header, and the memory for it is
// that large
void FfsBuilder::checkCbfsData(const UModelIndex & index, const UByteArray & data, BuiltBytes & item)
{
    const UINT8 type = model->type(index);
    if (type != Types::CbfsFile && type != Types::CbfsPayloadSegment)
        return;
    if (holdsCbfsSegments(model, index)) {
        if ((UINT32)data.size() != model->bodySize(index))
            setFailure(ReplaceErrors::OtherSize, index,
                       usprintf("Has %Xh bytes of segments now, but the list of them says %Xh",
                                (UINT32)data.size(), model->bodySize(index)));
        else
            checkCbfsStreams(index, cbfsStreamsOf(model->header(index) + data), cbfsStreamsOf(model->full(index)));
        return;
    }
    const CbfsStream stream = cbfsStreamLike(model, index, data);
    checkCbfsStreams(index, std::vector<CbfsStream>(1, stream),
                     std::vector<CbfsStream>(1, cbfsStreamLike(model, index, model->body(index))));
    UByteArray unpacked;
    if (!unpackCbfsData(data, stream.algorithm, unpacked))
        return;
    const UINT32 size = (UINT32)unpacked.size();
    UINT32 oldSize = model->bodySize(index);
    if (stream.algorithm != COMPRESSION_ALGORITHM_NONE)
        oldSize = (UINT32)model->uncompressedData(index).size();
    if (size == oldSize)
        return;
    if (type == Types::CbfsFile && model->subtype(index) == CBFS_FILE_FSP)
        setFailure(ReplaceErrors::OtherUnpackedSize, index,
                   usprintf("Has %Xh bytes of code instead of %Xh", size, oldSize));
    else if (stream.algorithm != COMPRESSION_ALGORITHM_NONE)
        item.unpackedSize = size;
}

// coreboot unpacks a stage packed with LZ4 over itself, in the memory that the stage has. Other files are unpacked
// from where they lie
void FfsBuilder::checkUnpacksInPlace(const UModelIndex & index, const CbfsStream & stream)
{
    if (!stream.isStage || stream.algorithm != COMPRESSION_ALGORITHM_LZ4)
        return;
    const UINT32 needed = lz4MemoryInPlace(stream.bytes);
    if (needed > stream.memorySize)
        setFailure(
            ReplaceErrors::OverwritesItself, index,
            usprintf("The new stream needs %Xh bytes of memory to be unpacked over itself, %Xh more than the "
                     "stage has",
                     needed, needed - stream.memorySize));
}

// Adds the tail to the header and the body of an item. That of a file of a CBFS goes on to the place for the next
// file, so it follows the size of the data. Nothing but blank bytes can follow an empty file
void FfsBuilder::addTail(const UModelIndex & index, BuiltBytes & item) const
{
    UByteArray tail = model->tail(index);
    const UINT32 used = (UINT32)item.bytes.size();
    const UINT32 oldSize = model->fullSize(index);
    const bool isCbfsFile = model->type(index) == Types::CbfsFile;
    if (isCbfsFile && (used != oldSize - (UINT32)tail.size() || isEmptyCbfsFile(item.bytes))) {
        const UINT32 size = (used + CBFS_FILE_ALIGNMENT - 1) / CBFS_FILE_ALIGNMENT * CBFS_FILE_ALIGNMENT;
        tail = UByteArray((int)(size - used), (char)ERASED_BYTE);
    }
    item.bytes += tail;
    item.tailSize = (UINT32)tail.size();
}

// The hash in the header of a file of a CBFS follows its data. One that was wrong stays as it is
void FfsBuilder::renewCbfsHash(const UModelIndex & index, BuiltBytes & item)
{
    if (model->type(index) != Types::CbfsFile || !item.changed.isValid())
        return;
    const UByteArray original = model->full(index);
    const UINT32 offset = cbfsDataHashOffset(original);
    const UByteArray oldHash = cbfsDataHash(original);
    if (offset == 0 || original.mid((int)offset, oldHash.size()) != oldHash)
        return;
    const NewHash hash = { index, cbfsDataHash(item.bytes), IntegrityMechanisms::CbfsFileHash, item.changed,
                           UString() };
    writeNewHash(hash, offset, offset, item);
}

FfsBuilder::BuiltBytes FfsBuilder::buildReplacement(const UModelIndex & index, const ItemReplacement & replacement)
{
    BuiltBytes item;
    item.bytes = replacement.bytes;
    UINT32 offset = 0;
    UINT32 writtenSize = (UINT32)replacement.bytes.size();
    UString text("Replaced");
    const bool isCbfsFile = model->type(index) == Types::CbfsFile;
    if (replacement.isBody) {
        item.bytes = model->header(index) + replacement.bytes;
        offset = model->headerSize(index);
        text = UString("Body replaced");
        if (model->type(index) == Types::AcpiTable && writeTableLength(model->full(index), item.bytes)) {
            offset = 0;
            writtenSize += model->headerSize(index);
            text += UString(", and the length in the header follows it");
        }
    }
    else if (isCbfsFile) {
        item.bytes = replacement.bytes.left((int)cbfsDataEnd(replacement.bytes));
    }
    if (replacement.isBody || isCbfsFile)
        addTail(index, item);
    item.changed = index;
    countItem(index, false);
    const UINT8 type = model->type(index);
    if (!fitHeader(index, !replacement.isBody, item))
        return item;
    // A file that nobody uses can be changed and stay so
    const int stateOffset = (int)offsetof(EFI_FFS_FILE_HEADER, State);
    const bool isNewFile = type == Types::File && !replacement.isBody && item.bytes.size() > stateOffset;
    VOLUME_RECORD volumeRecord = { };
    UString state;
    if (isNewFile
        && item.bytes.at(stateOffset) != model->header(index).at(stateOffset)
        && model->record(model->parent(index), volumeRecord))
        state = fitState(item.bytes, volumeRecord.emptyByte);
    if (type == Types::File || type == Types::Section)
        linkNewCode(index, model->parent(index), model->base(index), type == Types::File, item.bytes);
    addLogEntry(index, BuildResults::Replaced, text);
    logEntries.back().written = placesOf(model, index, offset, writtenSize);
    if (!state.isEmpty())
        addLogEntry(index, BuildResults::Changed, state);
    checkUnpackedSize(index, item.bytes);
    if (replacement.isBody) {
        if (type == Types::Section)
            readUnpackedSize(index, replacement.bytes, item);
        checkCbfsData(index, replacement.bytes, item);
        correctTables(index, item.bytes);
    }
    else if (isCbfsFile) {
        const UByteArray file = replacement.bytes.left((int)cbfsDataEnd(replacement.bytes));
        checkCbfsStreams(index, cbfsStreamsOf(file), cbfsStreamsOf(model->full(index)));
    }
    BuildLogEntry blocked = { };
    (void)buildFields(index, item, blocked); // Nothing is kept for a hash here
    if (replacement.isBody)
        renewCbfsHash(index, item);
    writeDescriptorHashes(index, item);
    return item;
}

void FfsBuilder::logPacking(const UModelIndex & index, const PackedData & packed, const UString & window)
{
    // A file of a CBFS can grow, and nobody knows yet how far
    const char* larger = "too many";
    const char* smaller = "to spare";
    if (model->type(index) == Types::CbfsFile || model->type(index) == Types::CbfsPayloadSegment) {
        larger = "more than before";
        smaller = "less than before";
    }
    for (size_t i = 0; i < packed.attempts.size(); i++) {
        const PackingAttempt & attempt = packed.attempts[i];
        UString text =
            UString("Packing with ") + window + attempt.settings + usprintf(": %Xh bytes", attempt.size);
        if (attempt.size > attempt.room)
            text += usprintf(", %Xh %s", attempt.size - attempt.room, larger);
        else
            text += usprintf(", %Xh %s", attempt.room - attempt.size, smaller);
        if (attempt.memory != 0)
            text += usprintf(", unpacked with %llXh bytes of memory", (unsigned long long)attempt.memory);
        addLogEntry(index, BuildResults::Tried, text);
    }
}

const PackedData & FfsBuilder::packOnce(const UModelIndex & index, const UByteArray & data,
                                        const PackingChoice & choice, PackedOnce & before) const
{
    // Without a stream there is only the reason why, and that takes no time to find again
    const bool isSameChoice =
        before.choice.hasLargestWindow == choice.hasLargestWindow && before.choice.attempt == choice.attempt;
    if (before.packed.bytes.isEmpty() || !isSameChoice || before.data != data) {
        const PackedStream stream = packedStreamOf(model, index);
        PackingChoice streamChoice = choice;
        streamChoice.isSizeStated = stream.isSizeStated;
        streamChoice.mostLiteralBits = stream.mostLiteralBits;
        before.choice = choice;
        before.packed = packLike(data, stream.algorithm, model->body(index).mid((int)stream.offset),
                                 statedUnpackerMemory(model, index), streamChoice);
        before.data = data;
    }
    return before.packed;
}

// A size as people say it
static UString sizeInWords(const UINT32 size)
{
    static const UINT32 KILOBYTE = 0x400;
    static const UINT32 MEGABYTE = 0x100000;
    if (size % MEGABYTE == 0)
        return usprintf("%u MB", size / MEGABYTE);
    if (size % KILOBYTE == 0)
        return usprintf("%u KB", size / KILOBYTE);
    return usprintf("%Xh bytes", size);
}

void FfsBuilder::logWindow(const UModelIndex & index, const UINT32 window, const UINT32 oldWindow,
                           const UModelIndex & changed)
{
    addLogEntry(index, BuildResults::Widened,
                UString("Packed with a window of ")
                    + sizeInWords(window)
                    + UString(" instead of ")
                    + sizeInWords(oldWindow),
                std::vector<UModelIndex>(1, changed));
}

// Packs the data of a section, with a larger window if it may have one and that helps
const PackedData & FfsBuilder::packSection(const UModelIndex & index, const BuiltBytes & data)
{
    const void* const section = index.internalPointer();
    PackedSections & sections = holdsNewOrder(index) ? packedReordered : packedBefore;
    PackedBefore & before = sections[section];
    before.index = index;
    const std::map<const void*, PackingChoice>::const_iterator single = singlePackings.find(section);
    if (single != singlePackings.end()) {
        const PackedData & packed = packOnce(index, data.bytes, single->second, before.single);
        logPacking(index, packed);
        if (single->second.hasLargestWindow && !packed.bytes.isEmpty())
            logWindow(index, packed.window, packedBefore[section].usual.packed.window, data.changed);
        return packed;
    }
    const PackedData & usual = packOnce(index, data.bytes, PackingChoice(), before.usual);
    logPacking(index, usual);
    if (usual.bytes.isEmpty() || widenedSections.count(section) == 0)
        return usual;
    PackingChoice choice;
    choice.hasLargestWindow = true;
    const PackedData & widened = packOnce(index, data.bytes, choice, before.widened);
    logPacking(index, widened, UString("a window of ") + sizeInWords(widened.window) + UString(", "));
    if (widened.bytes.isEmpty() || widened.bytes.size() >= usual.bytes.size())
        return usual;
    logWindow(index, widened.window, usual.window, data.changed);
    return widened;
}

// An item whose unpacked data has a change in it. Data that came out as it was keeps its packed bytes
FfsBuilder::BuiltBytes FfsBuilder::buildPacked(const UModelIndex & index, const BuiltBytes & data)
{
    BuiltBytes item = asIs(index);
    if (data.bytes == model->uncompressedData(index))
        return item;
    const PackedData & packed = packSection(index, data);
    if (packed.bytes.isEmpty()) {
        setFailure(ReplaceErrors::NotPackable, index, UString("Not packed: ") + packed.problem);
        return item;
    }
    if (model->type(index) == Types::CbfsFile)
        checkUnpacksInPlace(index, cbfsStreamLike(model, index, packed.bytes));
    const UINT32 offset = packedStreamOf(model, index).offset;
    item.bytes = model->header(index) + model->body(index).left((int)offset) + packed.bytes;
    addTail(index, item);
    item.changed = data.changed;
    if (data.bytes.size() != model->uncompressedData(index).size())
        item.unpackedSize = (UINT32)data.bytes.size();
    item.unpackerMemory = packed.memory;
    addLogEntry(index, BuildResults::Packed, UString("Packed again"), std::vector<UModelIndex>(1, data.changed));
    logEntries.back().written =
        placesOf(model, index, model->headerSize(index) + offset, model->bodySize(index) - offset);
    logEntries.back().packedSize = (UINT32)item.bytes.size();
    return item;
}

// Gives a volume the new version that something in it needs
void FfsBuilder::makeVersion3(const UModelIndex & index, BuiltBytes & item)
{
    const std::map<const void*, UModelIndex>::const_iterator needed = newVersions.find(index.internalPointer());
    if (needed == newVersions.end())
        return;
    item.bytes = withVersion3(item.bytes);
    std::vector<UModelIndex> causes;
    if (needed->second.isValid())
        causes.push_back(needed->second);
    addLogEntry(index, BuildResults::NewVersion, UString("Is one of FFSv3 now, was one of FFSv2"), causes);
    const UINT32 offset = (UINT32)offsetof(EFI_FIRMWARE_VOLUME_HEADER, FileSystemGuid);
    logEntries.back().written = placesOf(model, index, offset, (UINT32)sizeof(EFI_GUID));
}

FfsBuilder::BuiltBytes FfsBuilder::buildItem(const UModelIndex & index)
{
    const Distance around = distance;
    distance = distanceOf(index, around);
    const BuiltBytes item = buildChanged(index);
    distance = around;
    return item;
}

FfsBuilder::BuiltBytes FfsBuilder::buildChanged(const UModelIndex & index)
{
    if (!buildsAll && changedItems.count(index.internalPointer()) == 0)
        return asIs(index);
    if (const ItemReplacement* const replacement = replacementOf(index))
        return buildReplacement(index, *replacement);
    const std::map<const void*, NewReference>::const_iterator moved = newReferences.find(index.internalPointer());
    if (moved != newReferences.end())
        return buildFitEntry(index, moved->second);

    const size_t logSize = logEntries.size();
    const BuildCounts counts = buildCounts;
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
    if (buildsAll && model->type(index) == Types::File && !hasValidFileState(index)) {
        countItem(index, false);
        addLogEntry(index, BuildResults::Copied, UString("Copied, its state isn't valid"));
        return asIs(index);
    }

    if (largeDataIn.count(index.internalPointer()) > 0 && !getVersion3(index, index, true))
        return asIs(index);

    BuiltBytes data;
    const Distance own = distance;
    distance = distanceIn(index, own);
    const bool isBuilt = buildItemsIn(index, data);
    distance = own;
    countItem(index, isBuilt);
    BuiltBytes item = asIs(index);
    if (isBuilt && model->hasEmptyUncompressedData(index)) {
        item.bytes = model->header(index) + data.bytes;
        if (!data.header.isEmpty())
            item.bytes = data.header + data.bytes;
        addTail(index, item);
        item.changed = data.changed;
        item.usedSpace = data.usedSpace;
        if (data.bytes.size() != model->body(index).size())
            item.unpackedSize = (UINT32)data.bytes.size(); // Compressed sections can hold data as it is
    }
    else if (isBuilt && !buildsAll) {
        item = buildPacked(index, data);
    }
    else if (isBuilt) {
        // The packer gives other bytes than the vendor's even for the same data, so nothing is packed without need
        const UByteArray unpacked = model->uncompressedData(index);
        const UINT32 offset = firstDifference(data.bytes, unpacked);
        std::vector<UModelIndex> causes;
        if (data.changed.isValid())
            causes.push_back(data.changed);
        if (offset < (UINT32)unpacked.size())
            addLogEntry(index, BuildResults::NotPacked,
                        usprintf("Unpacked data: changed at %Xh, packed data kept", offset), causes);
    }
    if (!buildsAll) {
        writeNewHashes(index, item);
        linkCode(index, item);
        if (!fitHeader(index, false, item))
            return item;
        makeVersion3(index, item);
    }
    BuildLogEntry blocked = { };
    if (buildFields(index, item, blocked)) {
        if (!buildsAll)
            renewCbfsHash(index, item);
        return item;
    }

    // A corrected item under a checksum that no longer fits is worse than the fault it had: the firmware may take
    // the file as broken now. So nothing in it changes, and the log says nothing about what is wrong in it
    size_t kept = logSize;
    for (size_t i = logSize; i < logEntries.size(); i++) {
        if (!isDecision(logEntries[i].result))
            continue;
        logEntries[kept] = logEntries[i];
        kept += 1;
    }
    logEntries.resize(kept);
    buildCounts = counts;
    countItem(index, false);
    addLogEntry(index, BuildResults::Copied, blocked.text, blocked.causes);
    return asIs(index);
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

    if (mode == REPLACE_MODE_AS_IS || mode == REPLACE_MODE_BODY)
        return U_NOT_IMPLEMENTED;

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
