/* hp_version_block.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 HP's block with the version of a BIOS and the ID of its board, at the end of volumes.
 */

#ifndef HP_VERSION_BLOCK_H
#define HP_VERSION_BLOCK_H

#include "../../basetypes.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

struct ParserContext;
struct RawAreaSearch;

// Make sure we use right packing rules
#pragma pack(push, 1)

#define HP_VERSION_SIGNATURE      0x47495324UL // $SIG
#define HP_VERSION_SIGNATURE_SIZE 0x100        // Of the RSA signature that some volumes have in front of the block

typedef struct HP_VERSION_BLOCK_ {
    LE_UINT32 Signature;
    char Version[5]; // Such as 0F.0A
    char BoardId[7];
    UINT8 Zeros[12];
    LE_UINT32 Checksum; // Makes the 32-bit words of the volume up to here sum to zero
} HP_VERSION_BLOCK;

#define HP_VERSION_CHECKSUM_NOT_SET 0xFFFFFFFFUL // Until the firmware sets it

// Restore previous packing rules
#pragma pack(pop)

// The size of the block at the offset, or 0 if there is none
UINT32 hpVersionBlockSize(RawAreaSearch & search, const UINT32 offset);
USTATUS parseHpVersionBlock(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                            const UModelIndex & parent);

#endif // HP_VERSION_BLOCK_H
