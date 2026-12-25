/* coreboot_flash_map.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The map of the areas of the flash in coreboot images and in controller firmware.
 */

#ifndef COREBOOT_FLASH_MAP_H
#define COREBOOT_FLASH_MAP_H

#include <vector>

#include "../../basetypes.h"
#include "../../protectedranges.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

struct FlashMapArea;
struct ParserContext;
struct RawAreaSearch;

// Make sure we use right packing rules
#pragma pack(push, 1)

#define COREBOOT_FLASH_MAP_SIGNATURE  0x4D465F5FUL // __FM
#define COREBOOT_FLASH_MAP_SIGNATURE2 0x5F5F5041UL // AP__
#define COREBOOT_FLASH_MAP_MAX_AREAS  256          // Real maps have a few dozen
#define COREBOOT_FLASH_MAP_MAX_MAPS   4            // That areas are taken from. Real images have up to two
#define COREBOOT_FLASH_MAP_VERSION    1            // The minor version changes nothing in the layout

typedef struct COREBOOT_FLASH_MAP_HEADER_ {
    LE_UINT32 Signature;
    LE_UINT32 Signature2;
    UINT8 MajorVersion;
    UINT8 MinorVersion;
    LE_UINT64 BaseAddress; // Of the flash in memory, 0 in maps that don't say it
    LE_UINT32 FlashSize;
    CHAR8 Name[32];
    LE_UINT16 AreaCount;
} COREBOOT_FLASH_MAP_HEADER;

// What an area is for
#define COREBOOT_FLASH_AREA_STATIC     0x01 // Its contents never change
#define COREBOOT_FLASH_AREA_COMPRESSED 0x02
#define COREBOOT_FLASH_AREA_READ_ONLY  0x04
#define COREBOOT_FLASH_AREA_PRESERVE   0x08 // An update keeps its contents

// The areas follow the header. One can lie in another
typedef struct COREBOOT_FLASH_MAP_AREA_ {
    LE_UINT32 Offset; // From the start of the flash
    LE_UINT32 Size;
    CHAR8 Name[32];
    LE_UINT16 Flags;
} COREBOOT_FLASH_MAP_AREA;

// Restore previous packing rules
#pragma pack(pop)

// The size of the map at the offset, or 0 if there is none
UINT32 corebootFlashMapSize(RawAreaSearch & search, const UINT32 offset);
USTATUS parseCorebootFlashMap(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                              const UModelIndex & parent);

// The areas of all maps in an image, in the order of each map
std::vector<FlashMapArea> corebootFlashAreas(const UByteArray & image);
// The places of all maps in an image, each from its header to its last area
ByteRanges corebootFlashMaps(const UByteArray & image);
// Where the innermost area at an offset ends, UINT64_MAX where there is none
UINT64 corebootFlashAreaEnd(const std::vector<FlashMapArea> & areas, const UINT64 offset);
// Finds the areas of all maps in the opened image, for the paddings and file systems in them
void findCorebootFlashAreas(ParserContext & context);

#endif // COREBOOT_FLASH_MAP_H
