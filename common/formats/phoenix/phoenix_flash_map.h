/* phoenix_flash_map.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The flash map of Phoenix firmware.
 */

#ifndef PHOENIX_FLASH_MAP_H
#define PHOENIX_FLASH_MAP_H

#include <map>

#include "../../basetypes.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

struct ParserContext;
struct RawAreaSearch;

// Make sure we use right packing rules
#pragma pack(push, 1)

extern const UByteArray PHOENIX_FLASH_MAP_SIGNATURE;   // _FLASH_MAP
#define PHOENIX_FLASH_MAP_SIGNATURE_START 0x414C465FUL // Its first 4 bytes
#define PHOENIX_FLASH_MAP_SIGNATURE_SIZE  10
typedef struct PHOENIX_FLASH_MAP_HEADER_ {
    UINT8 Signature[PHOENIX_FLASH_MAP_SIGNATURE_SIZE];
    LE_UINT16 NumEntries;
    LE_UINT32 Reserved;
} PHOENIX_FLASH_MAP_HEADER;

typedef struct PHOENIX_FLASH_MAP_ENTRY_ {
    EFI_GUID Guid; // Tells what the range holds
    LE_UINT16 DataType;
    LE_UINT16 EntryType;
    LE_UINT64 PhysicalAddress;
    LE_UINT32 Size;
    LE_UINT32 Offset;
} PHOENIX_FLASH_MAP_ENTRY;
#define PHOENIX_FLASH_MAP_MAX_ENTRIES          113 // As many as fit in 4 KB
#define PHOENIX_FLASH_MAP_DATA_TYPE_VOLUME     0x0000
#define PHOENIX_FLASH_MAP_DATA_TYPE_DATA_BLOCK 0x0001

// Restore previous packing rules
#pragma pack(pop)

// The size of the map at the offset, or 0 if there is none or its entries don't fit
UINT32 phoenixFlashMapSize(RawAreaSearch & search, const UINT32 offset);
USTATUS parsePhoenixFlashMap(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                             const UModelIndex & parent);

// The sizes of volumes in some data, by their offsets, that the flash maps in it give them. It has only volumes
// that would end inside of a range of their map, such as a variable store, with the size in their header. A map
// counts only with an entry for itself, which tells where the flash begins. The size is 0 if two maps don't agree
std::map<UINT32, UINT32> phoenixVolumeSizes(const UByteArray & data);

// A variable can hold a copy of the map, which gets the same items
void parsePhoenixFlashMapVariable(ParserContext & context, const UModelIndex & index);

#endif // PHOENIX_FLASH_MAP_H
