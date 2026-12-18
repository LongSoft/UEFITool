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
#include <string>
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
    const ItemFixedState fixed = fixedStateInRawArea(model, parent);
    UINT32 offset = sizeof(header);
    const UModelIndex index =
        model->addItem(localOffset, Types::CorebootFlashMap, 0, UString("Flash map"), mapText, info.toString(),
                       data.left(offset), data.mid(offset), UByteArray(), fixed, parent);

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
            data.mid(offset, sizeof(COREBOOT_FLASH_MAP_AREA)), UByteArray(), UByteArray(), fixed, index);
        context.deferFlashOffsetReference(area, offsetof(COREBOOT_FLASH_MAP_AREA, Offset), areas[i].Offset);
        offset += sizeof(COREBOOT_FLASH_MAP_AREA);
    }
    return U_SUCCESS;
}
