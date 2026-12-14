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
#include "../../guiddatabase.h"
#include "../../iteminfo.h"
#include "../../parsercontext.h"
#include "../../types.h"
#include "../../utility.h"
#include "../formats.h"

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
    const UModelIndex index = model->addItem(localOffset, Types::DirectoryTable, Subtypes::AmiRomLayout,
                                             UString("AMI ROM layout"), UString(), info.toString(),
                                             data.left(offset), data.mid(offset), UByteArray(), fixed, parent);
    for (size_t i = 0; i < areas.size(); i++) {
        const AMI_ROM_LAYOUT_ENTRY & area = areas[i];
        ItemInfo areaInfo;
        areaInfo.text("GUID", guidToUString(area.Guid, false));
        areaInfo.hex("Address", area.Address);
        areaInfo.hex("Area offset", area.Offset);
        areaInfo.size("Area size", area.Size);
        areaInfo.named("Type", area.Type, areaTypeName(area.Type));
        areaInfo.hex("Attributes", area.Attributes, 8);
        model->addItem(offset, Types::DirectoryTableEntry, Subtypes::AmiRomLayout, areaName(area), UString(),
                       areaInfo.toString(), data.mid(offset, sizeof(area)), UByteArray(), UByteArray(), fixed,
                       index);
        offset += sizeof(area);
    }
    return U_SUCCESS;
}
