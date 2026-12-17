/* uefi_pcd_database.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 EDK2's databases of platform settings (PCD, platform configuration database).
 */

#ifndef UEFI_PCD_DATABASE_H
#define UEFI_PCD_DATABASE_H

#include "../../basetypes.h"
#include "../../messages.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

struct ParserContext;
struct RawAreaSearch;

namespace PcdMessages {
enum PcdMessage {
    TableOutside = MessageFormats::Pcd + 1,
    TokensOutside = MessageFormats::Pcd + 2,
    DifferencesInvalid = MessageFormats::Pcd + 3,
    TokensUnknown = MessageFormats::Pcd + 4,
};
}

// Make sure we use right packing rules
#pragma pack(push, 1)

// 3C7D193C-682C-4C14-A68F-552DEA4F437E, and its first 4 bytes
const UByteArray PCD_DATABASE_GUID("\x3C\x19\x7D\x3C\x2C\x68\x14\x4C\xA6\x8F\x55\x2D\xEA\x4F\x43\x7E", 16);
#define PCD_DATABASE_VALUE 0x3C7D193C

// All versions start and go on with the same fields. Between the two, version 6 has the number of the SKU as a
// UINT64, and version 7 also the length with the differences of all SKUs. Versions 4 and 5 have the SKU at the end
typedef struct PCD_DATABASE_START_ {
    EFI_GUID Signature;
    LE_UINT32 Version;
    LE_UINT32 Length; // Version 7 has the differences of the other SKUs behind it
} PCD_DATABASE_START;
#define PCD_DATABASE_VERSION_4 4
#define PCD_DATABASE_VERSION_6 6
#define PCD_DATABASE_VERSION_7 7

// The offsets count from the start of the database, the sizes are in bytes
typedef struct PCD_DATABASE_TABLES_ {
    LE_UINT32 NotStoredSize; // Of the values that are zero, whose offsets are behind the length
    LE_UINT32 LocalTokenOffset;
    LE_UINT32 PublicTokenOffset;
    LE_UINT32 GuidOffset;
    LE_UINT32 StringOffset;
    LE_UINT32 SizeOffset;
    LE_UINT32 SkuOffset;  // The number of SKUs and their numbers, each a UINT8 before version 6 and a UINT64 since
    LE_UINT32 NameOffset; // Of a table of names that no image is known to have
    LE_UINT16 LocalTokenCount;
    LE_UINT16 PublicTokenCount;
    LE_UINT16 GuidCount;
} PCD_DATABASE_TABLES;
#define PCD_HEADER_SIZE_4 0x40
#define PCD_HEADER_SIZE_6 0x48
#define PCD_HEADER_SIZE_7 0x50

// An entry of the map of public tokens, those that modules built at another time can ask for
typedef struct PCD_PUBLIC_TOKEN_ {
    LE_UINT32 Number;     // In its token space
    LE_UINT16 LocalToken; // Counts from 1 in the PEI database, and goes on behind its last one in the DXE database
    LE_UINT16 GuidIndex;  // Of the token space
} PCD_PUBLIC_TOKEN;

// An entry of the table of local tokens: an offset in bits 19:0, whether a UINT8 is a BOOLEAN in bit 20, the size
// of a number in bits 27:24 (0 for data), and the kind in bits 31:28
#define PCD_TOKEN_OFFSET_MASK 0xFFFFF
#define PCD_TOKEN_BOOLEAN     0x100000
#define PCD_TOKEN_SIZE_SHIFT  24
#define PCD_TOKEN_SIZE_MASK   0x0F
#define PCD_TOKEN_KIND_SHIFT  28

// What the offset of a token leads to
#define PCD_KIND_VALUE         0x0 // The number itself
#define PCD_KIND_DATA          0x1 // The offset of the data in the string table, as a UINT32
#define PCD_KIND_VPD           0x4 // An offset in the VPD region (vital product data), as a UINT32
#define PCD_KIND_VARIABLE      0x8 // A PCD_VARIABLE whose default value is a number
#define PCD_KIND_VARIABLE_DATA 0x9 // A PCD_VARIABLE whose default value is data

// Each token that isn't a number has its sizes in the size table, in the order of the tokens
typedef struct PCD_DATA_SIZE_ {
    LE_UINT16 MaxSize;
    LE_UINT16 Size;
} PCD_DATA_SIZE;

// Since version 5, the attributes of the variable follow: a UINT32, a UINT16 of properties and 2 unused bytes
typedef struct PCD_VARIABLE_ {
    LE_UINT32 NameOffset;    // In the string table, as UTF-16
    LE_UINT32 DefaultOffset; // Of the number, or of the offset of the data in the string table
    LE_UINT16 GuidIndex;
    LE_UINT16 Offset; // Of the setting in the variable
} PCD_VARIABLE;

// The differences of a SKU, each a UINT32: an offset in the database in bits 23:0, its new byte in 31:24. The next
// SKU starts at a multiple of 8
typedef struct PCD_SKU_DIFFERENCES_ {
    LE_UINT64 SkuId;
    LE_UINT64 ComparedSkuId;
    LE_UINT32 Length; // Including this header
} PCD_SKU_DIFFERENCES;
#define PCD_DIFFERENCE_OFFSET_MASK 0xFFFFFF

// Restore previous packing rules
#pragma pack(pop)

// The PEI module with the database. Some images have a copy of the database in a raw file of the same GUID
extern const UByteArray PCD_PEI_MODULE_GUID; // 9B3ADA4F-AE56-4C24-8DEA-F03B7558AE50

// The size of the database at the offset with the differences of all SKUs, or 0 if there is none
UINT32 pcdDatabaseSize(RawAreaSearch & search, const UINT32 offset);

// Adds the item of the database. listPcdTokens adds the tokens to its info
USTATUS parsePcdDatabase(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                         const UModelIndex & parent);

// Lists the public tokens with a known name in the info of their database. The numbers in the DXE database go on
// behind those of the PEI database, which can come later in the image, so this waits until the image is parsed
void listPcdTokens(ParserContext & context);

#endif // UEFI_PCD_DATABASE_H
