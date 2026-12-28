/* insyde_flash_device_map.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Insyde's flash device map with the areas of the flash.
 */

#ifndef INSYDE_FLASH_DEVICE_MAP_H
#define INSYDE_FLASH_DEVICE_MAP_H

#include <vector>

#include "../../basetypes.h"
#include "../../messages.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

struct ParserContext;
struct RawAreaSearch;

namespace FdmMessages {
enum FdmMessage {
    EntryFormatUnknown = MessageFormats::Fdm + 1,
    EntryAttributesUnknown = MessageFormats::Fdm + 2,
    RevisionUnknown = MessageFormats::Fdm + 3,
    ChecksumInvalid = MessageFormats::Fdm + 4,
};
}

// Make sure we use right packing rules
#pragma pack(push, 1)

#define INSYDE_FLASH_DEVICE_MAP_SIGNATURE    0x4D444648 // HFDM
#define INSYDE_FLASH_DEVICE_MAP_MAX_REVISION 4          // The newest one known

typedef struct _INSYDE_FLASH_DEVICE_MAP_HEADER {
    LE_UINT32 Signature;
    LE_UINT32 Size;       // Of the map, with this header
    LE_UINT32 DataOffset; // Of the first entry
    LE_UINT32 EntrySize;
    UINT8 EntryFormat;
    UINT8 Revision;
    UINT8 ExtensionCount;
    UINT8 Checksum; // Makes the sum of the bytes of this header 0
    LE_UINT64 FdBaseAddress;
    //INSYDE_FLASH_DEVICE_MAP_EXTENSION Extensions[ExtensionCount];
} INSYDE_FLASH_DEVICE_MAP_HEADER;

typedef struct _INSYDE_FLASH_DEVICE_MAP_EXTENSION {
    LE_UINT16 EntryOffset;
    LE_UINT16 EntryCount;
} INSYDE_FLASH_DEVICE_MAP_EXTENSION;

typedef struct _INSYDE_FLASH_DEVICE_MAP_ENTRY {
    EFI_GUID RegionTypeGuid;
    UINT8 RegionId[16];
    LE_UINT64 RegionOffset; // From FdBaseAddress on
    LE_UINT64 RegionSize;
    LE_UINT32 Attributes;
    //UINT8    Hash[]; // Size depends on EntryFormat and EntrySize of the header
} INSYDE_FLASH_DEVICE_MAP_ENTRY;
// The only entries known: their hash is a SHA-256
#define INSYDE_FLASH_DEVICE_MAP_ENTRY_FORMAT_SHA256 0

#define INSYDE_FLASH_DEVICE_MAP_ENTRY_ATTRIBUTE_MODIFIABLE 0x00000001
#define INSYDE_FLASH_DEVICE_MAP_ENTRY_ATTRIBUTE_IGNORED    0x00000002

// Restore previous packing rules
#pragma pack(pop)

// The size of the map at the offset, or 0 if there is none
UINT32 insydeFlashDeviceMapSize(RawAreaSearch & search, const UINT32 offset);
USTATUS parseInsydeFlashDeviceMap(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                                  const UModelIndex & parent);

// An area by its addresses, the last one behind it
struct InsydeFlashArea {
    UINT64 start;
    UINT64 end;
    EFI_GUID type;
    UByteArray id;
};
// Those that all maps in the image list. The boot block and its backup have a map each, so most are there twice
std::vector<InsydeFlashArea> insydeFlashAreas(ParserContext & context);

#endif // INSYDE_FLASH_DEVICE_MAP_H
