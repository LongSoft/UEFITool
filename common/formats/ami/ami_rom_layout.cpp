/* ami_rom_layout.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of AMI's ROM layout, called through the table of formats.
 */

#include "ami_rom_layout.h"

#include <cstring>
#include <vector>

#include "../../bytereader.h"
#include "../../ffs.h"
#include "../../guiddatabase.h"
#include "../../iteminfo.h"
#include "../../parsercontext.h"
#include "../../types.h"
#include "../../utility.h"
#include "../formats.h"

extern const UByteArray AMI_ROM_LAYOUT_SECTION_GUID // 88A15A4F-977D-4682-B17C-DA1F316C1F32
    ("\x4F\x5A\xA1\x88\x7D\x97\x82\x46\xB1\x7C\xDA\x1F\x31\x6C\x1F\x32", 16);

UINT32 amiRomLayoutSize(RawAreaSearch & search, const UINT32 offset)
{
    AMI_ROM_LAYOUT_HEADER header;
    if (!search.reader.read(offset, header)
        || header.Version != AMI_ROM_LAYOUT_VERSION
        || header.EntrySize != sizeof(AMI_ROM_LAYOUT_ENTRY))
        return 0;
    const UINT64 size = sizeof(header) + (UINT64)header.EntryCount * sizeof(AMI_ROM_LAYOUT_ENTRY);
    return search.reader.fits(offset, size) ? (UINT32)size : 0;
}

static UString areaTypeName(const UINT32 type)
{
    switch (type) {
        case AMI_ROM_AREA_VOLUME: return UString("volume");
        case AMI_ROM_AREA_DATA:   return UString("data");
    }
    return UString();
}

static UINT8 areaSubtype(const UINT32 type)
{
    switch (type) {
        case AMI_ROM_AREA_VOLUME: return Subtypes::VolumeAmiRomArea;
        case AMI_ROM_AREA_DATA:   return Subtypes::DataAmiRomArea;
    }
    return Subtypes::UnknownAmiRomArea;
}

static void addAreaFields(const AMI_ROM_AREA & area, ItemInfo & info)
{
    info.hex("Address", area.Address);
    info.hex("Area offset", area.Offset);
    info.size("Area size", area.Size);
    info.named("Type", area.Type, areaTypeName(area.Type));
    info.hex("Attributes", area.Attributes, 8);
}

static UString areaName(const AMI_ROM_LAYOUT_ENTRY & area)
{
    const EFI_GUID unnamed = { };
    if (memcmp(&area.Guid, &unnamed, sizeof(unnamed)) == 0)
        return UString("Unnamed area");
    return guidToUString(area.Guid);
}

USTATUS parseAmiRomLayout(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                          const UModelIndex & parent)
{
    TreeModel* model = context.model;
    const ByteReader reader(data);
    AMI_ROM_LAYOUT_HEADER header;
    std::vector<AMI_ROM_LAYOUT_ENTRY> areas;
    if (!reader.read(0, header) || !reader.readArray(sizeof(header), header.EntryCount, areas))
        return U_INVALID_PARAMETER;

    ItemInfo info;
    info.number("Version", header.Version);
    info.size("Entry size", header.EntrySize);
    info.number("Entry count", header.EntryCount);
    const ItemFixedState fixed = fixedStateInRawArea(model, parent);
    UINT32 offset = sizeof(header);
    const UModelIndex index =
        model->addItem(localOffset, Types::AmiRomLayout, 0, UString("AMI ROM layout"), UString(), info.toString(),
                       data.left(offset), data.mid(offset), UByteArray(), fixed, parent);
    for (size_t i = 0; i < areas.size(); i++) {
        const AMI_ROM_LAYOUT_ENTRY & area = areas[i];
        ItemInfo areaInfo;
        areaInfo.text("GUID", guidToUString(area.Guid, false));
        addAreaFields(area.Area, areaInfo);
        model->addItem(offset, Types::AmiRomLayoutEntry, areaSubtype(area.Area.Type), areaName(area), UString(),
                       areaInfo.toString(), data.mid(offset, sizeof(area)), UByteArray(), UByteArray(), fixed,
                       index);
        offset += sizeof(area);
    }
    return U_SUCCESS;
}

// Reads the areas up to the one of zeros at the end
static bool readOlderAreas(const ByteReader & reader, std::vector<AMI_ROM_AREA> & areas)
{
    AMI_ROM_AREA area;
    for (UINT32 offset = 0; reader.read(offset, area); offset += (UINT32)sizeof(area)) {
        if (isFilledWith(reader, offset, sizeof(area), 0))
            return !areas.empty();
        if (area.Type != AMI_ROM_AREA_VOLUME && area.Type != AMI_ROM_AREA_DATA)
            return false;
        areas.push_back(area);
    }
    return false;
}

USTATUS parseAmiOlderRomLayout(ParserContext & context, const UModelIndex & index)
{
    TreeModel* model = context.model;
    const UByteArray data = model->body(index);
    std::vector<AMI_ROM_AREA> areas;
    if (!readOlderAreas(ByteReader(data), areas))
        return U_INVALID_STORE;

    ItemInfo info;
    info.number("Entry count", areas.size());
    const UINT32 areaSize = (UINT32)sizeof(AMI_ROM_AREA);
    const UINT32 areasSize = (UINT32)areas.size() * areaSize;
    const UINT32 offset = model->headerSize(index);
    const UModelIndex layoutIndex =
        model->addItem(offset, Types::AmiRomLayout, 0, UString("AMI ROM layout"), UString(), info.lines(),
                       UByteArray(), data.left(areasSize), data.mid(areasSize, areaSize), Movable, index);
    for (size_t i = 0; i < areas.size(); i++) {
        const UINT32 areaOffset = (UINT32)i * areaSize;
        ItemInfo areaInfo;
        addAreaFields(areas[i], areaInfo);
        model->addItem(areaOffset, Types::AmiRomLayoutEntry, areaSubtype(areas[i].Type), UString("Unnamed area"),
                       UString(), areaInfo.lines(), data.mid(areaOffset, areaSize), UByteArray(), UByteArray(),
                       Movable, layoutIndex);
    }
    // The free space after the table moves with it: a padding of the raw area would fix the section, which can be
    // in compressed data
    const UINT32 layoutSize = areasSize + areaSize;
    if ((UINT32)data.size() > layoutSize) {
        const UByteArray rest = data.mid(layoutSize);
        model->addItem(offset + layoutSize, Types::Padding, getPaddingType(rest), UString("Padding"), UString(),
                       UString(), UByteArray(), rest, UByteArray(), Movable, index);
    }
    return U_SUCCESS;
}
