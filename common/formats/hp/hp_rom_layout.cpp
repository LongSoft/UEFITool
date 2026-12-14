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

// The addresses in an AMD image are those the PSP reads the flash at, as in its directories
static UINT8 addressEncoding(const TreeModel* model, const UModelIndex & index)
{
    for (UModelIndex parent = model->parent(index); parent.isValid(); parent = model->parent(parent)) {
        if (model->type(parent) == Types::Image && model->subtype(parent) == Subtypes::AmdImage)
            return ReferenceEncodings::AmdPhysicalAddress;
    }
    return ReferenceEncodings::PhysicalAddress;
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
    const UINT8 encoding = addressEncoding(model, index);
    const UINT32 entrySize = sizeof(HP_ROM_LAYOUT_ENTRY);
    const UINT32 entriesEnd = HP_ROM_LAYOUT_SIGNATURE_SIZE + (UINT32)entries.size() * entrySize;
    const UINT32 tableSize = terminated ? entriesEnd + entrySize : entriesEnd;
    ItemInfo info;
    info.number("Entry count", entries.size());
    const UModelIndex table = model->addItem(
        model->headerSize(index), Types::DirectoryTable, Subtypes::HpRomLayout, UString("HP ROM layout table"),
        UString(), info.toString(), body.left(HP_ROM_LAYOUT_SIGNATURE_SIZE),
        body.mid(HP_ROM_LAYOUT_SIGNATURE_SIZE, entriesEnd - HP_ROM_LAYOUT_SIGNATURE_SIZE),
        body.mid(entriesEnd, tableSize - entriesEnd), Movable, index);
    for (size_t i = 0; i < entries.size(); i++) {
        const HP_ROM_LAYOUT_ENTRY & entry = entries[i];
        const UINT32 offset = HP_ROM_LAYOUT_SIGNATURE_SIZE + (UINT32)i * entrySize;
        ItemInfo entryInfo;
        entryInfo.hex("Type", entry.Type, 2);
        entryInfo.hex("Address", entry.Address, 8);
        entryInfo.size("Size", entry.Size);
        entryInfo.hex("Reserved", entry.Reserved, 8);
        const UModelIndex item =
            model->addItem(offset, Types::DirectoryTableEntry, Subtypes::HpRomLayout,
                           usprintf("Type %02Xh", entry.Type), UString(), entryInfo.toString(),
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
