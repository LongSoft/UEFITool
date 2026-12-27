/* insyde_keyboard_firmware.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The firmware of keyboard controllers in laptops with Insyde's BIOS, in two blocks.
 */

#ifndef INSYDE_KEYBOARD_FIRMWARE_H
#define INSYDE_KEYBOARD_FIRMWARE_H

#include "../../basetypes.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

struct ParserContext;
struct RawAreaSearch;
// Make sure we use right packing rules
#pragma pack(push, 1)

// The first block. The second ID comes with any value in its top byte
#define KEYBOARD_FIRMWARE_SIGNATURE       0x00001678UL
#define KEYBOARD_FIRMWARE_SIGNATURE2      0x00008761UL
#define KEYBOARD_FIRMWARE_SIGNATURE2_MASK 0x00FFFFFFUL
#define KEYBOARD_FIRMWARE_PROJECT_SIZE    12 // "$ML0W.02.ML$"

typedef struct KEYBOARD_FIRMWARE_HEADER_ {
    LE_UINT32 Signature;
    LE_UINT32 Flags;
    UINT8 Unknown[16];
    LE_UINT32 CodeWords; // Size of the code in 16-bit words
    UINT8 Unknown2[36];
    LE_UINT32 HeaderChecksum; // Sum of the bytes in front of it
    LE_UINT32 CodeChecksum;   // Sum of the bytes of the code
    UINT8 Unknown3[8];
    char Project[16];
    char Version[160];
} KEYBOARD_FIRMWARE_HEADER;

// The second block. Its code has a checksum, and keyboard tables without one stand behind it. The checksum makes
// the bytes from the field in front of the size up to the end of the code sum to zero
#define INSYDE_KEYBOARD_SIGNATURE       0x00004E49UL // IN
#define INSYDE_KEYBOARD_MAX_TABLES_SIZE 0x1000
#define INSYDE_KEYBOARD_BLANK_SIZE      0x200 // The tables end in front of as many blank bytes

typedef struct INSYDE_KEYBOARD_HEADER_ {
    LE_UINT32 Signature;
    LE_UINT32 Unknown;
    LE_UINT16 Zero;
    LE_UINT32 Size; // Of the header and the code
    LE_UINT16 Unknown2;
    LE_UINT16 One;
    UINT8 Checksum;
    UINT8 Unknown3;
    LE_UINT16 Four;
} INSYDE_KEYBOARD_HEADER;

// Restore previous packing rules
#pragma pack(pop)

// The size of the first block at the offset, or 0 if there is none
UINT32 keyboardFirmwareSize(RawAreaSearch & search, const UINT32 offset);
USTATUS parseKeyboardFirmware(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                              const UModelIndex & parent);

// The size of the second block with the tables behind it at the offset, or 0 if there is none
UINT32 insydeKeyboardBlockSize(RawAreaSearch & search, const UINT32 offset);
USTATUS parseInsydeKeyboardBlock(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                                 const UModelIndex & parent);

#endif // INSYDE_KEYBOARD_FIRMWARE_H
