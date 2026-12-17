/* amd_chipset_firmware.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The firmware of AMD's chipsets and of the controllers in them.
 */

#ifndef AMD_CHIPSET_FIRMWARE_H
#define AMD_CHIPSET_FIRMWARE_H

#include "../../basetypes.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

struct ParserContext;
struct RawAreaSearch;
// Make sure we use right packing rules
#pragma pack(push, 1)

// The IMC is the embedded controller in older chipsets. Its firmware has a marker, then a text with the chip, the
// date and the revision, and the sum of all its bytes is zero
#define AMD_IMC_SIGNATURE     0x444D415FUL // _AMD, the first bytes of the marker
#define AMD_IMC_MARKER        "_AMD_IMC_C"
#define AMD_IMC_MARKER_OFFSET 0x2000
#define AMD_IMC_TEXT_OFFSET   0x200C
#define AMD_IMC_TEXT_SIZE     0x40
#define AMD_IMC_SIZE          0x10000

// The firmware of the USB controller in older chipsets. Newer ones of these have another part in front, which has
// no size of its own
#define AMD_XHCI_SIGNATURE       0xC36E0469UL // At the offset the header states
#define AMD_XHCI_SIGNATURE2      0xC96F       // Behind the first one
#define AMD_XHCI_MAGIC           0x55AA
#define AMD_XHCI_OFFSET          0x0E
#define AMD_XHCI_OFFSET2         0x18
#define AMD_XHCI_CODE_OFFSET     0x10 // From the signature
#define AMD_XHCI_FIRST_PART      0x00F80780UL
#define AMD_XHCI_FIRST_PART_SIZE 0x8000

typedef struct AMD_XHCI_HEADER_ {
    LE_UINT16 Magic;
    LE_UINT16 SignatureOffset;
    LE_UINT16 Unknown[2];
    LE_UINT16 CodeSize;
    LE_UINT16 Unknown2[2];
} AMD_XHCI_HEADER;

// The firmware of desktop chipsets has one of two sizes. The checksum is the sum of the bytes of the code
#define AMD_PROMONTORY_SIGNATURE  0x5F54505FUL // _PT_
#define AMD_PROMONTORY_SIZE       0x1C00C
#define AMD_PROMONTORY_CODE_SIZE  0x1C000
#define AMD_PROMONTORY_SIZE2      0x2004C
#define AMD_PROMONTORY_CODE_SIZE2 0x20000
#define AMD_PROMONTORY_SUFFIX     "_FW"

typedef struct AMD_PROMONTORY_HEADER_ {
    LE_UINT32 Signature;
    LE_UINT32 Size;
    LE_UINT32 Checksum;
    UINT8 Unknown[0x80]; // The checksum covers the code from here on
    UINT8 Date[3];       // BCD, the year first
    UINT8 Unknown2[4];
    char Chip[5]; // "3306B_FW"
    char ChipSuffix[3];
} AMD_PROMONTORY_HEADER;

// Restore previous packing rules
#pragma pack(pop)

// The size of the firmware of the IMC at the offset, or 0 if there is none
UINT32 amdImcFirmwareSize(RawAreaSearch & search, const UINT32 offset);
USTATUS parseAmdImcFirmware(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                            const UModelIndex & parent);

// The size of the part of the USB controller that states its size at the offset, or 0 if there is none
UINT32 amdXhciFirmwareSize(RawAreaSearch & search, const UINT32 offset);
USTATUS parseAmdXhciFirmware(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                             const UModelIndex & parent);

// The size of the same with the other part in front
UINT32 amdXhciPartsSize(RawAreaSearch & search, const UINT32 offset);
USTATUS parseAmdXhciParts(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                          const UModelIndex & parent);

// The size of the firmware of a desktop chipset at the offset, or 0 if there is none
UINT32 amdPromontoryFirmwareSize(RawAreaSearch & search, const UINT32 offset);
USTATUS parseAmdPromontoryFirmware(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                                   const UModelIndex & parent);

#endif // AMD_CHIPSET_FIRMWARE_H
