/* phoenix_cmos_map.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of the map of settings in the CMOS memory.
 */

#include "phoenix_cmos_map.h"

#include <vector>

#include "../../bytereader.h"
#include "../../ffs.h"
#include "../../iteminfo.h"
#include "../../parsercontext.h"
#include "../../types.h"
#include "../../utility.h"

extern const UByteArray PHOENIX_CMOS_MAP_FILE_GUID // C8F23B39-C95C-4318-9233-53FB3AC44592
    ("\x39\x3B\xF2\xC8\x5C\xC9\x18\x43\x92\x33\x53\xFB\x3A\xC4\x45\x92", 16);

struct CmosVariable {
    PHOENIX_CMOS_VARIABLE fields;
    UINT32 offset;
    UINT32 size; // With the name
};

struct CmosMap {
    PHOENIX_CMOS_MAP_HEADER header;
    std::vector<EFI_GUID> guids;
    std::vector<PHOENIX_CMOS_BANK> banks;
    std::vector<CmosVariable> variables;
    UINT32 size;
};

// Reads a table with the number of its entries in front of it, and one byte behind it that separates it from what
// is at the next offset
template <typename Entry>
static bool readTable(const ByteReader & reader, const UINT16 offset, const UINT16 nextOffset,
                      std::vector<Entry> & entries)
{
    UINT16 count = 0;
    const UINT32 entriesOffset = (UINT32)offset + (UINT32)sizeof(count);
    return reader.read(offset, count)
        && reader.readArray(entriesOffset, count, entries)
        && entriesOffset + (UINT64)count * sizeof(Entry) + 1 == nextOffset;
}

// The size of a name and the zero at its end, or 0 without a name or an end
static UINT32 nameSize(const ByteReader & reader, const UINT32 offset)
{
    UINT16 character = 0;
    UINT32 size = 0;
    while (reader.read((UINT64)offset + size, character)) {
        size += (UINT32)sizeof(character);
        if (character == 0)
            return size > sizeof(character) ? size : 0;
    }
    return 0;
}

// Reads the variables, which are the last part of a map, and from their end its size
static bool readVariables(const ByteReader & reader, CmosMap & map)
{
    UINT16 count = 0;
    if (!reader.read(map.header.VariablesOffset, count) || count == 0)
        return false;
    UINT32 offset = (UINT32)map.header.VariablesOffset + (UINT32)sizeof(count);
    for (UINT16 i = 0; i < count; i++) {
        CmosVariable variable;
        variable.offset = offset;
        if (!reader.read(offset, variable.fields) || variable.fields.GuidIndex >= map.guids.size())
            return false;
        const UINT32 size = nameSize(reader, offset + (UINT32)sizeof(variable.fields));
        if (size == 0)
            return false;
        variable.size = (UINT32)sizeof(variable.fields) + size;
        map.variables.push_back(variable);
        offset += variable.size;
    }
    map.size = offset;
    return map.header.Size == offset || map.header.Size == offset - 1;
}

static bool readMap(const ByteReader & reader, CmosMap & map)
{
    PHOENIX_CMOS_MAP_HEADER & header = map.header;
    if (!reader.read(0, header) || header.GuidsOffset < sizeof(header))
        return false;
    if (!readTable(reader, header.GuidsOffset, header.BanksOffset, map.guids)
        || !readTable(reader, header.BanksOffset, header.VariablesOffset, map.banks)
        || map.banks.size() > PHOENIX_CMOS_MAX_BANKS)
        return false;
    return readVariables(reader, map);
}

static UString mapInfo(const CmosMap & map)
{
    ItemInfo info;
    info.size("Size", map.header.Size);
    for (size_t i = 0; i < map.banks.size(); i++) {
        const PHOENIX_CMOS_BANK & bank = map.banks[i];
        const UString label = usprintf("Bank %u", (UINT32)i + 1);
        info.text(label.toLocal8Bit(),
                  usprintf("ports %02Xh and %02Xh, registers %02Xh-%02Xh", bank.IndexPort, bank.DataPort,
                           bank.FirstRegister, bank.LastRegister));
    }
    info.number("Variables", map.variables.size());
    return info.lines();
}

static void addVariable(TreeModel* model, const UByteArray & data, const CmosMap & map,
                        const CmosVariable & variable, const UModelIndex & parent)
{
    const PHOENIX_CMOS_VARIABLE & fields = variable.fields;
    const UByteArray header = data.mid(variable.offset, variable.size);
    const UString name = uFromUcs2(header.constData() + sizeof(fields), header.size() - sizeof(fields));
    const EFI_GUID guid = map.guids[fields.GuidIndex];
    ItemInfo info;
    info.text("Variable name", name);
    info.text("Variable GUID", guidToUString(guid, false));
    info.hex("Bit offset", fields.BitOffset);
    info.number("Bit size", fields.BitSize);
    info.hex("Unknown 1", fields.Unknown1, 2);
    info.hex("Unknown 2", fields.Unknown2, 2);
    model->addItem(variable.offset, Types::PhoenixCmosVariable, 0, guidToUString(guid), name, info.lines(), header,
                   UByteArray(), UByteArray(), Movable, parent);
}

USTATUS parsePhoenixCmosMap(ParserContext & context, const UModelIndex & index)
{
    TreeModel* model = context.model;
    const UByteArray data = model->body(index);
    CmosMap map;
    if (!readMap(ByteReader(data), map))
        return U_INVALID_STORE;

    const UINT32 headerSize = map.variables[0].offset;
    const UINT32 offset = model->headerSize(index);
    const UModelIndex mapIndex = model->addItem(
        offset, Types::PhoenixCmosMap, 0, UString("Phoenix CMOS map"), UString(), mapInfo(map),
        data.left(headerSize), data.mid(headerSize, map.size - headerSize), UByteArray(), Movable, index);
    for (size_t i = 0; i < map.variables.size(); i++)
        addVariable(model, data, map, map.variables[i], mapIndex);

    const UByteArray rest = data.mid(map.size);
    if (rest.isEmpty())
        return U_SUCCESS;
    if ((size_t)rest.size() < sizeof(UINT32) && isUniformByte(rest, 0))
        model->setAlignmentBytes(mapIndex, rest);
    else
        addPadding(model, offset + map.size, rest, index);
    return U_SUCCESS;
}
