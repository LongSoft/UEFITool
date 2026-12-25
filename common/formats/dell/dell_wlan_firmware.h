/* dell_wlan_firmware.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The Wi-Fi firmware that Dell's firmware keeps packed with XZ.
 */

#ifndef DELL_WLAN_FIRMWARE_H
#define DELL_WLAN_FIRMWARE_H

#include "../../basetypes.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

struct ParserContext;
struct RawAreaSearch;

// Make sure we use right packing rules
#pragma pack(push, 1)

#define DELL_WLAN_FIRMWARE_SIGNATURE    0xDEADF00D // In front of every entry
#define DELL_WLAN_FIRMWARE_MAX_UNPACKED 0x1000000  // Far above what every entry known unpacks to

// An XZ stream follows the header, and the next entry follows the stream
typedef struct DELL_WLAN_FIRMWARE_HEADER_ {
    LE_UINT32 Signature;
    LE_UINT32 Unknown1;
    LE_UINT32 Unknown2;
    LE_UINT32 CompressedSize; // Of the XZ stream
    LE_UINT32 UncompressedSize;
} DELL_WLAN_FIRMWARE_HEADER;

// What Intel's firmware for Wi-Fi adapters starts with. A list of entries follows it, each with a type and a size
#define INTEL_WLAN_FIRMWARE_SIGNATURE 0x0A4C5749UL // IWL and a line end
typedef struct INTEL_WLAN_FIRMWARE_HEADER_ {
    LE_UINT32 Zero;
    LE_UINT32 Signature;
    CHAR8 Description[64]; // Filled up with zeros
    LE_UINT32 Version;
} INTEL_WLAN_FIRMWARE_HEADER;

// Restore previous packing rules
#pragma pack(pop)

// The size of the entry at the offset, or 0 if there is none
UINT32 dellWlanFirmwareSize(RawAreaSearch & search, const UINT32 offset);
USTATUS parseDellWlanFirmware(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                              const UModelIndex & parent);

#endif // DELL_WLAN_FIRMWARE_H
