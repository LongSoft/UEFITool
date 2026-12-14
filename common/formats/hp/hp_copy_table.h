/* hp_copy_table.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 HP's table of the differences between the two copies of the boot part of a BIOS.
 */

#ifndef HP_COPY_TABLE_H
#define HP_COPY_TABLE_H

#include "../../basetypes.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

struct ParserContext;
struct RawAreaSearch;

// HP keeps the boot part of the BIOS twice, with a table of the places where the second copy differs from the
// first. It has no signature, but starts with a zero byte and the count of its one-byte differences:
//     UINT8  Zero;
//     UINT32 ByteCount;
//     UINT8  Bytes[ByteCount];
//     UINT32 WordCount;
//     UINT16 Words[WordCount];
//     UINT8  Codes[]; // A place each: its distance from the one before and its difference. An FFh ends them
#define HP_COPY_TABLE_VALUE       0
#define HP_COPY_TABLE_VALUE_MASK  0xFFFFE0FFUL
#define HP_COPY_TABLE_COUNT_SHIFT 8 // Shifted by this, the count is in the first four bytes
#define HP_COPY_TABLE_MAX_COUNT   16
#define HP_COPY_TABLE_MIN_PLACES  200
#define HP_COPY_TABLE_MAX_SIZE    0x10000
#define HP_COPY_PAGE_SIZE         0x1000
#define HP_COPY_MIN_SIZE          0x10000 // Other data can read as a table, but then its places are close together
#define HP_COPY_MAX_SIZE          0x1000000

// A code has one of these kinds of distances in its upper three bits, then whether the difference has two bytes,
// and the number of the difference in the lower ones
#define HP_COPY_CODE_END            0xFF
#define HP_COPY_CODE_DISTANCE_SHIFT 5
#define HP_COPY_CODE_TWO_BYTES      0x10
#define HP_COPY_CODE_NUMBER_MASK    0x0F
enum HpCopyDistances {
    HpCopyDistanceInCode = 0, // In place of the number, and the difference is the first one
    HpCopyDistance8 = 1,      // Behind the code, like the next two
    HpCopyDistance16 = 2,
    HpCopyDistance32 = 3,
    HpCopyDistanceRepeated = 4, // The one of the place before
};

// The size of the table at the offset, or 0 if there is none
UINT32 hpCopyTableSize(RawAreaSearch & search, const UINT32 offset);
USTATUS parseHpCopyTable(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                         const UModelIndex & parent);

// Compares the two copies that the tables found are for
void verifyHpCopies(ParserContext & context);

#endif // HP_COPY_TABLE_H
