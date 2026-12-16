/* lenovo_area_table.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of Lenovo's area table, called through the table of formats.
 */

#include "lenovo_area_table.h"

#include <cstddef>
#include <vector>

#include "../../bytereader.h"
#include "../../iteminfo.h"
#include "../../parsercontext.h"
#include "../../types.h"
#include "../../utility.h"
#include "../formats.h"

// Whether the area can be the one with this number, with its data behind the ones of the areas before
static bool isArea(const LENOVO_AREA & area, const size_t number, const UINT64 dataEnd)
{
    if (number == 0 && area.Name != LENOVO_AREA_TABLE_SIGNATURE)
        return false;
    if (number == 1 && area.Name != LENOVO_AREA_TABLE_SIGNATURE2)
        return false;
    return area.Offset % LENOVO_AREA_PAGE_SIZE == 0 && area.DataOffset >= dataEnd;
}

// Returns false if there is no table with an end, or if the data of an area isn't there
static bool readAreas(const ByteReader & reader, const UINT32 offset, std::vector<LENOVO_AREA> & areas)
{
    UINT64 areaOffset = offset;
    UINT64 dataEnd = 0;
    while (!isFilledWith(reader, areaOffset, sizeof(LENOVO_AREA), ERASED_BYTE)) {
        LENOVO_AREA area;
        if (areas.size() == LENOVO_AREA_MAX_COUNT
            || !reader.read(areaOffset, area)
            || !isArea(area, areas.size(), dataEnd)
            || !reader.fits((UINT64)offset + area.DataOffset, LENOVO_AREA_DATA_SIZE))
            return false;
        dataEnd = (UINT64)area.DataOffset + LENOVO_AREA_DATA_SIZE;
        areas.push_back(area);
        areaOffset += sizeof(area);
    }
    const UINT64 tableSize = (areas.size() + 1) * sizeof(LENOVO_AREA);
    return areas.size() >= 2 && areas[0].DataOffset >= tableSize;
}

// Up to the end of the last area's data
UINT32 lenovoAreaTableSize(RawAreaSearch & search, const UINT32 offset)
{
    std::vector<LENOVO_AREA> areas;
    if (!readAreas(search.reader, offset, areas))
        return 0;
    return areas.back().DataOffset + LENOVO_AREA_DATA_SIZE;
}

static UString areaName(const LENOVO_AREA & area)
{
    return fieldText(reinterpret_cast<const char*>(&area.Name), sizeof(area.Name));
}

USTATUS parseLenovoAreaTable(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                             const UModelIndex & parent)
{
    TreeModel* model = context.model;
    std::vector<LENOVO_AREA> areas;
    if (!readAreas(ByteReader(data), 0, areas))
        return U_INVALID_PARAMETER;

    ItemInfo info;
    info.number("Entry count", areas.size());
    const ItemFixedState fixed = fixedStateInRawArea(model, parent);
    const UModelIndex index =
        model->addItem(localOffset, Types::LenovoAreaTable, 0, UString("Lenovo area table"), UString(),
                       info.toString(), UByteArray(), data, UByteArray(), fixed, parent);
    UINT32 end = 0;
    for (size_t i = 0; i < areas.size(); i++) {
        const LENOVO_AREA & area = areas[i];
        ItemInfo areaInfo;
        areaInfo.hex("Area offset", area.Offset);
        areaInfo.size("Area size", area.PageCount * LENOVO_AREA_PAGE_SIZE);
        areaInfo.hex("Data offset", area.DataOffset);
        areaInfo.hex("Unknown", area.Unknown);
        const UModelIndex entry =
            model->addItem(end, Types::LenovoAreaTableEntry, 0, areaName(area), UString(), areaInfo.toString(),
                           data.mid(end, sizeof(area)), UByteArray(), UByteArray(), fixed, index);
        context.deferFlashOffsetReference(entry, offsetof(LENOVO_AREA, Offset), area.Offset);
        end += sizeof(area);
    }
    for (size_t i = 0; i < areas.size(); i++) {
        const UINT32 dataOffset = areas[i].DataOffset;
        if (end < dataOffset)
            addPadding(model, end, data.mid(end, dataOffset - end), index);
        model->addItem(dataOffset, Types::LenovoArea, 0, areaName(areas[i]) + UString(" data"), UString(),
                       UString(), UByteArray(), data.mid(dataOffset, LENOVO_AREA_DATA_SIZE), UByteArray(), fixed,
                       index);
        end = dataOffset + LENOVO_AREA_DATA_SIZE;
    }
    return U_SUCCESS;
}
