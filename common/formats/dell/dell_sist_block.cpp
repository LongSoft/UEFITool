/* dell_sist_block.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of Dell's SIST blocks, called through the table of formats.
 */

#include "dell_sist_block.h"

#include <vector>

#include "../../bytereader.h"
#include "../../iteminfo.h"
#include "../../parsercontext.h"
#include "../../types.h"
#include "../../utility.h"
#include "../formats.h"

UINT32 dellSistBlockSize(RawAreaSearch & search, const UINT32 offset)
{
    const ByteReader & reader = search.reader;
    DELL_SIST_HEADER header;
    const UINT64 start = (UINT64)offset + DELL_SIGNATURE_SIZE;
    if (!reader.read(start, header) || header.Size < sizeof(header))
        return 0;
    const UINT64 size = ((UINT64)header.Size + DELL_PAGE_SIZE - 1) / DELL_PAGE_SIZE * DELL_PAGE_SIZE;
    if (!reader.fits(start, size) || !isFilledWith(reader, start + header.Size, (UINT32)(size - header.Size), 0))
        return 0;
    return DELL_SIGNATURE_SIZE + (UINT32)size;
}

USTATUS parseDellSistBlock(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                           const UModelIndex & parent)
{
    DELL_SIST_HEADER header;
    if (!ByteReader(data).read(DELL_SIGNATURE_SIZE, header))
        return U_INVALID_PARAMETER;
    const bool isSigned = header.Version == DELL_SIST_VERSION_1;
    ItemInfo info;
    info.number("Version", header.Version);
    info.size("Data size", header.Size);
    if (!isSigned) {
        const UString reason = usprintf("how version %u is signed isn't known", (UINT32)header.Version);
        info.notVerified("Signature", reason.toLocal8Bit());
    }
    const UINT32 headerSize = DELL_SIGNATURE_SIZE + sizeof(header);
    const UModelIndex index =
        context.model->addItem(localOffset, Types::DellSistBlock, 0, UString("Dell SIST block"), UString(),
                               info.toString(), data.left(headerSize), data.mid(headerSize), UByteArray(), parent);
    if (isSigned && context.model->inImage(index))
        context.verifyLater(ItemLists::DellSistBlocks, index);
    return U_SUCCESS;
}

void verifyDellSistBlocks(ParserContext & context)
{
    const std::vector<UModelIndex> & blocks = context.itemsToVerify[ItemLists::DellSistBlocks];
    for (size_t i = 0; i < blocks.size() && i < MAX_VERIFIED_ITEMS; i++) {
        verifyDellSignature(context, blocks[i]);
        context.securityInfo += UString("\n");
    }
    context.leaveUnverified(blocks, MAX_VERIFIED_ITEMS, "Signature", "Dell SIST blocks",
                            IntegrityMechanisms::DellSignature, TCG_HASH_ALGORITHM_ID_SHA256);
}
