/* ene_firmware.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 ENE's firmware of embedded controllers.
 */

#ifndef ENE_FIRMWARE_H
#define ENE_FIRMWARE_H

#include "../../basetypes.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

struct ParserContext;
struct RawAreaSearch;
// Make sure we use right packing rules
#pragma pack(push, 1)

// The code for an 8051 has a header at a fixed place of its boot code
#define ENE_HEADER_SIGNATURE 0x0000FFFFUL
#define ENE_HEADER_OFFSET    0xF80
#define ENE_CHIP_FAMILY_SIZE 4
#define ENE_FIRMWARE_JUMP    0x02 // The first byte of the code
#define ENE_HARU_JUMP        0x80
#define ENE_DATE_CENTURY     0x20 // The first byte of a date, in BCD

typedef struct ENE_HEADER_ {
    LE_UINT32 Signature;
    UINT8 Version; // BCD
    UINT8 Date[4]; // BCD, the year in the first two bytes
    char ChipFamily[ENE_CHIP_FAMILY_SIZE];
} ENE_HEADER;

// The firmware of one controller has its name at the start instead of the chip family in the header
#define ENE_HARU_NAME "ENE Haru"

typedef struct ENE_HARU_HEADER_ {
    UINT8 Code[4];
    UINT8 Date[4]; // BCD, the year in the first two bytes
    char Name[8];
} ENE_HARU_HEADER;

#define ENE_FIRMWARE_SIZE       0x20000
#define ENE_FIRMWARE_SIZE_LARGE 0x28000

// MSI signs the firmware of the larger size, and keeps the key in a file of the image
#define MSI_ENE_SIGNED_SIZE      0x27C00
#define MSI_ENE_SIGNATURE_OFFSET 0x27F00
#define MSI_ENE_SIGNATURE_SIZE   0x100
#define MSI_ENE_KEY_OFFSET       0x74 // From the start of the file

// Restore previous packing rules
#pragma pack(pop)

// The size of the firmware at the offset, or 0 if there is none
UINT32 eneFirmwareSize(RawAreaSearch & search, const UINT32 offset);
USTATUS parseEneFirmware(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                         const UModelIndex & parent);

// Verifies MSI's signatures once the image is parsed, as the file with the key can stand behind the firmware
void verifyEneFirmware(ParserContext & context);

#endif // ENE_FIRMWARE_H
