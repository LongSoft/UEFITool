/* linkedimages.cpp

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#include "linkedimages.h"

#include "bytereader.h"
#include "formats/uefi/uefi_file.h"
#include "formats/uefi/uefi_section.h"
#include "rebaseimage.h"
#include "records.h"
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
std::vector<UINT32> LinkedImages::distancesOf(const UModelIndex & index) const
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

void LinkedImages::countImages(const UModelIndex & index, ImageCounts & counts) const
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
bool LinkedImages::isLinkedInVolume(const UModelIndex & index)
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

UINT8 LinkedImages::scopeOf(const UModelIndex & index)
{
    if (!isExecutable(model, index))
        return LinkScopes::Nothing;
    if (hasPin(model, index, true))
        return LinkScopes::Image;
    return isLinkedInVolume(index) ? LinkScopes::Volume : LinkScopes::Nothing;
}

bool LinkedImages::canBeLinked(const UModelIndex & index)
{
    if (scopeOf(index) == LinkScopes::Nothing || hasPin(model, index, false))
        return false;
    UByteArray image = model->body(index);
    return rebaseImage(image, 0);
}

bool LinkedImages::holdsLinkedCode(const UModelIndex & index)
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

bool LinkedImages::hasToStay(const UModelIndex & index)
{
    // Some firmware keeps the addresses of the SEC core and the PEI core in places the parser doesn't know
    const UINT8 subtype = model->subtype(index);
    const bool isCore = model->type(index) == Types::File
        && (subtype == EFI_FV_FILETYPE_SECURITY_CORE || subtype == EFI_FV_FILETYPE_PEI_CORE);
    if (isCore && !model->compressed(index))
        return true;
    // Data that goes on elsewhere is found by the places of its parts
    SPLIT_ITEM_RECORD splitRecord = { };
    SPLIT_ITEM_REST_RECORD restRecord = { };
    if (model->record(index, splitRecord) || model->record(index, restRecord) || hasPin(model, index, false))
        return true;
    if (scopeOf(index) != LinkScopes::Nothing && !canBeLinked(index))
        return true;
    // Code in a volume may run where it lies in an image without known addresses, or where the volume is copied to
    if (model->type(index) == Types::Volume
        && !model->compressed(index)
        && !hasAddress(model, index)
        && holdsLinkedCode(index))
        return true;
    for (int i = 0; i < model->rowCount(index); i++) {
        if (hasToStay(model->index(i, 0, index)))
            return true;
    }
    return false;
}
