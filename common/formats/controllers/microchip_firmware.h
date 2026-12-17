/* microchip_firmware.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Microchip's firmware of embedded controllers.
 */

#ifndef MICROCHIP_FIRMWARE_H
#define MICROCHIP_FIRMWARE_H

#include "../../basetypes.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

struct ParserContext;
struct RawAreaSearch;
// Make sure we use right packing rules
#pragma pack(push, 1)

#define MICROCHIP_FIRMWARE_SIGNATURE 0x4D434850UL // "MCHP", stored as "PHCM"
#define MICROCHIP_MAX_VERSION        3
#define MICROCHIP_LARGE_VERSION      2    // From here on with larger blocks and hashes
#define MICROCHIP_FLAG_ENCRYPTED     0x80 // In the second byte of the flags
#define MICROCHIP_FLAG_OTHER_HASHES  0x40

// Microchip bought SMSC, and its firmware starts with the same fields. What follows them and the code depends on
// the version and on where the code starts
typedef struct MICROCHIP_FIRMWARE_HEADER_ {
    LE_UINT32 Signature;
    UINT8 Version;
    UINT8 Flags[3];
    LE_UINT32 LoadAddress;
    LE_UINT32 EntryPoint;
    LE_UINT16 CodeBlocks;
    LE_UINT16 Unknown;
    LE_UINT32 CodeOffset;
} MICROCHIP_FIRMWARE_HEADER;

#define MICROCHIP_BLOCK_SIZE       64
#define MICROCHIP_LARGE_BLOCK_SIZE 128

#define MICROCHIP_CODE_OFFSET_CHECKSUM 0x40 // Version 0 with nothing but a checksum behind the code
#define MICROCHIP_CODE_OFFSET_0        0x80
#define MICROCHIP_CODE_OFFSET_1        0xC0
#define MICROCHIP_CODE_OFFSET_2        0x140 // Version 3 has it too
#define MICROCHIP_CODE_OFFSET_3        0x180

// The hash of the header covers the bytes in front of it. Version 3 has a key and a signature in the header
#define MICROCHIP_HEADER_HASH       0x40
#define MICROCHIP_LARGE_HEADER_HASH 0xB0
#define MICROCHIP_KEY               0x50
#define MICROCHIP_HEADER_SIGNATURE  0xE0

// From the end of the code. The hash of the code covers what stands in between too
#define MICROCHIP_CODE_HASH_PLAIN     0
#define MICROCHIP_CODE_HASH_ENCRYPTED 0x40 // Behind a public key, in version 1 always
#define MICROCHIP_CODE_HASH_2         0xE0
#define MICROCHIP_CODE_HASH_3         0x160

// Restore previous packing rules
#pragma pack(pop)

// The size of the firmware with its checksum, or its hashes and signatures at the offset, or 0 if there is none
UINT32 microchipFirmwareSize(RawAreaSearch & search, const UINT32 offset);
USTATUS parseMicrochipFirmware(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                               const UModelIndex & parent);

#endif // MICROCHIP_FIRMWARE_H
