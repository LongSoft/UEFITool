/* itemplaces.cpp

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#include "itemplaces.h"

#include <algorithm>

#include "bytereader.h"
#include "formats/uefi/uefi_file.h"
#include "formats/intel/intel_fit.h"
#include "formats/uefi/uefi_section.h"
#include "rebaseimage.h"
#include "records.h"
#include "resolver.h"
#include "types.h"
#include "utility.h"

// Volumes lie at whole pages, and linkers give images bases of whole 64 KB when they are told none
static const UINT32 VOLUME_PAGE = 0x1000;
static const UINT32 LINKER_BASE_STEP = 0x10000;

bool isPacked(const TreeModel* model, const UModelIndex & index)
{
    SPLIT_ITEM_RECORD splitRecord = { };
    return !model->hasEmptyUncompressedData(index) && !model->record(index, splitRecord);
}

static bool isExecutable(const TreeModel* model, const UModelIndex & index)
{
    const UINT8 subtype = model->subtype(index);
    return model->type(index) == Types::Section && (subtype == EFI_SECTION_PE32 || subtype == EFI_SECTION_TE);
}

static bool hasPin(const TreeModel* model, const UModelIndex & index, const bool isForCode)
{
    const std::vector<ItemRecord> pins = model->records(index, RecordKinds::Pin);
    for (size_t i = 0; i < pins.size(); i++) {
        PIN_RECORD pinRecord = { };
        const bool isCode =
            ByteReader(pins[i].data).read(0, pinRecord) && pinRecord.reason == PinReasons::RunsInPlace;
        if (isCode == isForCode)
            return true;
    }
    return false;
}

UModelIndex volumeWithBytesOf(const TreeModel* model, const UModelIndex & index)
{
    for (UModelIndex parent = model->parent(index); parent.isValid(); parent = model->parent(parent)) {
        if (model->type(parent) == Types::Volume)
            return parent;
        if (isPacked(model, parent))
            break;
    }
    return UModelIndex();
}

bool findAddress(const TreeModel* model, const UModelIndex & index, UINT32 & distance)
{
    for (UModelIndex item = index; item.isValid(); item = model->parent(item)) {
        ADDRESS_MAPPING_RECORD mappingRecord = { };
        if (model->record(item, mappingRecord)) {
            distance = (UINT32)mappingRecord.addressDiff - model->base(item);
            return true;
        }
    }
    return false;
}

static bool hasAddress(const TreeModel* model, const UModelIndex & index)
{
    UINT32 distance = 0;
    return findAddress(model, index, distance);
}

// How far from its place an image is linked. The base of a TE image can count the bytes taken off its start or not
std::vector<UINT32> ItemPlaces::distancesOf(const UModelIndex & index) const
{
    std::vector<UINT32> distances;
    if (!isExecutable(model, index))
        return distances;
    const UINT32 place = model->base(index) + model->headerSize(index);
    PE32_IMAGE_SECTION_RECORD peRecord = { };
    TE_IMAGE_SECTION_RECORD teRecord = { };
    if (model->record(index, peRecord) && peRecord.imageBase != 0)
        distances.push_back((UINT32)peRecord.imageBase - place);
    if (model->record(index, teRecord) && teRecord.originalImageBase != 0) {
        distances.push_back(teRecord.originalImageBase - place);
        if (teRecord.adjustedImageBase != teRecord.originalImageBase)
            distances.push_back(teRecord.adjustedImageBase - place);
    }
    return distances;
}

void ItemPlaces::countImages(const UModelIndex & index, ImageCounts & counts) const
{
    for (int i = 0; i < model->rowCount(index); i++) {
        const UModelIndex item = model->index(i, 0, index);
        const std::vector<UINT32> distances = distancesOf(item);
        for (size_t k = 0; k < distances.size(); k++)
            counts[distances[k]] += 1;
        if (model->type(item) != Types::Volume && !isPacked(model, item))
            countImages(item, counts);
    }
}

const ItemPlaces::ImageCounts & ItemPlaces::countsOf(const UModelIndex & volume)
{
    if (volumes.count(volume.internalPointer()) == 0)
        countImages(volume, volumes[volume.internalPointer()]);
    return volumes[volume.internalPointer()];
}

// An image that nothing can be compared with is linked for its place if its volume would lie at a whole page then
bool ItemPlaces::isLinkedInVolume(const UModelIndex & index)
{
    const std::vector<UINT32> distances = distancesOf(index);
    const UModelIndex volume = volumeWithBytesOf(model, index);
    if (distances.empty() || !volume.isValid())
        return false;
    const ImageCounts & counts = countsOf(volume);
    const UINT32 linkedAt = distances[0] + model->base(index) + model->headerSize(index);
    for (size_t i = 0; i < distances.size(); i++) {
        const ImageCounts::const_iterator images = counts.find(distances[i]);
        if (images != counts.end() && images->second > 1)
            return true;
        if ((distances[i] + model->base(volume)) % VOLUME_PAGE == 0 && linkedAt % LINKER_BASE_STEP != 0)
            return true;
    }
    return false;
}

UINT8 ItemPlaces::scopeOf(const UModelIndex & index)
{
    if (!isExecutable(model, index))
        return LinkScopes::Nothing;
    if (hasPin(model, index, true))
        return LinkScopes::Image;
    return isLinkedInVolume(index) ? LinkScopes::Volume : LinkScopes::Nothing;
}

// Counts the TE images linked at a distance by the way they state their base
void ItemPlaces::countStatedBases(const UModelIndex & index, const UINT32 distance, int & stated,
                                  int & adjusted) const
{
    for (int i = 0; i < model->rowCount(index); i++) {
        const UModelIndex item = model->index(i, 0, index);
        TE_IMAGE_SECTION_RECORD teRecord = { };
        if (model->record(item, teRecord)) {
            const UINT32 linkedAt = model->base(item) + model->headerSize(item) + distance;
            if (teRecord.originalImageBase == linkedAt)
                stated += 1;
            if (teRecord.adjustedImageBase == linkedAt)
                adjusted += 1;
        }
        if (model->type(item) != Types::Volume && !isPacked(model, item))
            countStatedBases(item, distance, stated, adjusted);
    }
}

// The first image that runs in place, an item itself or one in it
UModelIndex ItemPlaces::findLinkedImage(const UModelIndex & index)
{
    if (index.isValid() && scopeOf(index) != LinkScopes::Nothing)
        return index;
    for (int i = 0; i < model->rowCount(index); i++) {
        const UModelIndex item = model->index(i, 0, index);
        if (model->type(item) == Types::Volume || isPacked(model, item))
            continue;
        const UModelIndex found = findLinkedImage(item);
        if (found.isValid())
            return found;
    }
    return UModelIndex();
}

// The largest power of two an address is a multiple of
static UINT32 alignmentOf(const UINT32 address)
{
    return address == 0 ? UINT32_MAX : address & (0U - address);
}

// How many images of a volume are linked at a distance
static UINT32 countAt(const std::map<UINT32, UINT32> & counts, const UINT32 distance)
{
    const std::map<UINT32, UINT32>::const_iterator found = counts.find(distance);
    return found == counts.end() ? 0 : found->second;
}

// The distances most images of a volume share, or those of the replaced one that most share with it. Images that
// don't run in place are linked for nothing and share none. A single one is taken at its word
std::vector<UINT32> ItemPlaces::commonDistances(const UModelIndex & volume, const UModelIndex & replaced)
{
    const ImageCounts counts = countsOf(volume);
    std::vector<UINT32> distances;
    const UModelIndex oldImage = replaced.isValid() ? findLinkedImage(replaced) : UModelIndex();
    if (oldImage.isValid()) {
        distances = distancesOf(oldImage);
    }
    else {
        for (ImageCounts::const_iterator images = counts.begin(); images != counts.end(); ++images) {
            if (images->second > 1)
                distances.push_back(images->first);
        }
    }
    if (distances.empty())
        distances = distancesOf(findLinkedImage(volume));
    UINT32 mostImages = 0;
    for (size_t i = 0; i < distances.size(); i++)
        mostImages = std::max(mostImages, countAt(counts, distances[i]));
    std::vector<UINT32> common;
    for (size_t i = 0; i < distances.size(); i++) {
        if (countAt(counts, distances[i]) == mostImages)
            common.push_back(distances[i]);
    }
    return common;
}

// Finds an image of a volume that runs in place and isn't linked in the way given. A distance that one image has
// for sure is right for it, whatever the others have
UModelIndex ItemPlaces::findOtherWay(const UModelIndex & index, const VolumeLink & link, const bool isAnyDistance)
{
    for (int i = 0; i < model->rowCount(index); i++) {
        const UModelIndex item = model->index(i, 0, index);
        if (scopeOf(item) != LinkScopes::Nothing) {
            const std::vector<UINT32> distances = distancesOf(item);
            const bool hasDistance =
                std::find(distances.begin(), distances.end(), link.distance) != distances.end();
            const UINT32 linkedAt = model->base(item) + model->headerSize(item) + link.distance;
            TE_IMAGE_SECTION_RECORD teRecord = { };
            const bool hasTwoBases =
                model->record(item, teRecord) && teRecord.originalImageBase != teRecord.adjustedImageBase;
            const bool hasOtherBase = hasTwoBases && (teRecord.originalImageBase == linkedAt) != link.statesPlace;
            if ((!hasDistance && !isAnyDistance) || (hasDistance && hasOtherBase))
                return item;
        }
        if (model->type(item) == Types::Volume || isPacked(model, item))
            continue;
        const UModelIndex found = findOtherWay(item, link, isAnyDistance);
        if (found.isValid())
            return found;
    }
    return UModelIndex();
}

// TE images with the same number of bytes taken off share two distances, of which one puts the volume at an odd
// address
VolumeLink ItemPlaces::linkIn(const UModelIndex & volume, const UModelIndex & replaced)
{
    VolumeLink link = { LinkScopes::Nothing, 0, false, UModelIndex() };
    const std::vector<UINT32> distances = commonDistances(volume, replaced);
    if (distances.empty())
        return link;

    UINT32 known = 0;
    const bool isKnown = !model->compressed(volume) && findAddress(model, volume, known);
    link.scope = LinkScopes::Volume;
    UINT32 largest = 0;
    for (size_t i = 0; i < distances.size(); i++) {
        const UINT32 alignment = alignmentOf(distances[i] + model->base(volume));
        if (isKnown && distances[i] == known) {
            link.scope = LinkScopes::Image;
            link.distance = known;
            break;
        }
        if (alignment > largest) {
            largest = alignment;
            link.distance = distances[i];
        }
    }
    int stated = 0;
    int adjusted = 0;
    countStatedBases(volume, link.distance, stated, adjusted);
    link.statesPlace = stated > adjusted;
    const bool isFromReplaced = replaced.isValid() && findLinkedImage(replaced).isValid();
    link.otherWay = findOtherWay(volume, link, isFromReplaced);
    return link;
}

bool ItemPlaces::canBeLinked(const UModelIndex & index)
{
    if (scopeOf(index) == LinkScopes::Nothing || hasPin(model, index, false))
        return false;
    UByteArray image = model->body(index);
    return rebaseImage(image, 0);
}

bool ItemPlaces::holdsLinkedCode(const UModelIndex & index)
{
    if (scopeOf(index) == LinkScopes::Volume)
        return true;
    if (isPacked(model, index))
        return false;
    for (int i = 0; i < model->rowCount(index); i++) {
        if (holdsLinkedCode(model->index(i, 0, index)))
            return true;
    }
    return false;
}

bool ItemPlaces::isKept(const UModelIndex & index) const
{
    return keptItems.count(index.internalPointer()) > 0;
}

void ItemPlaces::keep(const std::vector<UModelIndex> & indexes)
{
    for (size_t i = 0; i < indexes.size(); i++)
        keptItems.insert(indexes[i].internalPointer());
    knownReasons.clear();
}

void ItemPlaces::clear()
{
    volumes.clear();
    relations.clear();
    emptyPlaces.clear();
    swapBlockStarts.clear();
    knownReasons.clear();
    hasReferences = false;
    keptItems.clear();
}

bool isMicrocodeEntry(const TreeModel* model, const UModelIndex & index)
{
    INTEL_FIT_ENTRY entry;
    const UByteArray bytes = model->header(index);
    return model->type(index) == Types::IntelFitEntry
        && ByteReader(bytes).read(0, entry)
        && entry.Type == INTEL_FIT_TYPE_MICROCODE;
}

// The FIT pointer of a block is as far from its end as the one below 4 GB is from there
void ItemPlaces::addSwapBlocks(const UModelIndex & index, const UINT32 field)
{
    UINT32 distance = 0;
    if (!findAddress(model, index, distance))
        return;
    const UINT64 end = 0x100000000ULL;
    const UINT64 pointerAddress = (UINT32)(model->base(index) + field + distance);
    for (UINT64 size = TOP_SWAP_MIN_SIZE; size <= TOP_SWAP_MAX_SIZE; size *= 2) {
        if (pointerAddress != end - size - INTEL_FIT_POINTER_OFFSET)
            continue;
        swapBlockStarts.push_back(end - 2 * size);
        swapBlockStarts.push_back(end - size);
    }
}

// Such a reference changes when either of its ends moves
static bool isRelativeEncoding(const UINT8 encoding)
{
    return encoding == ReferenceEncodings::RelativeJump
        || encoding == ReferenceEncodings::ListOffset
        || encoding == ReferenceEncodings::ListEndOffset;
}

void ItemPlaces::collectReferences(const UModelIndex & index)
{
    const std::vector<ItemRecord> records = model->records(index, RecordKinds::Reference);
    const bool isForMicrocode = !records.empty() && isMicrocodeEntry(model, index);
    for (size_t i = 0; i < records.size(); i++) {
        REFERENCE_RECORD reference = { };
        ReferenceTarget target = { };
        if (!ByteReader(records[i].data).read(0, reference) || !resolveReference(model, index, reference, target))
            continue;
        if (reference.purpose == ReferencePurposes::FitPointer)
            addSwapBlocks(index, reference.field);
        const bool isRelative = isRelativeEncoding(reference.encoding);
        UModelIndex origin;
        if (isRelative)
            origin = index;
        else if (reference.encoding == ReferenceEncodings::VolumeOffset)
            origin = model->findParentOfType(index, Types::Volume);
        const bool isUpdate = model->type(target.item) == Types::IntelMicrocode;
        const bool isSlot = isForMicrocode && (!isUpdate || target.offset != 0);
        const Relation relation = { index, target.offset, origin,
                                    isForMicrocode && (!isUpdate || target.offset == 0) };
        relations[target.item.internalPointer()].push_back(relation);
        if (isSlot) {
            const EmptyMicrocodePlace slot = { model->base(target.item) + target.offset, index };
            emptyPlaces.push_back(slot);
        }
        // Firmware looks for what holds the offsets of a volume at its place in there, so it stays as well
        if (origin.isValid()) {
            UModelIndex backOrigin = origin;
            if (isRelative)
                backOrigin = target.item;
            const Relation back = { target.item, 0, backOrigin, false };
            relations[index.internalPointer()].push_back(back);
        }
    }
    for (int i = 0; i < model->rowCount(index); i++)
        collectReferences(model->index(i, 0, index));
}

static bool isIn(const TreeModel* model, const UModelIndex & index, const UModelIndex & holder)
{
    UModelIndex item = index;
    while (item.isValid() && item != holder)
        item = model->parent(item);
    return item.isValid();
}

// Whether something points at an item that would move. A jump to an item that moves along stays right. An entry of
// a FIT for microcode can follow an update, so it is only named where nothing else points there
bool ItemPlaces::isReferenced(const UModelIndex & index, const UModelIndex & moved, StayReason & reason)
{
    const std::map<const void*, std::vector<Relation>>::const_iterator found =
        relations.find(index.internalPointer());
    if (found == relations.end())
        return false;
    for (size_t i = 0; i < found->second.size(); i++) {
        const Relation & relation = found->second[i];
        if (relation.origin.isValid() && isIn(model, relation.origin, moved))
            continue;
        if (reason.reason != StayReasons::Referenced || !relation.isMicrocodeEntry)
            reason.source = relation.other;
        reason.reason = StayReasons::Referenced;
        if (!relation.isMicrocodeEntry)
            return true;
    }
    return reason.reason == StayReasons::Referenced;
}

void ItemPlaces::collectAllReferences()
{
    if (!hasReferences)
        collectReferences(model->index(0, 0));
    hasReferences = true;
}

bool ItemPlaces::isOnlyLedToByEntries(const UModelIndex & index)
{
    collectAllReferences();
    if (isKept(index) || !model->records(index, RecordKinds::Pin).empty())
        return false;
    const std::vector<Relation> & found = relations[index.internalPointer()];
    for (size_t i = 0; i < found.size(); i++) {
        if (!found[i].isMicrocodeEntry)
            return false;
    }
    return true;
}

bool ItemPlaces::canMoveAlone(const UModelIndex & update)
{
    if (model->type(update) != Types::IntelMicrocode || model->compressed(update))
        return false;
    return isOnlyLedToByEntries(update) && !relations[update.internalPointer()].empty();
}

bool ItemPlaces::isNamedByEntry(const UModelIndex & update)
{
    return !entriesLeadingTo(update).empty();
}

std::vector<UModelIndex> ItemPlaces::entriesLeadingTo(const UModelIndex & update)
{
    std::vector<UModelIndex> entries;
    collectAllReferences();
    const std::vector<Relation> & found = relations[update.internalPointer()];
    for (size_t i = 0; i < found.size(); i++) {
        if (found[i].isMicrocodeEntry)
            entries.push_back(found[i].other);
    }
    return entries;
}

UINT32 ItemPlaces::roomForMicrocode(const UModelIndex & padding)
{
    collectAllReferences();
    if (isKept(padding))
        return 0;
    // The parser pins a padding for the data in it, which stays. The room is in front of them
    const std::vector<ItemRecord> pins = model->records(padding, RecordKinds::Pin);
    for (size_t i = 0; i < pins.size(); i++) {
        PIN_RECORD pinRecord = { };
        const bool isForData = ByteReader(pins[i].data).read(0, pinRecord)
            && pinRecord.reason == PinReasons::NotUnderstood
            && pinRecord.detail == NotUnderstoodCauses::DataPadding;
        if (!isForData)
            return 0;
    }
    UINT32 room = model->fullSize(padding);
    const std::vector<Relation> & found = relations[padding.internalPointer()];
    for (size_t i = 0; i < found.size(); i++) {
        if (!found[i].isMicrocodeEntry)
            room = std::min(room, found[i].offset);
    }
    return room;
}

UINT32 ItemPlaces::firstReferencedByte(const UModelIndex & index, UModelIndex* source)
{
    collectAllReferences();
    UINT32 offset = model->fullSize(index);
    const std::vector<Relation> & found = relations[index.internalPointer()];
    for (size_t i = 0; i < found.size(); i++) {
        if (found[i].offset >= offset)
            continue;
        offset = found[i].offset;
        if (source)
            *source = found[i].other;
    }
    return offset;
}

const std::vector<UINT64> & ItemPlaces::swapBlocks()
{
    collectAllReferences();
    return swapBlockStarts;
}

const std::vector<EmptyMicrocodePlace> & ItemPlaces::emptyMicrocodePlaces()
{
    collectAllReferences();
    return emptyPlaces;
}

StayReason ItemPlaces::stayReason(const UModelIndex & index)
{
    const std::map<const void*, StayReason>::const_iterator known = knownReasons.find(index.internalPointer());
    if (known != knownReasons.end())
        return known->second;
    collectAllReferences();
    StayReason reason;
    (void)hasToStay(index, index, reason);
    knownReasons[index.internalPointer()] = reason;
    return reason;
}

StayReason ItemPlaces::ownStayReason(const UModelIndex & index, const UModelIndex & moved)
{
    collectAllReferences();
    StayReason reason;
    (void)hasOwnReason(index, moved, reason);
    return reason;
}

bool ItemPlaces::hasOwnReason(const UModelIndex & index, const UModelIndex & moved, StayReason & reason)
{
    const UINT8 subtype = model->subtype(index);
    const bool isCore = model->type(index) == Types::File
        && (subtype == EFI_FV_FILETYPE_SECURITY_CORE || subtype == EFI_FV_FILETYPE_PEI_CORE);
    SPLIT_ITEM_RECORD splitRecord = { };
    SPLIT_ITEM_REST_RECORD restRecord = { };
    reason.item = index;
    if (isKept(index))
        reason.reason = StayReasons::KeptByUser;
    else if (isCore && !model->compressed(index))
        reason.reason = StayReasons::Core;
    else if (model->record(index, splitRecord) || model->record(index, restRecord))
        reason.reason = StayReasons::SplitData;
    else if (hasPin(model, index, false))
        reason.reason = StayReasons::Pinned;
    else if (scopeOf(index) != LinkScopes::Nothing && !canBeLinked(index))
        reason.reason = StayReasons::NotLinkable;
    else if (model->type(index) == Types::Volume
             && !model->compressed(index)
             && !hasAddress(model, index)
             && holdsLinkedCode(index))
        reason.reason = StayReasons::UnknownAddress;
    if (reason.reason != StayReasons::None || isReferenced(index, moved, reason))
        return true;
    reason.item = UModelIndex();
    return false;
}

bool ItemPlaces::hasToStay(const UModelIndex & index, const UModelIndex & moved, StayReason & reason)
{
    if (hasOwnReason(index, moved, reason))
        return true;
    for (int i = 0; i < model->rowCount(index); i++) {
        if (hasToStay(model->index(i, 0, index), moved, reason))
            return true;
    }
    return false;
}

bool ItemPlaces::isPinned(const UModelIndex & index) const
{
    return hasPin(model, index, false);
}

bool ItemPlaces::isKnownToParser(const StayReason & reason) const
{
    const bool isOwnRule = reason.reason == StayReasons::Core
        || reason.reason == StayReasons::UnknownAddress
        || (reason.reason == StayReasons::NotLinkable && !hasPin(model, reason.item, true));
    return !isOwnRule;
}

static UString pinToUString(const PIN_RECORD & pinRecord)
{
    if (pinRecord.reason == PinReasons::NotUnderstood && pinRecord.detail == NotUnderstoodCauses::UnknownPointer)
        return UString("nothing tells how firmware finds it");
    switch (pinRecord.reason) {
        case PinReasons::RomHole:           return UString("it is a hole in the ROM that firmware counts on");
        case PinReasons::FfsFixedAttribute: return UString("its file attributes say so");
        case PinReasons::LocatedByAddress:  return UString("firmware finds it by its address");
        case PinReasons::NotUnderstood:     return UString("the parser doesn't understand all of it");
        case PinReasons::WrittenAtRunTime:  return UString("firmware writes to it at run time");
    }
    return usprintf("it has a pin of reason %u", pinRecord.reason);
}

UString ItemPlaces::stayReasonToUString(const StayReason & reason) const
{
    switch (reason.reason) {
        case StayReasons::None:           return UString("it can move");
        case StayReasons::Core:           return UString("its address may be kept where nobody looks");
        case StayReasons::SplitData:      return UString("its data goes on elsewhere");
        case StayReasons::NotLinkable:    return UString("its code can't be linked for another address");
        case StayReasons::UnknownAddress: return UString("nobody knows where the code in it runs");
        case StayReasons::Referenced:     return UString("something points at it");
        case StayReasons::KeptByUser:     return UString("it is to be kept in place");
    }
    const std::vector<ItemRecord> pins = model->records(reason.item, RecordKinds::Pin);
    for (size_t i = 0; i < pins.size(); i++) {
        PIN_RECORD pinRecord = { };
        if (ByteReader(pins[i].data).read(0, pinRecord) && pinRecord.reason != PinReasons::RunsInPlace)
            return pinToUString(pinRecord);
    }
    return UString("it has a pin");
}
