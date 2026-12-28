/* insyde_version_table.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Insyde's version table: the version and the product of a BIOS.
 */

#ifndef INSYDE_VERSION_TABLE_H
#define INSYDE_VERSION_TABLE_H

#include "../../basetypes.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

struct ParserContext;
struct RawAreaSearch;

// Make sure we use right packing rules
#pragma pack(push, 1)

#define INSYDE_VERSION_TABLE_VALUE          0x44564224UL // $BVD, the start of the signature
#define INSYDE_VERSION_TABLE_SIGNATURE      "$BVDT"
#define INSYDE_VERSION_TABLE_SIGNATURE_SIZE 5
#define INSYDE_VERSION_TABLE_SEPARATOR      '$'
#define INSYDE_VERSION_TABLE_MAX_SIZE       0x400
#define INSYDE_VERSION_TABLE_ALIGNMENT      0x10

// The fields at fixed offsets, each with a separator in front of it
typedef struct INSYDE_VERSION_TABLE_ {
    char Signature[INSYDE_VERSION_TABLE_SIGNATURE_SIZE];
    char Separator;
    UINT8 Date[3]; // BCD: year, month, day
    char Separator2;
    UINT8 Time[3]; // BCD: hour, minute, second
    char Separator3;
    char Version[24];
    char Separator4;
    char Product[25];
    char Separator5; // Part of the product's name in a few tables, which have no core version
    char CoreVersion[31];
} INSYDE_VERSION_TABLE;

// Newer tables go on behind a blank space. Most of their fields are found by a name in front of them
#define INSYDE_VERSION_TABLE_RANGES        "$BME$"
#define INSYDE_VERSION_TABLE_RANGES_OFFSET 0x12F
#define INSYDE_VERSION_TABLE_COMPILER      "$_MSC_VER="
#define INSYDE_VERSION_TABLE_COMPILER_END  0x15B
#define INSYDE_VERSION_TABLE_ESRT          "$ESRT"
#define INSYDE_VERSION_TABLE_RELEASE_DATE  "$RDATE"
#define INSYDE_VERSION_TABLE_END           "$ENDOFBVDT" // With the size of the table in front of it

// Two areas of the flash, each a start counted from the start of the BIOS and a size
typedef struct INSYDE_VERSION_TABLE_RANGES_FIELD_ {
    LE_UINT32 TableOffset; // The area of this table
    LE_UINT32 TableSize;
    char Separator;
    LE_UINT32 MicrocodeOffset; // The microcode updates of the processor
    LE_UINT32 MicrocodeSize;
    char Separator2;
    UINT8 Unknown; // 00h or 01h
} INSYDE_VERSION_TABLE_RANGES_FIELD;

// Newer tables keep the date in BCD, older ones as binary numbers. A date that isn't BCD is read as binary
typedef struct INSYDE_VERSION_TABLE_DATE_ {
    UINT8 Year;
    UINT8 Month;
    UINT8 Day;
} INSYDE_VERSION_TABLE_DATE;

// The first year of the century, its last one in BCD and in binary, the last month and the last day of a month
#define INSYDE_VERSION_TABLE_CENTURY       2000
#define INSYDE_VERSION_TABLE_BCD_LAST_YEAR 0x99
#define INSYDE_VERSION_TABLE_LAST_YEAR     99
#define INSYDE_VERSION_TABLE_LAST_MONTH    12
#define INSYDE_VERSION_TABLE_LAST_DAY      31

typedef struct INSYDE_VERSION_TABLE_ESRT_FIELD_ {
    LE_UINT32 Version;
    EFI_GUID Guid;
} INSYDE_VERSION_TABLE_ESRT_FIELD;

// Restore previous packing rules
#pragma pack(pop)

// The size of the table at the offset, or 0 if there is none
UINT32 insydeVersionTableSize(RawAreaSearch & search, const UINT32 offset);
USTATUS parseInsydeVersionTable(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                                const UModelIndex & parent);

#endif // INSYDE_VERSION_TABLE_H
