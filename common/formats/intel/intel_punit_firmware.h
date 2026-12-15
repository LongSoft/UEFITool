/* intel_punit_firmware.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.
 The firmware of the power unit (P-unit) of Intel's Cedarview processors: 8051 code in pages of 1 KB and a
 trailer with its version.
 */

#ifndef INTEL_PUNIT_FIRMWARE_H
#define INTEL_PUNIT_FIRMWARE_H

#include "../../basetypes.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

struct ParserContext;
struct RawAreaSearch;

// The first page stays at 0, and the others are loaded into the window that follows it one at a time. The
// trailer follows the last of them
#define PUNIT_PAGE_SIZE      0x400
#define PUNIT_CODE_PAGES     11
#define PUNIT_TRAILER_OFFSET (PUNIT_CODE_PAGES * PUNIT_PAGE_SIZE)
#define PUNIT_OVERLAY_START  PUNIT_PAGE_SIZE

// The first instruction of the code, an AJMP to the reset code
#define PUNIT_RESET_JUMP 0x01

// The trailer starts with its own size, big-endian, and a word nothing tells the meaning of. Then come a
// colon, the title, zeros, and texts: the version, a colon, the date, a zero, a colon, the time, a zero, and
// a semicolon at its end
#define PUNIT_TITLE              "Intel Cedarview Microcode Version "
#define PUNIT_CHIP               "Cedarview"
#define PUNIT_TITLE_OFFSET       5
#define PUNIT_TITLE_VALUE        0x746E493AUL // ":Int", the colon in front of the title
#define PUNIT_TITLE_VALUE_OFFSET (PUNIT_TRAILER_OFFSET + PUNIT_TITLE_OFFSET - 1)
#define PUNIT_FIELD_SEPARATOR    ':'
#define PUNIT_TRAILER_END        ';'

// The size of the firmware at the offset, or 0 if there is none
UINT32 intelPunitFirmwareSize(RawAreaSearch & search, const UINT32 offset);
USTATUS parseIntelPunitFirmware(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                                const UModelIndex & parent);

#endif // INTEL_PUNIT_FIRMWARE_H
