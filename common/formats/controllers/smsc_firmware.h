/* smsc_firmware.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 SMSC's signed firmware of embedded controllers.
 */

#ifndef SMSC_FIRMWARE_H
#define SMSC_FIRMWARE_H

#include "../../basetypes.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

struct ParserContext;
struct RawAreaSearch;
// Make sure we use right packing rules
#pragma pack(push, 1)

#define SMSC_FIRMWARE_SIGNATURE 0x534D5343UL // "SMSC", stored as "CSMS"
#define SMSC_FIRMWARE_VERSION   0            // The only one known
#define SMSC_CODE_BLOCK_SIZE    64
#define SMSC_KEY_SIZE           0x100

// The code follows the header, and its signature follows the code. The key and both signatures are little-endian
typedef struct SMSC_FIRMWARE_HEADER_ {
    LE_UINT32 Signature;
    UINT8 Version;
    UINT8 Flags[3];
    LE_UINT32 LoadAddress;
    LE_UINT32 EntryPoint;
    LE_UINT16 CodeBlocks; // Of SMSC_CODE_BLOCK_SIZE bytes
    LE_UINT16 Unknown;
    LE_UINT32 CodeOffset;
    LE_UINT32 Unknown2[2];
    LE_UINT32 Exponent;
    LE_UINT32 Unknown3[3];
    UINT8 Modulus[SMSC_KEY_SIZE];
    LE_UINT32 Unknown4[4];
    UINT8 HeaderSignature[SMSC_KEY_SIZE];
} SMSC_FIRMWARE_HEADER;

// Restore previous packing rules
#pragma pack(pop)

// The size of the firmware with its signature at the offset, or 0 if there is none
UINT32 smscFirmwareSize(RawAreaSearch & search, const UINT32 offset);
USTATUS parseSmscFirmware(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                          const UModelIndex & parent);

#endif // SMSC_FIRMWARE_H
