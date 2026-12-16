/* lenovo_flash_map.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of Lenovo's flash map, called through the table of formats.
 */

#include "lenovo_flash_map.h"

#include <cstddef>
#include <vector>

#include "../../bytereader.h"
#include "../../iteminfo.h"
#include "../../parsercontext.h"
#include "../../types.h"
#include "../../utility.h"
#include "../formats.h"

static bool isEndOfRanges(const LENOVO_FLASH_RANGE & range)
{
    return range.Offset == UINT32_MAX && range.Size == UINT32_MAX;
}

// Returns false if there is no map, or if the rest of the block isn't blank
static bool readRanges(const ByteReader & reader, const UINT32 offset, std::vector<LENOVO_FLASH_RANGE> & ranges)
{
    const UINT64 maxCount = (LENOVO_FLASH_MAP_SIZE - sizeof(LENOVO_FLASH_MAP_HEADER)) / sizeof(LENOVO_FLASH_RANGE);
    LENOVO_FLASH_MAP_HEADER header;
    if (!reader.read(offset, header)
        || header.Signature2 != LENOVO_FLASH_MAP_SIGNATURE2
        || !reader.readArray((UINT64)offset + sizeof(header), maxCount, ranges))
        return false;
    size_t count = 0;
    while (count < ranges.size() && !isEndOfRanges(ranges[count]))
        count++;
    if (count == 0 || count == ranges.size())
        return false;
    for (size_t i = count; i < ranges.size(); i++) {
        if (!isEndOfRanges(ranges[i]))
            return false;
    }
    ranges.resize(count);
    return true;
}

UINT32 lenovoFlashMapSize(RawAreaSearch & search, const UINT32 offset)
{
    std::vector<LENOVO_FLASH_RANGE> ranges;
    return readRanges(search.reader, offset, ranges) ? LENOVO_FLASH_MAP_SIZE : 0;
}

USTATUS parseLenovoFlashMap(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                            const UModelIndex & parent)
{
    TreeModel* model = context.model;
    std::vector<LENOVO_FLASH_RANGE> ranges;
    if (!readRanges(ByteReader(data), 0, ranges))
        return U_INVALID_PARAMETER;

    ItemInfo info;
    info.number("Entry count", ranges.size());
    const ItemFixedState fixed = fixedStateInRawArea(model, parent);
    UINT32 offset = sizeof(LENOVO_FLASH_MAP_HEADER);
    const UModelIndex index =
        model->addItem(localOffset, Types::LenovoFlashMap, 0, UString("Lenovo flash map"), UString(),
                       info.toString(), data.left(offset), data.mid(offset), UByteArray(), fixed, parent);
    for (size_t i = 0; i < ranges.size(); i++) {
        ItemInfo rangeInfo;
        rangeInfo.hex("Range offset", ranges[i].Offset);
        rangeInfo.size("Range size", ranges[i].Size);
        const UModelIndex entry = model->addItem(
            offset, Types::LenovoFlashMapEntry, 0, UString("Flash range"), UString(), rangeInfo.toString(),
            data.mid(offset, sizeof(LENOVO_FLASH_RANGE)), UByteArray(), UByteArray(), fixed, index);
        context.deferFlashOffsetReference(entry, offsetof(LENOVO_FLASH_RANGE, Offset), ranges[i].Offset);
        offset += sizeof(LENOVO_FLASH_RANGE);
    }
    addPadding(model, offset, data.mid(offset), index);
    return U_SUCCESS;
}
