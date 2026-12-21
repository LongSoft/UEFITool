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

#include "bytereader.h"
#include "formats/uefi/uefi_file.h"
#include "formats/uefi/uefi_section.h"
#include "rebaseimage.h"
#include "records.h"
#include "resolver.h"
#include "types.h"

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

// The volume in whose own bytes an item lies, invalid for one in packed data of the volume
static UModelIndex volumeOf(const TreeModel* model, const UModelIndex & index)
{
    for (UModelIndex parent = model->parent(index); parent.isValid(); parent = model->parent(parent)) {
        if (model->type(parent) == Types::Volume)
            return parent;
        if (isPacked(model, parent))
            break;
    }
    return UModelIndex();
}

static bool hasAddress(const TreeModel* model, const UModelIndex & index)
{
    for (UModelIndex item = index; item.isValid(); item = model->parent(item)) {
        ADDRESS_MAPPING_RECORD mappingRecord = { };
        if (model->record(item, mappingRecord))
            return true;
    }
    return false;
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

// An image that nothing can be compared with is linked for its place if its volume would lie at a whole page then
bool ItemPlaces::isLinkedInVolume(const UModelIndex & index)
{
    const std::vector<UINT32> distances = distancesOf(index);
    const UModelIndex volume = volumeOf(model, index);
    if (distances.empty() || !volume.isValid())
        return false;
    if (volumes.count(volume.internalPointer()) == 0)
        countImages(volume, volumes[volume.internalPointer()]);
    const ImageCounts & counts = volumes[volume.internalPointer()];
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

void ItemPlaces::clear()
{
    volumes.clear();
    relations.clear();
    hasReferences = false;
}

void ItemPlaces::collectReferences(const UModelIndex & index)
{
    const std::vector<ItemRecord> records = model->records(index, RecordKinds::Reference);
    for (size_t i = 0; i < records.size(); i++) {
        REFERENCE_RECORD reference = { };
        ReferenceTarget target = { };
        if (!ByteReader(records[i].data).read(0, reference) || !resolveReference(model, index, reference, target))
            continue;
        const bool isRelative = reference.encoding == ReferenceEncodings::RelativeJump;
        const Relation relation = { index, isRelative };
        relations[target.item.internalPointer()].push_back(relation);
        if (isRelative) {
            const Relation back = { target.item, true };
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

// Whether something points at an item that would move. A jump to an item that moves along stays right
bool ItemPlaces::isReferenced(const UModelIndex & index, const UModelIndex & moved, StayReason & reason)
{
    const std::map<const void*, std::vector<Relation>>::const_iterator found =
        relations.find(index.internalPointer());
    if (found == relations.end())
        return false;
    for (size_t i = 0; i < found->second.size(); i++) {
        const Relation & relation = found->second[i];
        if (relation.isRelative && isIn(model, relation.other, moved))
            continue;
        reason.reason = StayReasons::Referenced;
        reason.source = relation.other;
        return true;
    }
    return false;
}

StayReason ItemPlaces::stayReason(const UModelIndex & index)
{
    if (!hasReferences)
        collectReferences(model->index(0, 0));
    hasReferences = true;
    StayReason reason;
    (void)hasToStay(index, index, reason);
    return reason;
}

bool ItemPlaces::hasToStay(const UModelIndex & index, const UModelIndex & moved, StayReason & reason)
{
    const UINT8 subtype = model->subtype(index);
    const bool isCore = model->type(index) == Types::File
        && (subtype == EFI_FV_FILETYPE_SECURITY_CORE || subtype == EFI_FV_FILETYPE_PEI_CORE);
    SPLIT_ITEM_RECORD splitRecord = { };
    SPLIT_ITEM_REST_RECORD restRecord = { };
    reason.item = index;
    if (isCore && !model->compressed(index))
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
    for (int i = 0; i < model->rowCount(index); i++) {
        if (hasToStay(model->index(i, 0, index), moved, reason))
            return true;
    }
    reason.item = UModelIndex();
    return false;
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
    }
    const std::vector<ItemRecord> pins = model->records(reason.item, RecordKinds::Pin);
    for (size_t i = 0; i < pins.size(); i++) {
        PIN_RECORD pinRecord = { };
        if (ByteReader(pins[i].data).read(0, pinRecord) && pinRecord.reason != PinReasons::RunsInPlace)
            return pinToUString(pinRecord);
    }
    return UString("it has a pin");
}
