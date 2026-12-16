/* hp_rom_layout.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of HP's ROM layout table.
 */

#include "hp_rom_layout.h"

#include <cstddef>

#include "../../bytereader.h"
#include "../../iteminfo.h"
#include "../../messagenumbers.h"
#include "../../parsercontext.h"
#include "../../records.h"
#include "../../types.h"
#include "../../utility.h"

// HP ROM layout file
extern const UByteArray HP_ROM_LAYOUT_FILE_GUID // A2C45DA7-D068-48F7-8916-8D0573E7D850
    ("\xA7\x5D\xC4\xA2\x68\xD0\xF7\x48\x89\x16\x8D\x05\x73\xE7\xD8\x50", 16);

bool readHpRomLayout(const UByteArray & data, const UINT32 offset, const UINT32 size,
                     std::vector<HP_ROM_LAYOUT_ENTRY> & entries, bool & terminated)
{
    entries.clear();
    terminated = false;
    const ByteReader reader(data);
    const UByteArray signature(HP_ROM_LAYOUT_SIGNATURE, HP_ROM_LAYOUT_SIGNATURE_SIZE);
    if (size < HP_ROM_LAYOUT_SIGNATURE_SIZE
        || !reader.fits(offset, size)
        || data.mid(offset, HP_ROM_LAYOUT_SIGNATURE_SIZE) != signature)
        return false;
    HP_ROM_LAYOUT_ENTRY entry;
    for (UINT32 at = HP_ROM_LAYOUT_SIGNATURE_SIZE; size - at >= sizeof(entry); at += sizeof(entry)) {
        terminated = isFilledWith(reader, (UINT64)offset + at, sizeof(entry), 0);
        if (terminated || !reader.read((UINT64)offset + at, entry))
            break;
        entries.push_back(entry);
    }
    return true;
}

// The names of the types whose regions hold the same kind of item in every image, after that item
static const struct {
    UINT32 type;
    const char* name;
} HP_ROM_LAYOUT_TYPE_NAMES[] = {
    { HP_ROM_LAYOUT_TYPE_MAIN_VOLUME, "Main volume" },
    { HP_ROM_LAYOUT_TYPE_SIGNATURE_PAGE, "Signature page" },
    { HP_ROM_LAYOUT_TYPE_NVRAM, "NVRAM" },
    { HP_ROM_LAYOUT_TYPE_EC_FIRMWARE, "EC firmware" },
    { HP_ROM_LAYOUT_TYPE_FET, "Firmware entry table" },
    { HP_ROM_LAYOUT_TYPE_PSP_COMBO_DIRECTORY, "PSP combo directory" },
    { HP_ROM_LAYOUT_TYPE_EC_FIRMWARE_2, "EC firmware" },
    { HP_ROM_LAYOUT_TYPE_PCB, "Platform configuration block" },
};

static UString hpRomLayoutTypeName(const UINT32 type)
{
    for (size_t i = 0; i < sizeof(HP_ROM_LAYOUT_TYPE_NAMES) / sizeof(HP_ROM_LAYOUT_TYPE_NAMES[0]); i++) {
        if (HP_ROM_LAYOUT_TYPE_NAMES[i].type == type)
            return UString(HP_ROM_LAYOUT_TYPE_NAMES[i].name);
    }
    return UString();
}

// The addresses are references, added once the image's place in the address space is known
USTATUS parseHpRomLayoutFile(ParserContext & context, const UModelIndex & index)
{
    TreeModel* model = context.model;
    const UByteArray body = model->body(index);
    const UINT32 bodySize = (UINT32)body.size();
    std::vector<HP_ROM_LAYOUT_ENTRY> entries;
    bool terminated = false;
    if (!readHpRomLayout(body, 0, bodySize, entries, terminated))
        return U_INVALID_PARAMETER;

    model->setText(index, UString("HP ROM layout"));
    const UINT8 encoding = context.addressEncoding(index);
    const UINT32 entrySize = sizeof(HP_ROM_LAYOUT_ENTRY);
    const UINT32 entriesEnd = HP_ROM_LAYOUT_SIGNATURE_SIZE + (UINT32)entries.size() * entrySize;
    const UINT32 tableSize = terminated ? entriesEnd + entrySize : entriesEnd;
    ItemInfo info;
    info.number("Entry count", entries.size());
    const UModelIndex table =
        model->addItem(model->headerSize(index), Types::HpRomLayout, 0, UString("HP ROM layout table"), UString(),
                       info.toString(), body.left(HP_ROM_LAYOUT_SIGNATURE_SIZE),
                       body.mid(HP_ROM_LAYOUT_SIGNATURE_SIZE, entriesEnd - HP_ROM_LAYOUT_SIGNATURE_SIZE),
                       body.mid(entriesEnd, tableSize - entriesEnd), Movable, index);
    for (size_t i = 0; i < entries.size(); i++) {
        const HP_ROM_LAYOUT_ENTRY & entry = entries[i];
        const UINT32 offset = HP_ROM_LAYOUT_SIGNATURE_SIZE + (UINT32)i * entrySize;
        const UString typeName = hpRomLayoutTypeName(entry.Type);
        ItemInfo entryInfo;
        if (typeName.isEmpty())
            entryInfo.hex("Type", entry.Type, 2);
        else
            entryInfo.named("Type", entry.Type, typeName, 2);
        entryInfo.hex("Address", entry.Address, 8);
        entryInfo.size("Size", entry.Size);
        entryInfo.hex("Reserved", entry.Reserved, 8);
        const UString name = typeName.isEmpty() ? usprintf("Type %02Xh", entry.Type) : typeName;
        const UModelIndex item =
            model->addItem(offset, Types::HpRomLayoutEntry, 0, name, UString(), entryInfo.toString(),
                           body.mid(offset, entrySize), UByteArray(), UByteArray(), Movable, table);
        context.deferReference(item, offsetof(HP_ROM_LAYOUT_ENTRY, Address), sizeof(entry.Address), entry.Address,
                               encoding);
    }
    if (!terminated) {
        context.msgWarning(HpMessages::RomLayoutWithoutEnd,
                           UString("HP ROM layout table has no zero entry at its end"), table);
    }
    if (tableSize < bodySize)
        addPadding(model, model->headerSize(index) + tableSize, body.mid(tableSize), index);
    return U_SUCCESS;
}
