/* vendordata.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The layouts of data blocks that BIOS and laptop vendors keep in the flash next to the firmware, in no file system.
 */

#ifndef VENDORDATA_H
#define VENDORDATA_H

#include <vector>

#include "basetypes.h"
#include "ubytearray.h"
#include "ustring.h"

// Make sure we use right packing rules
#pragma pack(push, 1)

// Insyde's version table. Every field has a "$" in front of it. Newer tables go on behind a blank space with
// fields that are found by their names, and state their size in front of the last one
#define INSYDE_VERSION_TABLE_SIGNATURE     0x44564224UL // $BVD
#define INSYDE_VERSION_TABLE_MAX_SIZE      0x400
#define INSYDE_VERSION_TABLE_RANGES        "$BME$"
#define INSYDE_VERSION_TABLE_RANGES_OFFSET 0x12F
#define INSYDE_VERSION_TABLE_COMPILER      "$_MSC_VER="
#define INSYDE_VERSION_TABLE_COMPILER_END  0x15B
#define INSYDE_VERSION_TABLE_ESRT          "$ESRT"
#define INSYDE_VERSION_TABLE_END           "$ENDOFBVDT"

typedef struct INSYDE_VERSION_TABLE_ {
    char Signature[5];
    char Separator;
    UINT8 Date[3]; // BCD: year, month, day
    char Separator2;
    UINT8 Time[3]; // BCD: hour, minute, second
    char Separator3;
    char Version[24];
    char Separator4;
    char Product[25];
    char Separator5; // Part of the product's name in a few tables, which have no core version
    char CoreVersion[31];
} INSYDE_VERSION_TABLE;

typedef struct INSYDE_VERSION_TABLE_ESRT_FIELD_ {
    UINT32 Version;
    EFI_GUID Guid;
} INSYDE_VERSION_TABLE_ESRT_FIELD;

// Insyde's list of the software parts in the firmware. Behind the header stand the vendor, the product and the
// version, each a size byte and a text with a zero at its end, then a uSWID header, which ends this one. uSWID is
// an open format for such lists, and its data are CBOR records
#define INSYDE_SOFTWARE_LIST_SIGNATURE  0x5F4F3248UL // H2O_
#define INSYDE_SOFTWARE_LIST_SIGNATURE2 0x4D4F4253UL // SBOM
#define INSYDE_SOFTWARE_LIST_VERSION    1
#define USWID_SIGNATURE                 "\x53\x42\x4F\x4D\xD6\xBA\x2E\xAC\xA3\xE6\x7A\x52\xAA\xEE\x3B\xAF"
#define USWID_VERSION                   3
#define USWID_FLAG_COMPRESSED           0x01
#define USWID_COMPRESSION_LZMA          2

typedef struct INSYDE_SOFTWARE_LIST_HEADER_ {
    UINT32 Signature;
    UINT32 Signature2;
    UINT16 HeaderSize;
    UINT16 Version;
    EFI_GUID Guid;
} INSYDE_SOFTWARE_LIST_HEADER;

typedef struct USWID_HEADER_ {
    char Signature[16];
    UINT8 Version;
    UINT16 HeaderSize;
    UINT32 DataSize;
    UINT8 Flags;
    UINT8 Compression;
} USWID_HEADER;

// Lenovo's vital product data
#define LENOVO_VPD_SIGNATURE 0x505655AAUL // AA55h, VP
#define LENOVO_VPD_TEXT      "D\0RESERVE"
#define LENOVO_VPD_SIZE      0x200

typedef struct LENOVO_VPD_ {
    UINT32 Signature;
    char Text[9];
    char BiosId[8];
    UINT8 Unknown[5];
    char ControllerFirmwareId[8]; // Or two numbers
} LENOVO_VPD;

// Lenovo's map of the flash in ThinkPads with AMD processors: ranges up to one of FFh bytes, which fill the rest
// of the block. What a range is for isn't there
#define LENOVO_FLASH_MAP_SIGNATURE  0x4444414CUL // LADD
#define LENOVO_FLASH_MAP_SIGNATURE2 0x00000052UL // R
#define LENOVO_FLASH_MAP_SIZE       0x1000

typedef struct LENOVO_FLASH_RANGE_ {
    UINT32 Offset; // From the start of the flash
    UINT32 Size;
} LENOVO_FLASH_RANGE;

// AMI's table of the areas of the image it was built with. An offset counts from the start of that image, which
// can lie anywhere in a flash dump or an update file, and the address is where an area is used, which can be RAM
#define AMI_ROM_LAYOUT_SIGNATURE 0x4C4D4F52UL // ROML
#define AMI_ROM_LAYOUT_VERSION   1

typedef struct AMI_ROM_LAYOUT_HEADER_ {
    UINT32 Signature;
    UINT32 Version;
    UINT32 EntrySize;
    UINT32 EntryCount;
} AMI_ROM_LAYOUT_HEADER;

