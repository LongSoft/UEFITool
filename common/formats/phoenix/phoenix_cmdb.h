/* phoenix_cmdb.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The CMDB store of Phoenix firmware.
 */

#ifndef PHOENIX_CMDB_H
#define PHOENIX_CMDB_H

#include "../../basetypes.h"
#include "../../messagenumbers.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

struct ParserContext;
struct RawAreaSearch;

namespace CmdbMessages {
enum CmdbMessage {
    SizeInvalid = MessageFormats::Cmdb + 1,
};
}

// Make sure we use right packing rules
#pragma pack(push, 1)

#define PHOENIX_CMDB_SIGNATURE 0x42444D43UL // CMDB
// Chunks of 3 and 5 bytes follow the header, then strings
typedef struct PHOENIX_CMDB_HEADER_ {
    LE_UINT32 Signature;
    LE_UINT32 HeaderSize;
    LE_UINT32 TotalSize; // Of the header and the chunks, without the strings
} PHOENIX_CMDB_HEADER;
#define PHOENIX_CMDB_STORE_SIZE 0x100

// Restore previous packing rules
#pragma pack(pop)

// The size of the store at the offset, or 0 if there is none or its header and chunks don't fit in it
UINT32 phoenixCmdbSize(RawAreaSearch & search, const UINT32 offset);
USTATUS parsePhoenixCmdb(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                         const UModelIndex & parent);

#endif // PHOENIX_CMDB_H
