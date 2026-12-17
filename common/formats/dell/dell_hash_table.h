/* dell_hash_table.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Dell's table of flash ranges with their hashes.
 */

#ifndef DELL_HASH_TABLE_H
#define DELL_HASH_TABLE_H

#include "../../basetypes.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"
#include "dell_signature.h"

struct ParserContext;
struct RawAreaSearch;

// Make sure we use right packing rules
#pragma pack(push, 1)

// The signature, then this header and the records, which end with one of zeros or at the offset of the page ECC
// table. A table without records can be only this header, without a signature
#define DELL_HASH_TABLE_SIGNATURE   0x4D434345UL // ECCM
#define DELL_HASH_TABLE_SIGNATURE2  0x54534942UL // BIST
#define DELL_HASH_TABLE_HEADER_SIZE 0x20

typedef struct DELL_HASH_TABLE_HEADER_ {
    LE_UINT32 Signature;
    LE_UINT32 Signature2;
    LE_UINT32 Version;
    LE_UINT32 Size;
    LE_UINT32 HeaderSize; // 8 bytes of zeros more than this structure
    LE_UINT32 EccOffset;
} DELL_HASH_TABLE_HEADER;

#define DELL_NO_ME_VERSION 0xFFFF // All four numbers of it for a range of the BIOS

typedef struct DELL_HASH_RECORD_ {
    LE_UINT32 FirstPage; // The pages of all records in front of this one
    LE_UINT32 FlashOffset;
    LE_UINT32 PageCount;
    LE_UINT16 MeVersion[4]; // Major, minor, hotfix, build
    LE_UINT32 LastPage;     // 100000h less the hashed bytes of the last page, in the upper 20 bits
    UINT8 Hash[0x20];    // SHA-256
} DELL_HASH_RECORD;

// An entry of the page ECC table, one for each page of all records. It is enough to find and undo a change of a
// single block of 20h bytes in the page. What isn't hashed of a page counts as zeros
#define DELL_ECC_BLOCK_SIZE 0x20

typedef struct DELL_PAGE_ECC_ {
    UINT8 BlockXor[DELL_ECC_BLOCK_SIZE];
    UINT8 Parity[DELL_PAGE_SIZE / DELL_ECC_BLOCK_SIZE / 8]; // a bit for each block, the lowest ones first
    LE_UINT32 Sum;                                          // of the 32-bit words
} DELL_PAGE_ECC;

// Restore previous packing rules
#pragma pack(pop)

// The size of the table at the offset, or 0 if there is none
UINT32 dellHashTableSize(RawAreaSearch & search, const UINT32 offset);
USTATUS parseDellHashTable(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                           const UModelIndex & parent);

// The size of the table without records and signature at the offset, or 0 if there is none
UINT32 dellEmptyHashTableSize(RawAreaSearch & search, const UINT32 offset);
USTATUS parseDellEmptyHashTable(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                                const UModelIndex & parent);

// Verifies the signatures of the tables found, and compares the ranges of the image with their hashes
void verifyDellHashTables(ParserContext & context, const UModelIndex & root);

#endif // DELL_HASH_TABLE_H
