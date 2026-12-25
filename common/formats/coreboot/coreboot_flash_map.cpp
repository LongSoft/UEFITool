/* coreboot_flash_map.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of flash maps, called through the table of formats.
 */

#include "coreboot_flash_map.h"

#include <cstddef>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "../../bytereader.h"
#include "../../iteminfo.h"
#include "../../parsercontext.h"
#include "../../types.h"
#include "../../utility.h"
#include "../formats.h"

// The name up to its zero, or an empty string if it isn't printable or has no end
static std::string mapName(const CHAR8 (&field)[32])
{
    std::string name;
    for (size_t i = 0; i < sizeof(field) && field[i] != 0; i++) {
        if (field[i] <= ' ' || field[i] > '~')
            return std::string();
        name += field[i];
    }
    return name.size() < sizeof(field) ? name : std::string();
}

// Code that looks for the map holds its signature too, so the fields behind it have to make sense
static bool readMap(const ByteReader & reader, const UINT32 offset, COREBOOT_FLASH_MAP_HEADER & header,
                    std::vector<COREBOOT_FLASH_MAP_AREA> & areas)
{
    if (!reader.read(offset, header)
        || header.Signature2 != COREBOOT_FLASH_MAP_SIGNATURE2
        || header.MajorVersion != COREBOOT_FLASH_MAP_VERSION)
        return false;
    if (header.AreaCount == 0
        || header.AreaCount > COREBOOT_FLASH_MAP_MAX_AREAS
        || mapName(header.Name).empty()
        || !reader.readArray((UINT64)offset + sizeof(header), header.AreaCount, areas))
        return false;
    for (size_t i = 0; i < areas.size(); i++) {
        if ((UINT64)areas[i].Offset + areas[i].Size > header.FlashSize || mapName(areas[i].Name).empty())
            return false;
    }
    return true;
}

UINT32 corebootFlashMapSize(RawAreaSearch & search, const UINT32 offset)
{
    COREBOOT_FLASH_MAP_HEADER header;
    std::vector<COREBOOT_FLASH_MAP_AREA> areas;
    if (!readMap(search.reader, offset, header, areas))
        return 0;
    return (UINT32)(sizeof(header) + areas.size() * sizeof(COREBOOT_FLASH_MAP_AREA));
}

USTATUS parseCorebootFlashMap(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                              const UModelIndex & parent)
{
    TreeModel* model = context.model;
    COREBOOT_FLASH_MAP_HEADER header;
    std::vector<COREBOOT_FLASH_MAP_AREA> areas;
    if (!readMap(ByteReader(data), 0, header, areas))
        return U_INVALID_PARAMETER;

    const UString mapText(mapName(header.Name).c_str());
    ItemInfo info;
    info.text("Map name", mapText);
    info.text("Version", usprintf("%u.%u", header.MajorVersion, header.MinorVersion));
    info.hex("Flash address", header.BaseAddress, 8);
    info.size("Flash size", header.FlashSize);
    info.number("Area count", areas.size());
    UINT32 offset = sizeof(header);
    const UModelIndex index =
        model->addItem(localOffset, Types::CorebootFlashMap, 0, UString("Flash map"), mapText, info.toString(),
                       data.left(offset), data.mid(offset), UByteArray(), parent);

    std::vector<const char*> flagNames;
    flagNames.push_back("static");
    flagNames.push_back("compressed");
    flagNames.push_back("read-only");
    flagNames.push_back("preserve");
    for (size_t i = 0; i < areas.size(); i++) {
        const UString areaText(mapName(areas[i].Name).c_str());
        ItemInfo areaInfo;
        areaInfo.text("Area name", areaText);
        areaInfo.hex("Area offset", areas[i].Offset);
        areaInfo.size("Area size", areas[i].Size);
        areaInfo.bits("Flags", areas[i].Flags, flagNames, 4);
        const UModelIndex area = model->addItem(
            offset, Types::CorebootFlashMapArea, 0, UString("Flash area"), areaText, areaInfo.toString(),
            data.mid(offset, sizeof(COREBOOT_FLASH_MAP_AREA)), UByteArray(), UByteArray(), index);
        context.deferFlashOffsetReference(area, offsetof(COREBOOT_FLASH_MAP_AREA, Offset), areas[i].Offset);
        offset += sizeof(COREBOOT_FLASH_MAP_AREA);
    }
    return U_SUCCESS;
}

