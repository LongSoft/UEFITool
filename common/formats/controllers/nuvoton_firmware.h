/* nuvoton_firmware.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Nuvoton's firmware of embedded controllers.
 */

#ifndef NUVOTON_FIRMWARE_H
#define NUVOTON_FIRMWARE_H

#include "../../basetypes.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

struct ParserContext;
struct RawAreaSearch;
// Make sure we use right packing rules
#pragma pack(push, 1)

// The controller loads its firmware by this header. Checksums are optional
#define NUVOTON_FIRMWARE_SIGNATURE 0x2A3B4D5EUL
#define NUVOTON_TYPE_CHECKED       0xAB1E
#define NUVOTON_TYPE_UNCHECKED     0x54E1
#define NUVOTON_MIN_CODE_SIZE      0x1000

typedef struct NUVOTON_FIRMWARE_HEADER_ {
    LE_UINT32 Signature;
    LE_UINT16 Type;
    UINT8 SpiClock;
    UINT8 ReadMode;
    UINT8 UseChecksums;
    LE_UINT32 LoadAddress;
    LE_UINT32 EntryPoint;
    LE_UINT32 CheckedStart; // The first and the last byte the checksum covers, from the end of the header on
    LE_UINT32 CheckedEnd;
    LE_UINT32 CodeSize;
    UINT8 Reserved[0x1B];
    LE_UINT32 HeaderChecksum; // Covers the header up to here
    LE_UINT32 CodeChecksum;
} NUVOTON_FIRMWARE_HEADER;

// Newer controllers have a header with another layout, of one of two sizes. What follows these fields isn't known
#define NUVOTON_VERSION_SMALL     0xB09
#define NUVOTON_HEADER_SIZE_SMALL 0xC0
#define NUVOTON_VERSION_LARGE     0xB0C
#define NUVOTON_HEADER_SIZE_LARGE 0x120

typedef struct NUVOTON_NEW_HEADER_ {
    LE_UINT32 Signature;
    LE_UINT32 Version;
    LE_UINT32 LoadAddress;
    LE_UINT32 EntryPoint;
    LE_UINT32 CodeSize;
} NUVOTON_NEW_HEADER;

// Firmware made with ChromeOS's sources has its version at this place of the code
#define CHROME_EC_VERSION_OFFSET     0x140
#define CHROME_EC_VERSION_SIGNATURE  0xCE778899UL
#define CHROME_EC_VERSION_SIGNATURE2 0xCEAABBDDUL

typedef struct CHROME_EC_VERSION_ {
    LE_UINT32 Signature;
    char Version[32];
    LE_UINT32 Size;
    LE_UINT32 Unknown;
    LE_UINT32 Signature2;
} CHROME_EC_VERSION;

// Restore previous packing rules
#pragma pack(pop)

// The size of the firmware at the offset, or 0 if there is none
UINT32 nuvotonFirmwareSize(RawAreaSearch & search, const UINT32 offset);
USTATUS parseNuvotonFirmware(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                             const UModelIndex & parent);

#endif // NUVOTON_FIRMWARE_H
