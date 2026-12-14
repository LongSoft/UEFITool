/* hp_version_block.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of HP's version block, called through the table of formats.
 */

#include "hp_version_block.h"

#include <cstddef>

#include "../../bytereader.h"
#include "../../iteminfo.h"
#include "../../parsercontext.h"
#include "../../types.h"
#include "../../utility.h"
#include "../formats.h"

UINT32 hpVersionBlockSize(RawAreaSearch & search, const UINT32 offset)
{
    HP_VERSION_BLOCK block;
    if (!search.reader.read(offset, block)
        || block.Version[2] != '.'
        || fieldText(block.Version, sizeof(block.Version)).length() != sizeof(block.Version))
        return 0;
    if (fieldText(block.BoardId, sizeof(block.BoardId)).isEmpty()
        || !isFilledWith(search.reader, (UINT64)offset + offsetof(HP_VERSION_BLOCK, Zeros), sizeof(block.Zeros),
                         0))
        return 0;
    return sizeof(block);
}

USTATUS parseHpVersionBlock(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                            const UModelIndex & parent)
{
    HP_VERSION_BLOCK block;
    if (!ByteReader(data).read(0, block))
        return U_INVALID_PARAMETER;
    const UString version = fieldText(block.Version, sizeof(block.Version));

    ItemInfo info;
    info.text("Version", version);
    info.text("Board ID", fieldText(block.BoardId, sizeof(block.BoardId)));
    context.model->addItem(localOffset, Types::VendorData, Subtypes::HpVendorData, UString("HP version block"),
                           version, info.toString(), UByteArray(), data, UByteArray(),
                           fixedStateInRawArea(context.model, parent), parent);
    return U_SUCCESS;
}