typedef struct AMI_ROM_LAYOUT_ENTRY_ {
    EFI_GUID Guid; // Zeros for an area without a name
    UINT64 Address;
    UINT32 Offset;
    UINT32 Size;
    UINT32 Type; // 0 for a volume, 1 for other data
    UINT32 Attributes;
} AMI_ROM_LAYOUT_ENTRY;

// ASUS keeps serial numbers and network addresses of the board here, so nothing of it is ever shown. It doesn't
// state its size, and takes one block of the flash
#define ASUS_BACKUP_SIGNATURE  0x53555341UL // ASUS
#define ASUS_BACKUP_SIGNATURE2 0x24504B42UL // BKP$
#define ASUS_BACKUP_SIZE       0x1000

// Blocks that older firmware has at the very end of a volume. What Insyde's are for isn't known: $HS2 and $HSS
// hold 100h bytes that look random behind their first 20h, and $HCS only a number
#define INSYDE_HS2_SIGNATURE 0x32534824UL // $HS2
#define INSYDE_HCS_SIGNATURE 0x53434824UL // $HCS
#define INSYDE_HSS_SIGNATURE 0x53534824UL // $HSS
#define INSYDE_HS2_SIZE      0x120
#define INSYDE_HCS_SIZE      0x10
#define INSYDE_HSS_SIZE      0x120

typedef struct INSYDE_HS2_HEADER_ {
    UINT32 Signature;
    UINT8 Zeros[12];
    EFI_GUID Guid;
} INSYDE_HS2_HEADER;

// HP's version and board, which some volumes have a signature in front of
#define HP_VERSION_SIGNATURE      0x47495324UL // $SIG
#define HP_VERSION_SIGNATURE_SIZE 0x100

typedef struct HP_VERSION_BLOCK_ {
    UINT32 Signature;
    char Version[5]; // Such as 0F.0A
    char BoardId[7];
    UINT8 Zeros[12];
    UINT32 Unknown;
} HP_VERSION_BLOCK;

// Sony's picture data for the screen, an EFI 1.1 compressed stream. All its bytes sum up to 0
#define SONY_PICTURE_SIGNATURE 0x30494124UL // $AI0

typedef struct SONY_PICTURE_HEADER_ {
    UINT32 Signature;
    UINT32 Size;
    UINT8 Unknown[7];
    UINT8 Checksum;
    UINT32 CompressedSize; // The header of the stream, whose sizes don't count it
    UINT32 UncompressedSize;
} SONY_PICTURE_HEADER;

// What MSI keeps in PE32 sections besides images. A pack of pictures counts them and has a number and a size in
// front of each. The data of a board has its name behind seven bytes and a zero
#define MSI_DATA_SIGNATURE        "$MsI$"
#define MSI_DATA_SIGNATURE_SIZE   5
#define MSI_BOARD_NAME_OFFSET     0x0D
#define MSI_BOARD_NAME_SIZE       0x10
#define MSI_BOARD_NAME_START      "ms"
#define MSI_BOARD_NAME_START_SIZE 2

typedef struct MSI_PICTURE_HEADER_ {
    UINT16 Number; // From 1
    UINT32 Size;
} MSI_PICTURE_HEADER;

// Restore previous packing rules
#pragma pack(pop)

// An entry of a table, which becomes an item in it
struct VENDOR_DATA_ENTRY {
    UINT32 offset; // Within the block
    UINT32 size;
    UString name;
    UString info;
};

// What an item of vendor data shows besides its bytes
struct VENDOR_DATA_INFO {
    UINT8 type = 0;
    UINT8 subtype = 0;
    UString name;
    UString text;
    UString info; // Every line ends with a line break
    UINT32 headerSize = 0;
    std::vector<VENDOR_DATA_ENTRY> entries; // In a row, from the end of the header
    UByteArray unpacked;                    // What the body is when it is unpacked
    UString error;                          // A message for the item, behind its name
};

// Whether vendor data can start with this value. The raw area search asks this at every offset, so it has to be
// quick
inline bool isVendorDataValue(const UINT32 value)
{
    switch (value) {
        case INSYDE_VERSION_TABLE_SIGNATURE:
        case LENOVO_VPD_SIGNATURE:
        case LENOVO_FLASH_MAP_SIGNATURE:
        case AMI_ROM_LAYOUT_SIGNATURE:
        case INSYDE_SOFTWARE_LIST_SIGNATURE:
        case INSYDE_HS2_SIGNATURE:
        case INSYDE_HCS_SIGNATURE:
        case INSYDE_HSS_SIGNATURE:
        case HP_VERSION_SIGNATURE:
        case SONY_PICTURE_SIGNATURE:
        case ASUS_BACKUP_SIGNATURE:          return true;
    }
    return false;
}

// The size of the vendor data at the offset, or 0 if there is none that fits into the data
UINT32 vendorDataSize(const UByteArray & data, const UINT32 offset);

// Whether the body of a PE32 section is MSI's data, with the section's text and info lines for it
bool isMsiData(const UByteArray & body, UString & text, UString & info);

#endif // VENDORDATA_H
