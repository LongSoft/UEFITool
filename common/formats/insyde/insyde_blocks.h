/* insyde_blocks.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Insyde's $HS2, $HCS and $HSS blocks, which older firmware has at the end of volumes.
 */

#ifndef INSYDE_BLOCKS_H
#define INSYDE_BLOCKS_H

#include "../../basetypes.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

struct ParserContext;
struct RawAreaSearch;

// Make sure we use right packing rules
#pragma pack(push, 1)

#define INSYDE_HS2_SIGNATURE 0x32534824UL // $HS2
#define INSYDE_HCS_SIGNATURE 0x53434824UL // $HCS
#define INSYDE_HSS_SIGNATURE 0x53534824UL // $HSS
#define INSYDE_HS2_SIZE      0x120
#define INSYDE_HCS_SIZE      0x10
#define INSYDE_HSS_SIZE      0x120

// 100h bytes that look random follow in $HS2 and $HSS
typedef struct INSYDE_HS2_HEADER_ {
    LE_UINT32 Signature;
    UINT8 Zeros[12];
    EFI_GUID Guid;
} INSYDE_HS2_HEADER;

typedef struct INSYDE_HCS_BLOCK_ {
    LE_UINT32 Signature;
    LE_UINT32 Number;
    UINT8 Zeros[8];
} INSYDE_HCS_BLOCK;

typedef struct INSYDE_HSS_HEADER_ {
    LE_UINT32 Signature;
    UINT8 Zeros[28];
} INSYDE_HSS_HEADER;

// Restore previous packing rules
#pragma pack(pop)

// The size of the block at the offset, or 0 if there is none
UINT32 insydeBlockSize(RawAreaSearch & search, const UINT32 offset);
USTATUS parseInsydeBlock(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                         const UModelIndex & parent);

#endif // INSYDE_BLOCKS_H
