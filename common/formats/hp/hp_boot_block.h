/* hp_boot_block.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 HP's signed backup of the boot block, or only the signature of the boot block.
 */

#ifndef HP_BOOT_BLOCK_H
#define HP_BOOT_BLOCK_H

#include "../../basetypes.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"
#include "hp_signature.h"

struct ParserContext;
struct RawAreaSearch;

// Make sure we use right packing rules
#pragma pack(push, 1)

// File with the end of the flash in HP's backup of the boot block
extern const UByteArray HP_BOOT_BLOCK_BIOS_FILE_GUID; // 6C2625BF-FCEF-4F5E-A3A0-7AB20086C4FB

// This header, then files that follow each other without alignment, an LZMA stream, or nothing. The same letters
// also stand alone as a mark, so the content has to prove the header
#define HP_BOOT_BLOCK_VALUE        0x42564624UL // $FVB, the start of the first marker
#define HP_BOOT_BLOCK_VALUE2       0x42205048UL // "HP B", the start of the second one
#define HP_BOOT_BLOCK_MARKER       "$FVBBSIG"
#define HP_BOOT_BLOCK_MARKER2      "HP BB BFR OK"
#define HP_BOOT_BLOCK_MIN_SIZE     0x1000 // Such a block holds the signature only
#define HP_BOOT_BLOCK_MAX_UNPACKED 0x1000000

typedef struct HP_BOOT_BLOCK_HEADER_ {
    char Marker[8];
    LE_UINT32 Unknown; // The last letters of the second marker
    LE_UINT32 Size;    // Of the whole block
    UINT8 Signature[HP_SIGNATURE_SIZE];
} HP_BOOT_BLOCK_HEADER;

// Restore previous packing rules
#pragma pack(pop)

// The size of the block at the offset, or 0 if there is none
UINT32 hpBootBlockSize(RawAreaSearch & search, const UINT32 offset);
USTATUS parseHpBootBlock(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                         const UModelIndex & parent);

// Verifies the signatures of the blocks found. The one of the boot block covers what follows the volume that the
// signature page in front of it signs, so the pages are verified first
void verifyHpBootBlocks(ParserContext & context, const UModelIndex & root);

// Parses a packed section of a file in HP's backup of the boot block, which holds areas of the flash
// instead of sections. Returns whether the section is such a one
bool parseHpBootBlockSection(ParserContext & context, const UModelIndex & index);

#endif // HP_BOOT_BLOCK_H
