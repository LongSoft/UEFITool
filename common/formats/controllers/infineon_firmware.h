/* infineon_firmware.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The firmware of Infineon's USB-C controllers, alone or as a flash image with two of them.
 */

#ifndef INFINEON_FIRMWARE_H
#define INFINEON_FIRMWARE_H

#include "../../basetypes.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

struct ParserContext;
struct RawAreaSearch;
// Make sure we use right packing rules
#pragma pack(push, 1)

// The firmware has the address it starts at in front, and a footer some way behind it
#define INFINEON_FIRMWARE_SIGNATURE  0x00034946UL // FI
#define INFINEON_FIRMWARE_SIGNATURE2 0x05000600UL
#define INFINEON_FIRMWARE_SIGNATURE3 0x50445343UL // CSDP
#define INFINEON_FIRMWARE_MAX_SIZE   0x40000
#define INFINEON_CODE_OFFSET         0x500 // From the start of the firmware

typedef struct INFINEON_FIRMWARE_HEADER_ {
    LE_UINT32 Signature;
    LE_UINT32 Signature2;
    LE_UINT32 Unknown[8];
    LE_UINT32 Signature3;
    LE_UINT32 Unknown2[2];
    char Vendor[20];
} INFINEON_FIRMWARE_HEADER;

#define INFINEON_FOOTER_SIGNATURE 0x4946 // FI

typedef struct INFINEON_FIRMWARE_FOOTER_ {
    LE_UINT32 CodeStart;
    LE_UINT32 CodeSize;
    LE_UINT32 Unknown;
    LE_UINT32 Start;
    LE_UINT32 Size;
    LE_UINT32 Index;
    UINT8 Unknown2[62];
    LE_UINT16 Signature;
    LE_UINT32 Unknown3;
} INFINEON_FIRMWARE_FOOTER;

// A flash image has one of two sizes, which tells where its first firmware starts. Its footers stand at the end
#define INFINEON_FLASH_SIZE           0x40000
#define INFINEON_FLASH_FIRMWARE       0x1800
#define INFINEON_FLASH_SIZE_SMALL     0x20000
#define INFINEON_FLASH_FIRMWARE_SMALL 0x200
#define INFINEON_FLASH_FIRST_FOOTER   0x80 // From the end of the flash
#define INFINEON_FLASH_SECOND_FOOTER  0x180

// Restore previous packing rules
#pragma pack(pop)

// The size of the flash image at the offset, or 0 if there is none
UINT32 infineonFlashSize(RawAreaSearch & search, const UINT32 offset);
USTATUS parseInfineonFlash(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                           const UModelIndex & parent);

// The size of the firmware with the address in front of it at the offset, or 0 if there is none
UINT32 infineonFirmwareSize(RawAreaSearch & search, const UINT32 offset);
USTATUS parseInfineonFirmware(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                              const UModelIndex & parent);

#endif // INFINEON_FIRMWARE_H
