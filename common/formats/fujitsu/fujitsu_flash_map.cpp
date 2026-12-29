/* fujitsu_flash_map.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Fujitsu's map of the flash.
 */

#include "fujitsu_flash_map.h"

#include <algorithm>
#include <cstddef>
#include <vector>

#include "../../bytereader.h"
#include "../../iteminfo.h"
#include "../../records.h"
#include "../../types.h"
#include "../../utility.h"

extern const UByteArray FUJITSU_FLASH_MAP_FILE_GUID // C4B3721B-0EC4-4BF4-8912-3CF4BE59C27A
    ("\x1B\x72\xB3\xC4\xC4\x0E\xF4\x4B\x89\x12\x3C\xF4\xBE\x59\xC2\x7A", 16);

static const UINT32 FLASH_PAGE_SIZE = 0x1000;

static bool isInFrontOf(const FUJITSU_FLASH_RANGE & left, const FUJITSU_FLASH_RANGE & right)
{
    return left.Offset < right.Offset;
}

// Ranges are whole pages and never share one
static bool areRanges(std::vector<FUJITSU_FLASH_RANGE> ranges)
{
    std::sort(ranges.begin(), ranges.end(), isInFrontOf);
    UINT64 end = 0;
    for (size_t i = 0; i < ranges.size(); i++) {
        const FUJITSU_FLASH_RANGE & range = ranges[i];
        if (range.Size == 0 || range.Offset % FLASH_PAGE_SIZE != 0 || range.Size % FLASH_PAGE_SIZE != 0)
            return false;
        if (range.Offset < end)
            return false;
        end = (UINT64)range.Offset + range.Size;
    }
    return !ranges.empty();
}

static bool readMap(const ByteReader & reader, UINT32 & version, std::vector<FUJITSU_FLASH_RANGE> & ranges)
{
    LE_UINT32 stored = 0;
    if (!reader.read(0, stored) || (reader.size() - sizeof(stored)) % sizeof(FUJITSU_FLASH_RANGE) != 0)
        return false;
    version = stored;
    const bool isKnown = version == FUJITSU_FLASH_MAP_VERSION3 || version == FUJITSU_FLASH_MAP_VERSION4;
    const UINT64 count = (reader.size() - sizeof(stored)) / sizeof(FUJITSU_FLASH_RANGE);
    return isKnown && reader.readArray(sizeof(stored), count, ranges) && areRanges(ranges);
}

// Only an image of the whole flash has all ranges. In any other one it isn't known where the flash would start
static void addReference(ParserContext & context, const UModelIndex & entry, const UINT32 offset)
{
    const UINT32 field = offsetof(FUJITSU_FLASH_RANGE, Offset);
    const UModelIndex image = context.model->findParentOfType(entry, Types::Image);
    const UINT8 subtype = context.model->subtype(image);
    if (subtype == Subtypes::IntelImage)
        context.deferReference(entry, field, sizeof(offset), offset, ReferenceEncodings::FlashOffset);
    else if (subtype == Subtypes::AmdImage)
        context.deferFlashOffsetReference(entry, field, offset);
}

USTATUS parseFujitsuFlashMap(ParserContext & context, const UModelIndex & index)
{
    TreeModel* model = context.model;
    const UByteArray data = model->body(index);
    UINT32 version = 0;
    std::vector<FUJITSU_FLASH_RANGE> ranges;
    if (!readMap(ByteReader(data), version, ranges))
        return U_INVALID_PARAMETER;

    const UINT32 headerSize = sizeof(version);
    ItemInfo info;
    info.number("Version", version);
    info.number("Entry count", ranges.size());
    const UModelIndex map = model->addItem(
        model->headerSize(index), Types::FujitsuFlashMap, 0, UString("Fujitsu flash map"), UString(), info.lines(),
        data.left((int)headerSize), data.mid((int)headerSize), UByteArray(), index);
    if (!context.hasRoomForItems(ranges.size(), map))
        return U_SUCCESS;
    for (size_t i = 0; i < ranges.size(); i++) {
        const UINT32 offset = headerSize + (UINT32)(i * sizeof(FUJITSU_FLASH_RANGE));
        ItemInfo rangeInfo;
        rangeInfo.hex("Range offset", ranges[i].Offset);
        rangeInfo.size("Range size", ranges[i].Size);
        rangeInfo.hex("Flags", ranges[i].Flags);
        const UModelIndex entry = model->addItem(
            offset, Types::FujitsuFlashMapEntry, 0, UString("Flash range"), UString(), rangeInfo.lines(),
            data.mid((int)offset, (int)sizeof(FUJITSU_FLASH_RANGE)), UByteArray(), UByteArray(), map);
        addReference(context, entry, ranges[i].Offset);
    }
    return U_SUCCESS;
}
