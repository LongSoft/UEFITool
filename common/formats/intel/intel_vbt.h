/* intel_vbt.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Intel's video BIOS tables (VBT).
 */

#ifndef INTEL_VBT_H
#define INTEL_VBT_H

#include "../../basetypes.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"
#include "../../ustring.h"

struct ParserContext;
struct RawAreaSearch;

// Make sure we use right packing rules
#pragma pack(push, 1)

// The table with the settings of the board's displays, which Intel's video BIOS and graphics drivers read. Its
// data have a signature and a size of their own, and start with a text on the build of the video BIOS
#define VIDEO_BIOS_TABLE_SIGNATURE      0x54425624 // $VBT
#define VIDEO_BIOS_TABLE_DATA_SIGNATURE "BIOS_DATA_BLOCK "
#define VIDEO_BIOS_TABLE_BUILD          "Build Number" // With a colon and the build behind it

// Older Phoenix firmware keeps the table in a block of 1000h bytes, behind a header with its name. The checksum
// of the table makes the whole block add up to 0
#define VIDEO_BIOS_TABLE_BLOCK_SIGNATURE 0x9750F6F0
#define VIDEO_BIOS_TABLE_BLOCK_NAME      "VBT"
#define VIDEO_BIOS_TABLE_BLOCK_SIZE      0x1000

typedef struct VIDEO_BIOS_TABLE_BLOCK_HEADER_ {
    LE_UINT32 Signature;
    UINT8 Unknown[12];
    char Name[16]; // Filled up with zeros
} VIDEO_BIOS_TABLE_BLOCK_HEADER;

// The header's version counts in hundredths
#define VBT_VERSION_MINORS 100
typedef struct VIDEO_BIOS_TABLE_HEADER_ {
    LE_UINT32 Signature;
    char Platform[16];
    LE_UINT16 Version; // In hundredths: 100 stands for 1.00
    LE_UINT16 HeaderSize;
    LE_UINT16 TableSize;
    UINT8 Checksum; // Makes the table add up to 0, but many tables were changed without updating it
    UINT8 Reserved;
    LE_UINT32 DataOffset;
    LE_UINT32 Reserved1[4];
} VIDEO_BIOS_TABLE_HEADER;

typedef struct VIDEO_BIOS_TABLE_DATA_ {
    char Signature[16];
    LE_UINT16 Version;
    LE_UINT16 HeaderSize;
    LE_UINT16 Size;
} VIDEO_BIOS_TABLE_DATA;

// Restore previous packing rules
#pragma pack(pop)

// The size of the table, or of the block it lies in, at the offset, or 0 if there is none
UINT32 intelVbtSize(RawAreaSearch & search, const UINT32 offset);
USTATUS parseIntelVbt(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                      const UModelIndex & parent);

// Finds the first table in the data of a video BIOS, with the name of its platform
bool findIntelVbt(const UByteArray & data, UINT32 & offset, UString & platform);

#endif // INTEL_VBT_H
