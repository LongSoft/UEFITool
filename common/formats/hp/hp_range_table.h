/* hp_range_table.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 HP's tables of signed flash ranges.
 */

#ifndef HP_RANGE_TABLE_H
#define HP_RANGE_TABLE_H

#include "../../basetypes.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

struct ParserContext;
struct RawAreaSearch;

// Make sure we use right packing rules
#pragma pack(push, 1)

#define HP_RANGE_UNUSED_ADDRESS 0xFFFFFFFFUL
#define HP_RANGE_DISTANCE       0x1000 // A range starts this far behind the start of its table

typedef struct HP_RANGE_ {
    LE_UINT32 Address;
    LE_UINT32 Size;
} HP_RANGE;

// The start of a table. The first two ranges aren't known to be used for anything, the third is the one of the
// first signature and the fourth the one of the second, if there is one. Both signatures follow
#define HP_RANGE_COUNT          4
#define HP_FIRST_SIGNED_RANGE   2
#define HP_RANGE_SIGNATURE_2048 0x100
#define HP_RANGE_SIGNATURE_3072 0x180
#define HP_RANGE_SIGNATURE_MASK 0xFFFFFF7F // The bits that both sizes of a signature share
typedef struct HP_RANGE_TABLE_START_ {
    LE_UINT32 Reserved;
    LE_UINT32 Version;
    LE_UINT32 Reserved2;
    LE_UINT32 SignatureSize;
    HP_RANGE Ranges[HP_RANGE_COUNT];
} HP_RANGE_TABLE_START;

// The header after the signatures, whose offset counts from the second field. The size leaves these two out
typedef struct HP_RANGE_TABLE_HEADER_ {
    LE_UINT32 HeaderSize;
    LE_UINT32 HeaderOffset;
    LE_UINT32 Version;
    LE_UINT32 Reserved;
    char Platform[16];
    LE_UINT32 Year;
    LE_UINT16 Month;
    LE_UINT16 Day;
} HP_RANGE_TABLE_HEADER;

// Restore previous packing rules
#pragma pack(pop)

// The size of the table at the offset, or 0 if there is none
UINT32 hpRangeTableSize(RawAreaSearch & search, const UINT32 offset);
USTATUS parseHpRangeTable(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                          const UModelIndex & parent);

// Verifies the signatures of all tables, once the place of the image in the address space is known
void verifyHpRangeTables(ParserContext & context, const UModelIndex & root);

#endif // HP_RANGE_TABLE_H
