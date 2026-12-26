/* microsoft_region_list.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 List of flash regions in update capsules for Surface devices.
 */

#include "microsoft_region_list.h"

#include <cstddef>
#include <vector>

#include "../../bytereader.h"
#include "../../iteminfo.h"
#include "../../parsercontext.h"
#include "../../records.h"
#include "../../types.h"
#include "../../utility.h"
#include "../formats.h"

struct Region {
    UString name;
    UINT32 offset;
    UINT32 size;
    UINT64 start;       // From the start of the list
    UINT32 offsetField; // Where the entry has the offset
    UINT8 encoding;     // Where it counts from
};

struct RegionList {
    SURFACE_REGION_LIST_HEADER header;
    UINT32 entrySize;
    std::vector<Region> regions;
};

// Version 1 has no count of its entries, so its size tells how many there are
static bool readHeader(const ByteReader & reader, const UINT32 offset, RegionList & list, size_t & count)
{
    if (!reader.read(offset, list.header)
        || list.header.Signature != SURFACE_REGION_LIST_SIGNATURE
        || list.header.ListSize <= sizeof(list.header))
        return false;

    const size_t entriesSize = list.header.ListSize - sizeof(list.header);
    switch (list.header.Version) {
        case SURFACE_REGION_LIST_VERSION1:
            list.entrySize = sizeof(SURFACE_REGION);
            count = entriesSize / list.entrySize;
            break;
        case SURFACE_REGION_LIST_VERSION2:
            list.entrySize = sizeof(SURFACE_NAMED_REGION);
            count = list.header.EntryCount;
            break;
        default: return false;
    }
    return count <= SURFACE_REGION_MAX_COUNT && count * list.entrySize == entriesSize;
}

static bool readRegion(const ByteReader & reader, const UINT64 offset, const RegionList & list, Region & region)
{
    if (list.header.Version == SURFACE_REGION_LIST_VERSION1) {
        SURFACE_REGION entry;
        if (!reader.read(offset, entry))
            return false;
        region.name = UString("Region");
        region.offset = entry.Offset;
        region.size = entry.Size;
        region.start = (UINT64)list.header.ListSize + entry.Offset;
        region.offsetField = offsetof(SURFACE_REGION, Offset);
        region.encoding = ReferenceEncodings::ListEndOffset;
        return true;
    }
    SURFACE_NAMED_REGION entry;
    if (!reader.read(offset, entry))
        return false;
    region.name = fieldText(entry.Name, sizeof(entry.Name));
    region.offset = entry.Offset;
    region.size = entry.Size;
    region.start = entry.Offset;
    region.offsetField = offsetof(SURFACE_NAMED_REGION, Offset);
    region.encoding = ReferenceEncodings::ListOffset;
    return true;
}

// The first region starts where the list ends
static bool readRegionList(const ByteReader & reader, const UINT32 offset, RegionList & list)
{
    size_t count = 0;
    if (!readHeader(reader, offset, list, count))
        return false;
    for (size_t i = 0; i < count; i++) {
        Region region;
        if (!readRegion(reader, (UINT64)offset + sizeof(list.header) + i * list.entrySize, list, region))
            return false;
        list.regions.push_back(region);
    }
    return list.regions[0].start == list.header.ListSize;
}

UINT32 surfaceRegionListSize(RawAreaSearch & search, const UINT32 offset)
{
    RegionList list;
    return readRegionList(search.reader, offset, list) ? list.header.ListSize : 0;
}

USTATUS parseSurfaceRegionList(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                               const UModelIndex & parent)
{
    TreeModel* model = context.model;
    RegionList list;
    if (!readRegionList(ByteReader(data), 0, list))
        return U_INVALID_PARAMETER;

    ItemInfo info;
    info.number("Version", list.header.Version);
    info.number("Entry count", list.regions.size());
    const UINT32 headerSize = sizeof(list.header);
    const UModelIndex index =
        model->addItem(localOffset, Types::SurfaceRegionList, 0, UString("Surface region list"), UString(),
                       info.toString(), data.left(headerSize), data.mid(headerSize), UByteArray(), parent);
    for (size_t i = 0; i < list.regions.size(); i++) {
        const Region & region = list.regions[i];
        const UINT32 entryOffset = headerSize + (UINT32)i * list.entrySize;
        ItemInfo regionInfo;
        regionInfo.hex("Region offset", region.offset);
        regionInfo.size("Region size", region.size);
        regionInfo.hex("Region base", model->base(index) + region.start);
        const UModelIndex entry = model->addItem(
            entryOffset, Types::SurfaceRegionListEntry, 0, region.name, UString(), regionInfo.toString(),
            data.mid(entryOffset, list.entrySize), UByteArray(), UByteArray(), index);
        context.deferReference(entry, region.offsetField, sizeof(region.offset), region.offset, region.encoding);
    }
    return U_SUCCESS;
}