// The map has an area for itself, which tells where in the image its flash starts. The image can have other data
// in front of the flash, but has to hold all of it
static void placeAreas(const UINT32 map, const UINT32 mapOffset, const UINT64 imageSize,
                       const COREBOOT_FLASH_MAP_HEADER & header,
                       const std::vector<COREBOOT_FLASH_MAP_AREA> & areas, std::vector<FlashMapArea> & placed)
{
    for (size_t own = 0; own < areas.size(); own++) {
        if (mapName(areas[own].Name) != "FMAP")
            continue;
        if (areas[own].Offset > mapOffset)
            return;
        const UINT64 start = (UINT64)mapOffset - areas[own].Offset;
        if (start + header.FlashSize > imageSize)
            return;
        for (size_t i = 0; i < areas.size(); i++) {
            const FlashMapArea area = { map, start + areas[i].Offset, start + areas[i].Offset + areas[i].Size,
                                        UString(mapName(areas[i].Name).c_str()) };
            placed.push_back(area);
        }
        return;
    }
}

// The smallest area at the offset. Of two with the same place, the map has the inner one behind the other
static const FlashMapArea* innermostArea(const std::vector<FlashMapArea> & areas, const UINT64 offset)
{
    const FlashMapArea* found = NULL;
    for (size_t i = 0; i < areas.size(); i++) {
        if (offset < areas[i].start || offset >= areas[i].end)
            continue;
        if (found == NULL || areas[i].end - areas[i].start <= found->end - found->start)
            found = &areas[i];
    }
    return found;
}

UINT64 corebootFlashAreaEnd(const std::vector<FlashMapArea> & areas, const UINT64 offset)
{
    const FlashMapArea* const area = innermostArea(areas, offset);
    return area == NULL ? UINT64_MAX : area->end;
}

namespace {

struct FoundMap {
    UINT32 offset;
    COREBOOT_FLASH_MAP_HEADER header;
    std::vector<COREBOOT_FLASH_MAP_AREA> areas;
};

}

static std::vector<FoundMap> findMaps(const UByteArray & image)
{
    const ByteReader reader(image);
    const LE_UINT32 words[] = { COREBOOT_FLASH_MAP_SIGNATURE, COREBOOT_FLASH_MAP_SIGNATURE2 };
    const UByteArray signature(reinterpret_cast<const char*>(words), sizeof(words));
    std::vector<FoundMap> maps;
    for (int offset = (int)image.indexOf(signature); offset >= 0 && maps.size() < COREBOOT_FLASH_MAP_MAX_MAPS;
         offset = (int)image.indexOf(signature, offset + (int)signature.size())) {
        FoundMap map;
        map.offset = (UINT32)offset;
        if (readMap(reader, map.offset, map.header, map.areas))
            maps.push_back(map);
    }
    return maps;
}

std::vector<FlashMapArea> corebootFlashAreas(const UByteArray & image)
{
    const std::vector<FoundMap> maps = findMaps(image);
    std::vector<FlashMapArea> areas;
    for (size_t i = 0; i < maps.size(); i++)
        placeAreas((UINT32)i + 1, maps[i].offset, (UINT64)image.size(), maps[i].header, maps[i].areas, areas);
    return areas;
}

ByteRanges corebootFlashMaps(const UByteArray & image)
{
    const std::vector<FoundMap> maps = findMaps(image);
    ByteRanges ranges;
    for (size_t i = 0; i < maps.size(); i++) {
        const UINT64 size =
            sizeof(COREBOOT_FLASH_MAP_HEADER) + maps[i].areas.size() * sizeof(COREBOOT_FLASH_MAP_AREA);
        ranges.push_back(std::make_pair((UINT64)maps[i].offset, maps[i].offset + size));
    }
    return ranges;
}

void findCorebootFlashAreas(ParserContext & context)
{
    if (!context.nonPiParsing)
        return;
    context.flashMapAreas = corebootFlashAreas(context.openedImage);
    const std::vector<FlashMapArea> & areas = context.flashMapAreas;
    std::set<UINT64> borders;
    for (size_t i = 0; i < areas.size(); i++) {
        borders.insert(areas[i].start);
        borders.insert(areas[i].end);
    }
    const FlashMapArea* previous = NULL;
    for (std::set<UINT64>::const_iterator i = borders.begin(); i != borders.end(); ++i) {
        const FlashMapArea* const area = innermostArea(areas, *i);
        if (area != previous)
            context.flashAreas[(UINT32)*i] = area == NULL ? UString() : area->name;
        previous = area;
    }
}
