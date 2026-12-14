/* lenovo_area_table.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Lenovo's table of areas of the flash in desktops with AMD processors.
 */

#ifndef LENOVO_AREA_TABLE_H
#define LENOVO_AREA_TABLE_H

#include "../../basetypes.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

struct ParserContext;
struct RawAreaSearch;

// Make sure we use right packing rules
#pragma pack(push, 1)

#define LENOVO_AREA_TABLE_SIGNATURE  0x4242495FUL // _IBB, the name of the first area
#define LENOVO_AREA_TABLE_SIGNATURE2 0x4558445FUL // _DXE, the name of the second
#define LENOVO_AREA_MAX_COUNT        16
#define LENOVO_AREA_PAGE_SIZE        0x1000
#define LENOVO_AREA_DATA_SIZE        0x200

// An entry of FFh bytes ends the table. Each area has a block of data behind it, which looks like a signature
typedef struct LENOVO_AREA_ {
    LE_UINT32 Name; // Four characters
    LE_UINT16 Unknown;
    LE_UINT16 PageCount;
    LE_UINT32 Offset;     // From the start of the flash
    LE_UINT32 DataOffset; // From the start of the table
} LENOVO_AREA;

// Restore previous packing rules
#pragma pack(pop)

// The size of the table with the data behind it at the offset, or 0 if there is none
UINT32 lenovoAreaTableSize(RawAreaSearch & search, const UINT32 offset);
USTATUS parseLenovoAreaTable(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                             const UModelIndex & parent);

#endif // LENOVO_AREA_TABLE_H
