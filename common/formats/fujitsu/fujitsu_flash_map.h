/* fujitsu_flash_map.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The file with the keys that Insyde's firmware verifies updates with.
 */

#ifndef FUJITSU_FLASH_MAP_H
#define FUJITSU_FLASH_MAP_H

#include "../../basetypes.h"
#include "../../parsercontext.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

extern const UByteArray FUJITSU_FLASH_MAP_FILE_GUID; // C4B3721B-0EC4-4BF4-8912-3CF4BE59C27A

#define FUJITSU_FLASH_MAP_VERSION3 3
#define FUJITSU_FLASH_MAP_VERSION4 4

// Make sure we use right packing rules
#pragma pack(push, 1)

typedef struct FUJITSU_FLASH_RANGE_ {
    LE_UINT32 Offset; // From the start of the flash
    LE_UINT32 Size;
    LE_UINT32 Flags;
} FUJITSU_FLASH_RANGE;

// Restore previous packing rules
#pragma pack(pop)

// Adds the map that fills the body of the file's raw section
USTATUS parseFujitsuFlashMap(ParserContext & context, const UModelIndex & index);

#endif // FUJITSU_FLASH_MAP_H
