/* hprangetable.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 HP's signed range tables, which name the flash ranges that the embedded controller checks before it starts the
 processor. They stand next to the firmware volumes, each 1000h in front of the range it is made for.
 */

#ifndef HPRANGETABLE_H
#define HPRANGETABLE_H

#include "basetypes.h"
#include "ubytearray.h"

// Make sure we use right packing rules
#pragma pack(push, 1)

#define HP_RANGE_UNUSED_ADDRESS 0xFFFFFFFFUL
#define HP_RANGE_DISTANCE       0x1000 // A range starts this far behind the start of its table

typedef struct HP_RANGE_ {
    UINT32 Address;
    UINT32 Size;
} HP_RANGE;

// The start of a table. The first two ranges aren't known to be used for anything, the third is the one of the
// first signature and the fourth the one of the second, if there is one. Both signatures follow
typedef struct HP_RANGE_TABLE_START_ {
    UINT32 Reserved;
    UINT32 Version;
    UINT32 Reserved2;
    UINT32 SignatureSize;
    HP_RANGE Ranges[4];
} HP_RANGE_TABLE_START;

// The header after the signatures, whose offset counts from the second field. The size leaves these two out
typedef struct HP_RANGE_TABLE_HEADER_ {
    UINT32 HeaderSize;
    UINT32 HeaderOffset;
    UINT32 Version;
    UINT32 Reserved;
    char Platform[16];
    UINT32 Year;
    UINT16 Month;
    UINT16 Day;
} HP_RANGE_TABLE_HEADER;

// Restore previous packing rules
#pragma pack(pop)

// Real images hold up to four tables and one key for them, so the parser checks no more than this: a crafted image
// could hold thousands of both, and each signature covers megabytes
#define MAX_HP_RANGE_TABLES        16
#define MAX_CONTROLLER_PUBLIC_KEYS 16

// The size of the table at the given offset, or 0 if there is none
UINT32 hpRangeTableSize(const UByteArray & data, const UINT32 offset);

#endif // HPRANGETABLE_H
