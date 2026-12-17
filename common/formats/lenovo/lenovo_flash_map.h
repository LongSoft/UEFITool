/* lenovo_flash_map.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Lenovo's map of the flash in ThinkPads with AMD processors.
 */

#ifndef LENOVO_FLASH_MAP_H
#define LENOVO_FLASH_MAP_H

#include "../../basetypes.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

struct ParserContext;
struct RawAreaSearch;

// Make sure we use right packing rules
#pragma pack(push, 1)

#define LENOVO_FLASH_MAP_SIGNATURE  0x4444414CUL // LADD
#define LENOVO_FLASH_MAP_SIGNATURE2 0x00000052UL // R
#define LENOVO_FLASH_MAP_SIZE       0x1000

typedef struct LENOVO_FLASH_MAP_HEADER_ {
    LE_UINT32 Signature;
    LE_UINT32 Signature2;
} LENOVO_FLASH_MAP_HEADER;

// The ranges follow the header. One of FFh bytes ends them, and such bytes fill the rest of the block
typedef struct LENOVO_FLASH_RANGE_ {
    LE_UINT32 Offset; // From the start of the flash
    LE_UINT32 Size;
} LENOVO_FLASH_RANGE;

// Restore previous packing rules
#pragma pack(pop)

// The size of the map at the offset, or 0 if there is none
UINT32 lenovoFlashMapSize(RawAreaSearch & search, const UINT32 offset);
USTATUS parseLenovoFlashMap(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                            const UModelIndex & parent);

#endif // LENOVO_FLASH_MAP_H
