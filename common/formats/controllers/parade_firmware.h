/* parade_firmware.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The firmware of Parade's USB4 retimers.
 */

#ifndef PARADE_FIRMWARE_H
#define PARADE_FIRMWARE_H

#include "../../basetypes.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

struct ParserContext;
struct RawAreaSearch;
// Make sure we use right packing rules
#pragma pack(push, 1)

// The code starts as the compiler starts every program of the controller, so the texts behind it tell it apart
#define PARADE_CODE_START     "\x78\xFF\xE4\xF6\xD8\xFD\x90\x08"
#define PARADE_TEXT_SIGNATURE 0x1F01AA55UL
#define PARADE_TEXT_OFFSET    0x7000
#define PARADE_CHIP_PREFIX    "PS"
#define PARADE_FIRMWARE_SIZE  0xE000

typedef struct PARADE_TEXTS_ {
    LE_UINT32 Signature;
    char Customer[0x14]; // The texts end with a zero byte
    char Vendor[7];      // PAR
    char Loader[0x1E];
    char Project[0x43]; // Starts with the name of the chip
} PARADE_TEXTS;

// Restore previous packing rules
#pragma pack(pop)

// The size of the firmware at the offset, or 0 if there is none
UINT32 paradeFirmwareSize(RawAreaSearch & search, const UINT32 offset);
USTATUS parseParadeFirmware(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                            const UModelIndex & parent);

#endif // PARADE_FIRMWARE_H
