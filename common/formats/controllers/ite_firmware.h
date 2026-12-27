/* ite_firmware.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 ITE's firmware of embedded controllers and Super I/O chips.
 */

#ifndef ITE_FIRMWARE_H
#define ITE_FIRMWARE_H

#include "../../basetypes.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

struct ParserContext;
struct RawAreaSearch;
// Make sure we use right packing rules
#pragma pack(push, 1)

// The marker stands behind the reset vector of the code for an 8051, or behind the jump table of newer firmware.
// Most firmware has its name behind the marker
#define ITE_MARKER_SIGNATURE    0xA5A5A5A5UL
#define ITE_MARKER_SIGNATURE2   0xA5A5
#define ITE_MARKER_SIGNATURE3   0x1285
#define ITE_MARKER_SIGNATURE3_2 0x3087
#define ITE_MARKER_SIGNATURE4   0xAA
#define ITE_MARKER_SIGNATURE5   0x5555
#define ITE_MARKER_OFFSET       0x40
#define ITE_MARKER_OFFSET2      0x80 // Behind the jump table
#define ITE_NAME_SIZE           32
#define ITE_LONG_NAME_SIZE      64 // Without a header behind it

typedef struct ITE_MARKER_ {
    LE_UINT32 Signature;
    LE_UINT16 Signature2;
    LE_UINT16 Unknown;
    LE_UINT16 Signature3;
    LE_UINT16 Unknown2;
    UINT8 Signature4;
    UINT8 Unknown3;
    LE_UINT16 Signature5;
} ITE_MARKER;

#define ITE_JUMP_TABLE_ENTRY_START 0x48 // The first byte of every entry
#define ITE_JUMP_TABLE_MIN_ENTRIES 8

// Newer firmware has a header behind the name. With a code offset of 0 a signature follows the code of this
// firmware. The header of a loader has the offset of the code it loads instead, which is where the loader ends
#define ITE_CODE_HEADER_SIGNATURE 0x5AA5C33CUL
#define ITE_CODE_HEADER_OFFSET    (sizeof(ITE_MARKER) + ITE_NAME_SIZE) // From the start of the marker
#define ITE_TYPE_RSA_4096         2 // All other types have an RSA-2048 signature
#define ITE_RSA_2048_SIZE         0x100
#define ITE_RSA_4096_SIZE         0x200

typedef struct ITE_CODE_HEADER_ {
    LE_UINT32 Signature;
    LE_UINT32 Type;
    LE_UINT32 CodeOffset;
    LE_UINT32 CodeSize;
    LE_UINT32 SignatureSize; // In the header of a loader it is the offset of the signature
} ITE_CODE_HEADER;

// Older firmware doesn't state its size. The controller maps its code in banks of this size
#define ITE_BANK_SIZE 0x8000

// The record that names the chip. It stands somewhere in the code, or at the start of a bank behind blank ones
#define ITE_CHIP_RECORD_SIGNATURE "$JIG$"
#define ITE_CHIP_RECORD_VENDOR    'I'
#define ITE_CHIP_RECORD_NAME      "IT" // What the name of every chip starts with

typedef struct ITE_CHIP_RECORD_ {
    char Signature[5];
    UINT8 Unknown;
    char Vendor;
    char Chip[8];
    UINT8 Unknown2;
} ITE_CHIP_RECORD;

// Firmware of other chips can be compiled into the code of such firmware. Only what starts at a multiple of this
// size, from the start of the firmware, stands behind it
#define ITE_FIRMWARE_ALIGNMENT     0x1000
#define ITE_MAX_INNER_FIRMWARE     16
#define ITE_MIN_SIZE_BEHIND_MARKER 0x100 // The start can look like something else

// Restore previous packing rules
#pragma pack(pop)

// The size of the firmware at the offset, or 0 if there is none
UINT32 iteFirmwareSize(RawAreaSearch & search, const UINT32 offset);
USTATUS parseIteFirmware(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                         const UModelIndex & parent);

#endif // ITE_FIRMWARE_H
