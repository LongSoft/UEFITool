/* phoenix_cmdb.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of the CMDB store of Phoenix firmware.
 */

#include "phoenix_cmdb.h"

#include "../../bytereader.h"
#include "../../parsercontext.h"
#include "../../types.h"
#include "../formats.h"

UINT32 phoenixCmdbSize(RawAreaSearch & search, const UINT32 offset)
{
    PHOENIX_CMDB_HEADER header;
    if (!search.reader.fits(offset, PHOENIX_CMDB_STORE_SIZE) || !search.reader.read(offset, header))
        return 0;
    if (header.TotalSize >= sizeof(header) && header.TotalSize <= PHOENIX_CMDB_STORE_SIZE)
        return PHOENIX_CMDB_STORE_SIZE;
    search.context.msgError(
        CmdbMessages::SizeInvalid,
        usprintf("Phoenix CMDB store candidate at offset %Xh has invalid TotalSize %Xh, skipped",
                 search.dataOffset + offset, header.TotalSize),
        search.index);
    return 0;
}

USTATUS parsePhoenixCmdb(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                         const UModelIndex & parent)
{
    PHOENIX_CMDB_HEADER header;
    if (!ByteReader(data).read(0, header) || header.TotalSize > (UINT32)data.size())
        return U_INVALID_STORE;
    context.model->addItem(localOffset, Types::CmdbStore, 0, UString("Phoenix CMDB store"), UString(), UString(),
                           data.left(header.TotalSize), data.mid(header.TotalSize), UByteArray(), Fixed, parent);
    return U_SUCCESS;
}
