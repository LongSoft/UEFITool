/* smsc_keyboard_firmware.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 SMSC's firmware of keyboard controllers in older laptops.
 */

#ifndef SMSC_KEYBOARD_FIRMWARE_H
#define SMSC_KEYBOARD_FIRMWARE_H

#include "../../basetypes.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

struct ParserContext;
struct RawAreaSearch;
// Make sure we use right packing rules
#pragma pack(push, 1)

// Only the size and the byte sum of the code stand in front of it, so it is found by the start of the code. HP's
// has a loader and the main firmware, each with a size and a sum. Samsung's has them for its start code alone
#define SMSC_KEYBOARD_CODE_OFFSET 4
#define SMSC_KEYBOARD_LOADER      0x0010FF02UL
#define SMSC_KEYBOARD_LOADER2     0x7F0C0012UL
#define SMSC_KEYBOARD_MAIN        0x025E0002UL
#define SMSC_KEYBOARD_SAMSUNG     0x126F8175UL

#define SMSC_KEYBOARD_LOADER_SIZE    0x7FC
#define SMSC_KEYBOARD_LOADER2_SIZE   0x73
#define SMSC_KEYBOARD_MAIN_MIN_SIZE  0xF000
#define SMSC_KEYBOARD_SAMSUNG_SIZE   0x10000 // Of the whole firmware
#define SMSC_KEYBOARD_START_MAX_SIZE 0x800   // Of Samsung's start code

// The main firmware starts with a jump and the interrupt vectors, each of which is a jump too
#define SMSC_KEYBOARD_FIRST_VECTOR 3
#define SMSC_KEYBOARD_VECTOR_COUNT 5
#define SMSC_KEYBOARD_VECTOR_SIZE  8
#define SMSC_KEYBOARD_JUMP         0x02 // With an address of two bytes, then zeros
#define SMSC_KEYBOARD_JUMP_SIZE    3

typedef struct SMSC_KEYBOARD_HEADER_ {
    LE_UINT16 CodeSize;
    LE_UINT16 CodeChecksum;
    UINT8 Code[SMSC_KEYBOARD_FIRST_VECTOR + SMSC_KEYBOARD_VECTOR_COUNT * SMSC_KEYBOARD_VECTOR_SIZE]; // Its start
} SMSC_KEYBOARD_HEADER;

// Restore previous packing rules
#pragma pack(pop)

// The size of the loader or the firmware at the offset, or 0 if there is none
UINT32 smscKeyboardFirmwareSize(RawAreaSearch & search, const UINT32 offset);
USTATUS parseSmscKeyboardFirmware(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                                  const UModelIndex & parent);

#endif // SMSC_KEYBOARD_FIRMWARE_H
