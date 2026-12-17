/* dell_sist_block.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Dell's SIST block.
 */

#ifndef DELL_SIST_BLOCK_H
#define DELL_SIST_BLOCK_H

#include "../../basetypes.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"
#include "dell_signature.h"

struct ParserContext;
struct RawAreaSearch;

// Make sure we use right packing rules
#pragma pack(push, 1)

// The signature, then this header and data that aren't known. Zeros follow the data up to the end of the page
#define DELL_SIST_SIGNATURE 0x54534953UL // SIST
#define DELL_SIST_VERSION_1 1            // Signed like the hash tables, which version 2 isn't

typedef struct DELL_SIST_HEADER_ {
    LE_UINT32 Signature;
    LE_UINT32 Version;
    LE_UINT32 Size; // Of this header and the data
} DELL_SIST_HEADER;

// Restore previous packing rules
#pragma pack(pop)

// The size of the block at the offset, or 0 if there is none
UINT32 dellSistBlockSize(RawAreaSearch & search, const UINT32 offset);
USTATUS parseDellSistBlock(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                           const UModelIndex & parent);

// Verifies the signatures of the blocks found
void verifyDellSistBlocks(ParserContext & context);

#endif // DELL_SIST_BLOCK_H
