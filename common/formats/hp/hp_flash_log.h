/* hp_flash_log.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 HP's log of BIOS updates.
 */

#ifndef HP_FLASH_LOG_H
#define HP_FLASH_LOG_H

#include "../../basetypes.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

struct ParserContext;
struct RawAreaSearch;

// Make sure we use right packing rules
#pragma pack(push, 1)

#define HP_FLASH_LOG_VALUE        0x534C4624UL // $FLS, the start of the marker
#define HP_FLASH_LOG_MARKER       "$FLSHLOG"
#define HP_FLASH_LOG_MARKER_SIZE  8
#define HP_FLASH_LOG_RECORD_START 0xAA
#define HP_FLASH_LOG_RECORD_END   0xEE

// The types of records that the info shows
#define HP_FLASH_LOG_UPDATE_END 0x1001 // With an HP_FLASH_LOG_TIME
#define HP_FLASH_LOG_FILE       0x1084 // The name of the new BIOS
#define HP_FLASH_LOG_BIOS       0x1085 // The old and the new version
#define HP_FLASH_LOG_FIRMWARE   0x1180 // The same on boards that name no file

typedef struct HP_FLASH_LOG_HEADER_ {
    char Marker[HP_FLASH_LOG_MARKER_SIZE];
    LE_UINT16 Version;
    LE_UINT16 Size;  // Of the room for the log with this header, which ends its page
    LE_UINT32 Blank; // FFFFFFFFh
} HP_FLASH_LOG_HEADER;

// The data follow, and a byte HP_FLASH_LOG_RECORD_END ends the record
typedef struct HP_FLASH_LOG_RECORD_ {
    UINT8 Start;
    UINT8 Size; // Of the whole record
    LE_UINT16 Type;
} HP_FLASH_LOG_RECORD;

// All of it BCD
typedef struct HP_FLASH_LOG_TIME_ {
    UINT8 Century;
    UINT8 Year;
    UINT8 Month;
    UINT8 Day;
    UINT8 Hour;
    UINT8 Minute;
    UINT8 Second;
} HP_FLASH_LOG_TIME;

// Restore previous packing rules
#pragma pack(pop)

// The size of the log at the offset, or 0 if there is none
UINT32 hpFlashLogSize(RawAreaSearch & search, const UINT32 offset);
USTATUS parseHpFlashLog(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                        const UModelIndex & parent);

#endif // HP_FLASH_LOG_H
