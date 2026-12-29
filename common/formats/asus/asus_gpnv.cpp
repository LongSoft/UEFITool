/* asus_gpnv.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of ASUS's GPNV stores, called through the table of formats.
 */

#include "asus_gpnv.h"

#include <vector>

#include "../../bytereader.h"
#include "../../iteminfo.h"
#include "../../parsercontext.h"
#include "../../types.h"
#include "../../utility.h"
#include "../formats.h"

// Other firmware has blocks with the same signature, but no name where this one has it
static bool isName(const char* name)
{
    UINT32 letters = 0;
    while (letters < ASUS_GPNV_NAME_LETTERS && name[letters] > ' ' && name[letters] <= '~')
        letters++;
    for (UINT32 i = letters; i <= ASUS_GPNV_NAME_LETTERS; i++) {
        if (name[i] != 0)
            return false;
    }
    return letters > 0;
}

static bool readBlock(const ByteReader & reader, const UINT64 offset, ASUS_GPNV_BLOCK_HEADER & block)
{
    if (!reader.read(offset, block) || block.Signature != ASUS_GPNV_SIGNATURE)
        return false;
    return block.State <= GpnvStates::Current
        && block.Size >= sizeof(block)
        && reader.fits(offset, block.Size)
        && isName(block.Name);
}

UINT32 asusGpnvSize(RawAreaSearch & search, const UINT32 offset)
{
    UINT64 end = offset;
    ASUS_GPNV_BLOCK_HEADER block;
    while (readBlock(search.reader, end, block))
        end += block.Size;
    return (UINT32)(end - offset);
}

// What is in the blocks belongs to one machine and its owner, so only their names and states are shown
USTATUS parseAsusGpnv(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                      const UModelIndex & parent)
{
    const ByteReader reader(data);
    std::vector<UINT32> offsets;
    std::vector<UString> currentNames;
    UINT32 offset = 0;
    ASUS_GPNV_BLOCK_HEADER block = { };
    while (readBlock(reader, offset, block)) {
        offsets.push_back(offset);
        if (block.State == GpnvStates::Current)
            currentNames.push_back(UString(block.Name));
        offset += block.Size;
    }
    if (offsets.empty())
        return U_INVALID_STORE;

    TreeModel* model = context.model;
    ItemInfo info;
    info.number("Blocks", offsets.size());
    if (!currentNames.empty())
        info.names("Current blocks", currentNames);
    const UModelIndex index = model->addItem(localOffset, Types::GpnvStore, 0, UString("GPNV store"), UString(),
                                             info.lines(), UByteArray(), data, UByteArray(), parent);
    context.addPin(index, PinReasons::WrittenAtRunTime);

    if (!context.hasRoomForItems(offsets.size(), index))
        return U_SUCCESS;
    for (size_t i = 0; i < offsets.size(); i++) {
        (void)reader.read(offsets[i], block);
        const bool isCurrent = block.State == GpnvStates::Current;
        const char* const stateName = isCurrent ? "Current" : "Old";
        const UString state(stateName);
        ItemInfo blockInfo;
        blockInfo.text("State", state);
        const UByteArray bytes = data.mid(offsets[i], block.Size);
        model->addItem(offsets[i], Types::GpnvBlock, 0, UString(block.Name), state, blockInfo.lines(),
                       bytes.left(sizeof(block)), bytes.mid(sizeof(block)), UByteArray(), index);
    }
    return U_SUCCESS;
}
