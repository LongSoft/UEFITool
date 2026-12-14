/* insyde_blocks.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of Insyde's blocks, called through the table of formats.
 */

#include "insyde_blocks.h"

#include <cstddef>

#include "../../bytereader.h"
#include "../../guiddatabase.h"
#include "../../iteminfo.h"
#include "../../parsercontext.h"
#include "../../types.h"
#include "../../utility.h"
#include "../formats.h"

struct InsydeBlock {
    UINT32 signature;
    const char* name;
    UINT32 size;
    UINT32 zerosOffset;
    UINT32 zerosSize;
};

static const InsydeBlock* insydeBlock(const ByteReader & reader, const UINT32 offset)
{
    static const InsydeBlock blocks[] = {
        { INSYDE_HS2_SIGNATURE, "Insyde $HS2 block", INSYDE_HS2_SIZE, offsetof(INSYDE_HS2_HEADER, Zeros),
          sizeof(INSYDE_HS2_HEADER::Zeros) },
        { INSYDE_HCS_SIGNATURE, "Insyde $HCS block", INSYDE_HCS_SIZE, offsetof(INSYDE_HCS_BLOCK, Zeros),
          sizeof(INSYDE_HCS_BLOCK::Zeros) },
        { INSYDE_HSS_SIGNATURE, "Insyde $HSS block", INSYDE_HSS_SIZE, offsetof(INSYDE_HSS_HEADER, Zeros),
          sizeof(INSYDE_HSS_HEADER::Zeros) },
    };
    UINT32 signature = 0;
    if (!reader.read(offset, signature))
        return NULL;
    for (size_t i = 0; i < sizeof(blocks) / sizeof(blocks[0]); i++) {
        if (blocks[i].signature == signature)
            return &blocks[i];
    }
    return NULL;
}

UINT32 insydeBlockSize(RawAreaSearch & search, const UINT32 offset)
{
    const InsydeBlock* block = insydeBlock(search.reader, offset);
    if (!block
        || !search.reader.fits(offset, block->size)
        || !isFilledWith(search.reader, (UINT64)offset + block->zerosOffset, block->zerosSize, 0))
        return 0;
    return block->size;
}

USTATUS parseInsydeBlock(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                         const UModelIndex & parent)
{
    const ByteReader reader(data);
    const InsydeBlock* block = insydeBlock(reader, 0);
    if (!block)
        return U_INVALID_PARAMETER;

    ItemInfo info;
    INSYDE_HS2_HEADER hs2;
    INSYDE_HCS_BLOCK hcs;
    if (block->signature == INSYDE_HS2_SIGNATURE && reader.read(0, hs2))
        info.text("GUID", guidToUString(hs2.Guid, false));
    if (block->signature == INSYDE_HCS_SIGNATURE && reader.read(0, hcs))
        info.hex("Number", hcs.Number, 8);
    context.model->addItem(localOffset, Types::VendorData, Subtypes::InsydeVendorData, UString(block->name),
                           UString(), info.toString(), UByteArray(), data, UByteArray(),
                           fixedStateInRawArea(context.model, parent), parent);
    return U_SUCCESS;
}
