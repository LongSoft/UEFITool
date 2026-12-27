/* intel_thunderbolt_firmware.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The firmware of Intel's Thunderbolt controllers, as their own flash chip and update packages hold it.
 */

#ifndef INTEL_THUNDERBOLT_FIRMWARE_H
#define INTEL_THUNDERBOLT_FIRMWARE_H

#include "../../basetypes.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

struct ParserContext;
struct RawAreaSearch;

// Most parts have a label in front, a name in these bytes that spaces and FFh fill up
#define THUNDERBOLT_LABEL_SIZE 0x10
// The label of the DROM is the only one at a fixed place
#define THUNDERBOLT_LABEL_VALUE  0x4D4F5244UL // "DROM"
#define THUNDERBOLT_LABEL_OFFSET 0x200

// The labels stand at multiples of this, and those of the signature in the first megabyte
#define THUNDERBOLT_LABEL_ALIGNMENT 0x100
#define THUNDERBOLT_MAX_SIZE        0x100000
#define THUNDERBOLT_HEADER_LABEL    0x20535343UL // "CSS "
#define THUNDERBOLT_KEY_LABEL       0x2B415352UL // "RSA+"
#define THUNDERBOLT_SIGNATURE_LABEL 0x20434553UL // "SEC "
#define THUNDERBOLT_LIST_LABEL      0x70696B73UL // "skip"
#define THUNDERBOLT_LIST_LABEL2     0x50494B53UL // "SKIP"

// Make sure we use right packing rules
#pragma pack(push, 1)

typedef struct INTEL_THUNDERBOLT_HEADER_ {
    LE_UINT16 Size;
    UINT8 Sections; // A bit for each one that exists
    LE_UINT16 FirstSection;
    LE_UINT16 DeviceId; // On the PCI bus
    UINT8 Unknown7[2];
    UINT8 VersionMinor; // Both in decimal digits
    UINT8 VersionMajor;
    UINT8 UnknownB[5];
    UINT8 Kind;
    UINT8 Unknown11[0x34];
    UINT8 FlashSize; // In the lowest three bits
    UINT8 Unknown46[0x2F];
    LE_UINT32 ArcParameters; // Offsets from the start of the firmware
    UINT8 Unknown79[0x95];
    LE_UINT32 Drom;
} INTEL_THUNDERBOLT_HEADER;

#define THUNDERBOLT_KIND_HOST       0x02
#define THUNDERBOLT_FLASH_SIZE_MASK 0x07
#define THUNDERBOLT_FLASH_SIZE_UNIT 0x20000 // Doubled as often as the field says

// The DROM describes the board. Its entries follow the header, and in all but the third revision the numbers of
// the board stand in between
typedef struct INTEL_THUNDERBOLT_DROM_ {
    UINT8 NumberCrc8; // Of the unit's number
    UINT8 Number[8];  // Tells one unit from another, so it isn't shown
    LE_UINT32 DataCrc32c;
    UINT8 Revision;     // The data start here
    LE_UINT16 DataSize; // In the lowest 12 bits
} INTEL_THUNDERBOLT_DROM;

typedef struct INTEL_THUNDERBOLT_DROM_BOARD_ {
    LE_UINT16 VendorId;
    LE_UINT16 ModelId;
    UINT8 Unknown[2];
} INTEL_THUNDERBOLT_DROM_BOARD;

#define THUNDERBOLT_DROM_SIZE_MASK     0x0FFF
#define THUNDERBOLT_DROM_USB4_REVISION 3 // Has the numbers in an entry

typedef struct INTEL_THUNDERBOLT_DROM_ENTRY_ {
    UINT8 Size; // With these two bytes
    UINT8 Kind;
} INTEL_THUNDERBOLT_DROM_ENTRY;

#define THUNDERBOLT_DROM_ENTRY_PORT       0x80
#define THUNDERBOLT_DROM_ENTRY_INDEX_MASK 0x3F
#define THUNDERBOLT_DROM_VENDOR_NAME      1
#define THUNDERBOLT_DROM_MODEL_NAME       2
#define THUNDERBOLT_DROM_PRODUCT          9

// The start of the entry with the numbers
typedef struct INTEL_THUNDERBOLT_DROM_PRODUCT_ {
    LE_UINT16 Usb4Version;
    INTEL_THUNDERBOLT_DROM_BOARD Board;
} INTEL_THUNDERBOLT_DROM_PRODUCT;

// The header of the signature, behind its label and a count of the words in it. All sizes are in words of four
// bytes
#define THUNDERBOLT_SIGNED_TYPE     6
#define THUNDERBOLT_SIGNED_VENDOR   0x8086
#define THUNDERBOLT_FIRST_PLACES    20
#define THUNDERBOLT_MAX_LIST_PLACES 0x200 // In the second list. Real firmware has up to 94

typedef struct INTEL_THUNDERBOLT_SIGNED_HEADER_ {
    LE_UINT32 Type;
    LE_UINT32 HeaderSize; // With the key and the signature
    LE_UINT32 HeaderVersion;
    LE_UINT32 ModuleId;
    LE_UINT32 VendorId;
    LE_UINT32 Date; // In decimal digits, 20180213h
    LE_UINT32 Size; // Of the signed part, with the size of the header added
    LE_UINT32 KeySize;
    LE_UINT32 ModulusSize;
    LE_UINT32 ExponentSize;
    LE_UINT32 Unknown;
    LE_UINT32 PlaceCount; // The first list of places that the signature leaves out
    LE_UINT32 Places[THUNDERBOLT_FIRST_PLACES];
} INTEL_THUNDERBOLT_SIGNED_HEADER;

// An entry of both lists: an offset from the start of the firmware, and a size in the highest byte
#define THUNDERBOLT_PLACE_OFFSET_MASK 0x00FFFFFF
#define THUNDERBOLT_PLACE_SIZE_SHIFT  24

// Restore previous packing rules
#pragma pack(pop)

// The size of the signed part of the firmware at the offset, or 0 if there is none
UINT32 intelThunderboltFirmwareSize(RawAreaSearch & search, const UINT32 offset);
USTATUS parseIntelThunderboltFirmware(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                                      const UModelIndex & parent);

#endif // INTEL_THUNDERBOLT_FIRMWARE_H
