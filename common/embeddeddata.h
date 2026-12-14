/* embeddeddata.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The layouts of option ROMs and pictures, which tell their own size wherever they lie.
 */

#ifndef EMBEDDEDDATA_H
#define EMBEDDEDDATA_H

#include "basetypes.h"
#include "bytereader.h"
#include "ubytearray.h"
#include "ustring.h"

// Make sure we use right packing rules
#pragma pack(push, 1)

// A PCI expansion ROM image starts with 55 AA and keeps the offset of its PCI data structure at 18h. That one
// starts with "PCIR" and keeps the device's base class at 0Fh, 03h for a display controller
#define PCI_EXPANSION_ROM_SIGNATURE          0xAA55
#define PCI_EXPANSION_ROM_PCIR_OFFSET        0x18
#define PCI_EXPANSION_ROM_BLOCK_SIZE         512
#define PCI_DATA_STRUCTURE_SIGNATURE         0x52494350 // "PCIR"
#define PCI_DATA_STRUCTURE_BASE_CLASS_OFFSET 0x0F
#define PCI_BASE_CLASS_DISPLAY               0x03

// The start of a PCI data structure; its class code is the interface, the subclass, then the base class
typedef struct PCI_DATA_STRUCTURE_ {
    UINT32 Signature; // "PCIR"
    UINT16 VendorId;
    UINT16 DeviceId;
    UINT16 DeviceListOffset;
    UINT16 Length;
    UINT8 Revision;
    UINT8 ClassCode[3];
    UINT16 ImageLength; // In blocks, as the byte behind the ROM's signature
} PCI_DATA_STRUCTURE;

// A JPEG picture is a row of segments, each with a marker and, but for a few, a big-endian size. Coded data
// follows a scan's segment up to the next marker that isn't a stuffed byte or a restart marker
#define JPEG_SIGNATURE     0xFFD8FF
#define JPEG_MARKER_PREFIX 0xFF
#define JPEG_FIRST_MARKER  0xC0
#define JPEG_FRAME_MAX     0xC2 // Baseline, extended and progressive frames
#define JPEG_FIRST_RESTART 0xD0
#define JPEG_LAST_RESTART  0xD7
#define JPEG_START         0xD8
#define JPEG_END           0xD9
#define JPEG_SCAN          0xDA
#define JPEG_MAX_SIZE      0x400000

// The table with the settings of the board's displays, which Intel's video BIOS and graphics drivers read. Its
// data has a signature and a size of its own, and starts with a text on the build of the video BIOS
#define VIDEO_BIOS_TABLE_SIGNATURE      0x54425624 // $VBT
#define VIDEO_BIOS_TABLE_DATA_SIGNATURE "BIOS_DATA_BLOCK "
#define VIDEO_BIOS_TABLE_BUILD          "Build Number" // With a colon and the build behind it

// Older Phoenix firmware keeps the table in a block of 1000h bytes, behind a header with its name. The checksum
// of the table makes the whole block add up to 0
#define VIDEO_BIOS_TABLE_BLOCK_SIGNATURE 0x9750F6F0
#define VIDEO_BIOS_TABLE_BLOCK_NAME      "VBT"
#define VIDEO_BIOS_TABLE_BLOCK_SIZE      0x1000

typedef struct VIDEO_BIOS_TABLE_BLOCK_HEADER_ {
    UINT32 Signature;
    UINT8 Unknown[12];
    char Name[16]; // Filled up with zeros
} VIDEO_BIOS_TABLE_BLOCK_HEADER;

typedef struct VIDEO_BIOS_TABLE_HEADER_ {
    UINT32 Signature;
    char Platform[16];
    UINT16 Version; // 100 stands for 1.00
    UINT16 HeaderSize;
    UINT16 TableSize;
    UINT8 Checksum; // Makes the table add up to 0, but many tables were changed without updating it
    UINT8 Reserved;
    UINT32 DataOffset;
    UINT32 Reserved1[4];
} VIDEO_BIOS_TABLE_HEADER;

typedef struct VIDEO_BIOS_TABLE_DATA_ {
    char Signature[16];
    UINT16 Version;
    UINT16 HeaderSize;
    UINT16 Size;
} VIDEO_BIOS_TABLE_DATA;

#define BMP_SIGNATURE 0x4D42 // BM

typedef struct BMP_HEADER_ {
    UINT16 Signature;
    UINT32 FileSize;
    UINT32 Reserved;
    UINT32 DataOffset;
    UINT32 InfoSize;
    INT32 Width;
    INT32 Height; // Negative if the rows go from the top to the bottom
    UINT16 Planes;
    UINT16 BitsPerPixel;
    UINT32 Compression;
} BMP_HEADER;

// Restore previous packing rules
#pragma pack(pop)

// Whether an option ROM, a video BIOS table or a picture can start with this value. The raw area search asks this
// at every offset, so it has to be quick
inline bool isEmbeddedDataValue(const UINT32 value)
{
    return (value & 0xFFFF) == PCI_EXPANSION_ROM_SIGNATURE
        || (value & 0xFFFF) == BMP_SIGNATURE
        || (value & 0xFFFFFF) == JPEG_SIGNATURE
        || value == VIDEO_BIOS_TABLE_SIGNATURE
        || value == VIDEO_BIOS_TABLE_BLOCK_SIGNATURE;
}

// What an item of embedded data shows besides its bytes
struct EMBEDDED_DATA_INFO {
    UINT8 type = 0;
    UINT8 subtype = 0;
    UINT32 headerSize = 0;
    UString name;
    UString text;
    UString info;
};

// The size of the option ROM, video BIOS table or picture at the offset, or 0 if there is none. A picture without
// an end, or a ROM with a wrong sum, covers the data read to find that out: no other one starts in it, and looking
// for it would read the same data again and again
UINT32 embeddedDataSize(const UByteArray & data, const UINT32 offset, UINT32 & coveredSize,
                        EMBEDDED_DATA_INFO & item);

// The lines on the device an option ROM is for, or an empty string if the ROM doesn't say
UString optionRomDeviceInfo(const ByteReader & reader, const UINT32 offset);

#endif // EMBEDDEDDATA_H
