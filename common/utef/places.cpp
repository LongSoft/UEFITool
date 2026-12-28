/* places.cpp

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#include "places.h"

#include <cstring>

#include "../bytereader.h"
#include "../formats/amd/amd_microcode.h"
#include "../formats/intel/intel_microcode.h"
#include "../records.h"
#include "../types.h"

bool hasJoinedData(const TreeModel & model, const UModelIndex & index)
{
    SPLIT_ITEM_RECORD splitRecord = { };
    return model.type(index) == Types::CpdPartition && model.record(index, splitRecord);
}

bool isInOwnData(const TreeModel & model, const UModelIndex & index)
{
    for (UModelIndex item = index.parent(); item.isValid(); item = item.parent()) {
        if (!model.hasEmptyUncompressedData(item))
            return true;
    }
    return false;
}

bool holdsOwnData(const TreeModel & model, const UModelIndex & index)
{
    if (!index.isValid() || model.hasEmptyUncompressedData(index))
        return false;
    return !hasJoinedData(model, index) || !isInOwnData(model, index);
}

// Where an item begins in the bytes of the one above, or in the data of that. Its offset counts the header of the
// one above in both cases, which isn't in the data
static UINT64 offsetIn(const TreeModel & model, const UModelIndex & parent, const UModelIndex & index)
{
    const UINT32 headerSize = holdsOwnData(model, parent) ? model.headerSize(parent) : 0;
    return model.offset(index) - headerSize;
}

ItemPlace placeOf(const TreeModel & model, const UModelIndex & index)
{
    ItemPlace place;
    for (UModelIndex item = index; item.isValid();) {
        PlaceRange range = { 0, model.fullSize(item) };
        do {
            const UModelIndex parent = item.parent();
            range.at += offsetIn(model, parent, item);
            item = parent;
        } while (item.isValid() && !holdsOwnData(model, item));
        place.insert(place.begin(), range);
    }
    return place;
}

bool fillsSameType(const TreeModel & model, const UModelIndex & index)
{
    const UModelIndex around = index.parent();
    if (!around.isValid() || model.type(around) != model.type(index) || model.rowCount(around) != 1)
        return false;
    if (holdsOwnData(model, around) || holdsOwnData(model, index))
        return false;
    return model.offset(index) == 0 && model.fullSize(index) == model.fullSize(around);
}

std::string rowsTo(const TreeModel & model, const UModelIndex & index)
{
    std::string rows;
    for (UModelIndex item = index; item.isValid(); item = item.parent()) {
        if (fillsSameType(model, item))
            continue;
        if (!rows.empty())
            rows.insert(0, ".");
        rows.insert(0, std::to_string(item.row()));
    }
    return rows;
}

bool guidOfItem(const TreeModel & model, const UModelIndex & index, EFI_GUID & guid)
{
    const UINT8 type = model.type(index);
    VOLUME_RECORD volume = { };
    FILE_RECORD file = { };
    GUIDED_SECTION_RECORD guided = { };
    FREEFORM_GUIDED_SECTION_RECORD freeform = { };
    if (type == Types::Volume && model.record(index, volume) && volume.hasExtendedHeader)
        guid = volume.extendedHeaderGuid;
    else if (type == Types::File && model.record(index, file))
        guid = file.guid;
    else if (type == Types::Section && model.record(index, guided))
        guid = guided.guid;
    else if (type == Types::Section && model.record(index, freeform))
        guid = freeform.guid;
    else
        return false;
    return true;
}

bool microcodeCpuIdOf(const TreeModel & model, const UModelIndex & index, UINT32 & cpuId)
{
    // The header is the beginning of the item's body
    const UByteArray update = model.body(index);
    INTEL_MICROCODE_HEADER intelHeader = { };
    AMD_MICROCODE_HEADER amdHeader = { };
    if (model.type(index) == Types::IntelMicrocode && ByteReader(update).read(0, intelHeader)) {
        cpuId = intelHeader.ProcessorSignature;
        return true;
    }
    if (model.type(index) == Types::AmdMicrocode && ByteReader(update).read(0, amdHeader)) {
        cpuId = amdHeader.ProcessorSignature;
        return true;
    }
    return false;
}

ItemPointer pointerTo(const TreeModel & model, const UModelIndex & index)
{
    ItemPointer pointer;
    pointer.place = placeOf(model, index);
    pointer.type = model.type(index);
    pointer.hasGuid = guidOfItem(model, index, pointer.guid);
    return pointer;
}

static bool fits(const TreeModel & model, const UModelIndex & index, const ItemPointer & pointer)
{
    EFI_GUID guid = { };
    if (model.type(index) != pointer.type)
        return false;
    return !pointer.hasGuid || (guidOfItem(model, index, guid) && memcmp(&guid, &pointer.guid, sizeof(guid)) == 0);
}

// Goes down to the items with the range, which lies at an offset in the data of the parent's items
class PlaceSearch {
public:
    PlaceSearch(const TreeModel & model, const ItemPlace & place) : model(model), place(place) { }

    // The item with the whole place that the pointer fits
    UModelIndex exact(const ItemPointer & pointer, const UModelIndex & parent, const UINT64 base,
                      const size_t depth) const
    {
        for (int row = 0; row < model.rowCount(parent); row++) {
            const UModelIndex item = model.index(row, 0, parent);
            const PlaceRange range = { base + offsetIn(model, parent, item), model.fullSize(item) };
            if (!holds(range, place[depth]))
                continue;
            const bool isThere = range == place[depth];
            const bool isLast = depth + 1 == place.size();
            if (isThere && isLast && fits(model, item, pointer))
                return item;
            UModelIndex found;
            if (!holdsOwnData(model, item))
                found = exact(pointer, item, range.at, depth);
            else if (isThere && !isLast)
                found = exact(pointer, item, 0, depth + 1);
            if (found.isValid())
                return found;
        }
        return UModelIndex();
    }

    // The deepest item that holds the place, or as many of its ranges as there are
    UModelIndex around(const UModelIndex & parent, const UINT64 base, const size_t depth) const
    {
        for (int row = 0; row < model.rowCount(parent); row++) {
            const UModelIndex item = model.index(row, 0, parent);
            const PlaceRange range = { base + offsetIn(model, parent, item), model.fullSize(item) };
            if (!holds(range, place[depth]))
                continue;
            UModelIndex found;
            if (!holdsOwnData(model, item))
                found = around(item, range.at, depth);
            else if (range == place[depth] && depth + 1 < place.size())
                found = around(item, 0, depth + 1);
            return found.isValid() ? found : item;
        }
        return UModelIndex();
    }

private:
    const TreeModel & model;
    const ItemPlace & place;

    static bool holds(const PlaceRange & outer, const PlaceRange & inner)
    {
        return inner.at >= outer.at && inner.size <= outer.size && inner.at - outer.at <= outer.size - inner.size;
    }
};

UModelIndex itemAtPlace(const TreeModel & model, const ItemPointer & pointer)
{
    if (pointer.place.empty())
        return UModelIndex();
    return PlaceSearch(model, pointer.place).exact(pointer, UModelIndex(), 0, 0);
}

UModelIndex itemAround(const TreeModel & model, const ItemPlace & place)
{
    return place.empty() ? UModelIndex() : PlaceSearch(model, place).around(UModelIndex(), 0, 0);
}
