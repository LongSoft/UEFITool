/* ami_firmware_id.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The firmware ID of AMI firmware, with its version and build time.
 */

#ifndef AMI_FIRMWARE_ID_H
#define AMI_FIRMWARE_ID_H

#include "../../basetypes.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

struct ParserContext;
struct RawAreaSearch;

#define AMI_FIRMWARE_ID_SIGNATURE 0x44494624 // $FID

// Make sure we use right packing rules
#pragma pack(push, 1)

// Digits with a zero behind them, unless they fill the field
#define AMI_FIRMWARE_ID_VERSION_SIZE 3

typedef struct AMI_FIRMWARE_ID_HEADER_ {
    LE_UINT32 Signature;
    UINT8 Version;
    LE_UINT16 Size; // Of the whole structure
    CHAR8 Tag[9];
    EFI_GUID Guid;
    CHAR8 CoreMajorVersion[AMI_FIRMWARE_ID_VERSION_SIZE];
    CHAR8 CoreMinorVersion[AMI_FIRMWARE_ID_VERSION_SIZE];
    CHAR8 ProjectMajorVersion[AMI_FIRMWARE_ID_VERSION_SIZE];
    CHAR8 ProjectMinorVersion[AMI_FIRMWARE_ID_VERSION_SIZE];
} AMI_FIRMWARE_ID_HEADER;

// Only in the larger one of the two kinds of version 3
#define AMI_FIRMWARE_ID_VENDOR_VERSION_SIZE 19

typedef struct AMI_FIRMWARE_ID_TIME_ {
    LE_UINT16 Year;
    UINT8 Month;
    UINT8 Day;
    UINT8 Hour;
    UINT8 Minute;
    UINT8 Second;
} AMI_FIRMWARE_ID_TIME;

// What the headers of the ACPI tables say
typedef struct AMI_FIRMWARE_ID_ACPI_ {
    LE_UINT16 SignOnString; // Its number, always FFFFh
    CHAR8 OemId[6];
    CHAR8 OemTableId[8];
} AMI_FIRMWARE_ID_ACPI;

// What Microsoft's MSDM ACPI table holds, a Windows product key. All bytes behind the size are FFh
// without one
typedef struct AMI_FIRMWARE_ID_LICENSE_ {
    LE_UINT32 DataSize;
    UINT8 DataHeader[20];
    CHAR8 ProductKey[29];
} AMI_FIRMWARE_ID_LICENSE;

// Restore previous packing rules
#pragma pack(pop)

// The size of the firmware ID at the offset, or 0 if there is none of a known kind
UINT32 amiFirmwareIdSize(RawAreaSearch & search, const UINT32 offset);
USTATUS parseAmiFirmwareId(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                           const UModelIndex & parent);

#endif // AMI_FIRMWARE_ID_H
