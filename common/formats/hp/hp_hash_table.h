/* hp_hash_table.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The hashes of the flash in HP's images.
 */

#ifndef HP_HASH_TABLE_H
#define HP_HASH_TABLE_H

#include "../../basetypes.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

struct ParserContext;
struct RawAreaSearch;

// Make sure we use right packing rules
#pragma pack(push, 1)

// A table has no signature. The GUID of its first range, which is the same in all tables, marks it
typedef struct HP_HASH_TABLE_HEADER_ {
    LE_UINT32 Reserved;
    LE_UINT32 Version; // Not known to be one, it is the same in all tables
    LE_UINT32 Reserved2;
} HP_HASH_TABLE_HEADER;
#define HP_HASH_TABLE_VERSION 4

typedef struct HP_HASH_TABLE_ENTRY_ {
    LE_UINT32 Address; // Or the offset in the flash
    LE_UINT32 Size;
    UINT8 Hash[SHA512_HASH_SIZE];
    UINT8 Reserved[64];
    UINT8 Flag;
    UINT8 Guid[sizeof(EFI_GUID)]; // Its numbers are big-endian here
    UINT8 Used;
    UINT8 Reserved2[102];
} HP_HASH_TABLE_ENTRY;
#define HP_HASH_TABLE_ENTRY_USED   1
#define HP_HASH_TABLE_MAX_ENTRIES  15          // As many as fit into a page of the flash
#define HP_HASH_TABLE_MIN_ADDRESS  0x80000000U // Lower values are offsets in the flash
#define HP_HASH_TABLE_VALUE        0x97E43FB7U // The first 4 bytes of the first GUID
#define HP_HASH_TABLE_VALUE_OFFSET (UINT32)(sizeof(HP_HASH_TABLE_HEADER) + offsetof(HP_HASH_TABLE_ENTRY, Guid))

// Restore previous packing rules
#pragma pack(pop)

// The size of the table at the offset, or 0 if there is none
UINT32 hpHashTableSize(RawAreaSearch & search, const UINT32 offset);
USTATUS parseHpHashTable(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                         const UModelIndex & parent);

// Verifies the hashes of all tables, once the place of the image in the address space is known
void verifyHpHashTables(ParserContext & context);

#endif // HP_HASH_TABLE_H
