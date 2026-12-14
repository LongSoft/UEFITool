/* cypress_firmware.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The firmware of Cypress's USB-C controllers: the ID of the chip, then the rows of its flash.
 */

#ifndef CYPRESS_FIRMWARE_H
#define CYPRESS_FIRMWARE_H

#include "../../basetypes.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

struct ParserContext;
struct RawAreaSearch;
// Make sure we use right packing rules
#pragma pack(push, 1)

typedef struct CYPRESS_FIRMWARE_HEADER_ {
    UINT8 SiliconId[4];
    UINT8 Zero[2];
} CYPRESS_FIRMWARE_HEADER;

// Every row stands between line breaks
#define CYPRESS_ROW_START      0x003A0A0DUL // A line break and a colon
#define CYPRESS_ROW_START_MASK 0x00FFFFFFUL
#define CYPRESS_MAX_ROW_SIZE   0x200
#define CYPRESS_MIN_ROW_COUNT  2

typedef struct CYPRESS_ROW_HEADER_ {
    UINT8 Start[3];
    UINT8 Array; // The sum of the bytes from here to the checksum behind the data is zero
    UINT8 Number[2];
    UINT8 Size[2];
} CYPRESS_ROW_HEADER;

// Restore previous packing rules
#pragma pack(pop)

// The size of the firmware at the offset, or 0 if there is none
UINT32 cypressFirmwareSize(RawAreaSearch & search, const UINT32 offset);
USTATUS parseCypressFirmware(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                             const UModelIndex & parent);

#endif // CYPRESS_FIRMWARE_H
