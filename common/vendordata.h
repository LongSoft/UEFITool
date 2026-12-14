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

#include "Tiano/EfiTianoDecompress.h"
#include "basetypes.h"
#include "bytereader.h"
#include "messages.h"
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

// Insyde's store of changes to the SMBIOS tables, such as serial numbers. A record names a field by the type of
// its structure and the offset in it. A new value is a new record, and the old one is marked as replaced
#define INSYDE_DMI_STORE_SIGNATURE 0x494D4424UL // $DMI
#define INSYDE_DMI_STORE_SIZE      0x1000
#define INSYDE_DMI_RECORD_VALID    0xFF
#define INSYDE_DMI_RECORD_REPLACED 0x00
#define INSYDE_DMI_SYSTEM          0x01 // The SMBIOS structure of the system, with its UUID at 08h
#define INSYDE_DMI_SYSTEM_UUID     0x08
#define INSYDE_DMI_OEM_STRINGS     0x0B

typedef struct INSYDE_DMI_RECORD_ {
    UINT8 StructureType; // FFh behind the last record
    UINT8 FieldOffset;
    UINT8 State;
    UINT16 Size; // With this header
} INSYDE_DMI_RECORD;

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

// Lenovo's table of areas of the flash in desktops with AMD processors: entries up to one of FFh bytes. Each area
// has a block of data behind the table that looks like a signature, but what it signs isn't known
#define LENOVO_AREA_TABLE_SIGNATURE  0x4242495FUL // _IBB, the name of the first area
#define LENOVO_AREA_TABLE_SIGNATURE2 0x4558445FUL // _DXE, the name of the second
#define LENOVO_AREA_MAX_COUNT        16
#define LENOVO_AREA_PAGE_SIZE        0x1000
#define LENOVO_AREA_DATA_SIZE        0x200

typedef struct LENOVO_AREA_ {
    UINT32 Name; // Four characters
    UINT16 Unknown;
    UINT16 PageCount;
    UINT32 Offset;     // From the start of the flash
    UINT32 DataOffset; // From the start of the table
} LENOVO_AREA;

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
#define INSYDE_HS2_ZEROS     12 // Behind their signatures
#define INSYDE_HCS_ZEROS     8
#define INSYDE_HSS_ZEROS     28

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

// Dell signs its tables with ECDSA P-256. The signature stands in front of one and covers whole pages
#define DELL_SIGNATURE_SIZE  0x40
#define DELL_PAGE_SIZE       0x1000
#define DELL_FLASH_SIZE_STEP 0x1000000 // Flashes with a table are a multiple of this
#define DELL_PUBLIC_KEY_SIZE 0x40

// The public key of these signatures, which no image holds
extern const UINT8 dellPublicKey[DELL_PUBLIC_KEY_SIZE];

// Whether the signature that the data starts with is the one of the rest of it, made with the private half of the
// key
bool isDellSignatureValid(const UByteArray & data, const UINT8* key);

// Dell's table of flash ranges with their hashes, "ECCMBIST". The records end with one of zeros or at the offset
// of the page ECC table. A table without records is only this header, without a signature
#define DELL_HASH_TABLE_SIGNATURE   0x4D434345UL // ECCM
#define DELL_HASH_TABLE_SIGNATURE2  0x54534942UL // BIST
#define DELL_HASH_TABLE_HEADER_SIZE 0x20

typedef struct DELL_HASH_TABLE_HEADER_ {
    UINT32 Signature;
    UINT32 Signature2;
    UINT32 Version;
    UINT32 Size;
    UINT32 HeaderSize; // 8 bytes of zeros more than this structure
    UINT32 EccOffset;
} DELL_HASH_TABLE_HEADER;

typedef struct DELL_HASH_RECORD_ {
    UINT32 FirstPage; // The pages of all records in front of this one
    UINT32 FlashOffset;
    UINT32 PageCount;
    UINT16 MeVersion[4]; // Major, minor, hotfix, build, all FFFFh for a range of the BIOS
    UINT32 LastPage;     // 100000h less the hashed bytes of the last page, in the upper 20 bits
    UINT8 Hash[0x20]; // SHA-256
} DELL_HASH_RECORD;

// An entry of the page ECC table, one for each page of all records. It is enough to find and undo a change of a
// single block of 20h bytes in the page. What isn't hashed of a page counts as zeros
#define DELL_ECC_BLOCK_SIZE 0x20

typedef struct DELL_PAGE_ECC_ {
    UINT8 BlockXor[DELL_ECC_BLOCK_SIZE];
    UINT8 Parity[DELL_PAGE_SIZE / DELL_ECC_BLOCK_SIZE / 8]; // a bit for each block, the lowest ones first
    UINT32 Sum;                                             // of the 32-bit words
} DELL_PAGE_ECC;

// A block of Dell's whose content isn't known. Zeros follow its data up to the end of the page
#define DELL_SIST_SIGNATURE 0x54534953UL // SIST
#define DELL_SIST_VERSION_1 1            // Signed like the hash tables, which version 2 isn't

typedef struct DELL_SIST_HEADER_ {
    UINT32 Signature;
    UINT32 Version;
    UINT32 Size;
} DELL_SIST_HEADER;

// Dell's table of records that aren't known. It has no signature, but holds the GUID of the volume it lies in
#define DELL_RECORD_TABLE_GUID_VALUE  0x41218296UL // The GUID's first field
#define DELL_RECORD_TABLE_GUID_OFFSET 0x3E
#define DELL_RECORD_SIZE              0x30

typedef struct DELL_RECORD_TABLE_HEADER_ {
    UINT8 Unknown[0x3E];
    EFI_GUID VolumeGuid;
    UINT8 Unknown2[0x10];
    UINT32 RecordOffset; // In the flash
    UINT32 RecordsSize;
    UINT8 Unknown3[0x0C];
    UINT16 RecordCount;
    UINT8 Unknown4[0x0A];
} DELL_RECORD_TABLE_HEADER;

// HP's signed backup of the boot block: this header, then files that follow each other without alignment, an LZMA
// stream, or nothing. The same letters also stand alone as a mark, so the content has to prove the header
#define HP_BOOT_BLOCK_VALUE        0x42564624UL // $FVB, the start of the first marker
#define HP_BOOT_BLOCK_VALUE2       0x42205048UL // "HP B", the start of the second one
#define HP_BOOT_BLOCK_MARKER       "$FVBBSIG"
#define HP_BOOT_BLOCK_MARKER2      "HP BB BFR OK"
#define HP_BOOT_BLOCK_MIN_SIZE     0x1000 // Such a block holds the signature only
#define HP_BOOT_BLOCK_LZMA         0x5D   // The properties EDK2's LZMA streams start with
#define HP_BOOT_BLOCK_MAX_UNPACKED 0x1000000

typedef struct HP_BOOT_BLOCK_HEADER_ {
    char Marker[8];
    UINT32 Unknown; // The last letters of the second marker
    UINT32 Size;    // Of the whole block
    UINT8 Signature[0x100];
} HP_BOOT_BLOCK_HEADER;

// HP's signatures are RSA-2048 ones, and real images hold the file with the key once or twice
#define HP_SIGNATURE_EXPONENT 0x10001
#define MAX_HP_KEY_FILES      16

// The page with one or two signatures in front of it, blank behind them
#define HP_SIGNATURE_PAGE_VALUE   0x4D564624UL // $FVM, the start of the marker
#define HP_SIGNATURE_PAGE_MARKER  "$FVMNSIG"
#define HP_SIGNATURE_PAGE_MARKER2 "SECURE_HP_SIGNATURE"
#define HP_SIGNATURE_PAGE_END     "SIG_END"
#define HP_SIGNATURE_PAGE_SIZE    0x1000

typedef struct HP_SIGNATURE_PAGE_HEADER_ {
    char Marker[8];
    UINT64 Zero;
    UINT8 Signature[0x100];
} HP_SIGNATURE_PAGE_HEADER;

typedef struct HP_SIGNATURE_PAGE_SECOND_ {
    char Marker[0x21]; // Filled with zeros
    UINT8 Signature[0x100];
    UINT8 Zero;
    char End[7];
} HP_SIGNATURE_PAGE_SECOND;

// HP's log of BIOS updates: this header and records without a gap, up to the first blank byte. A record is this
// start with its own size, data and an end byte. The firmware and the flash tool write types of their own
#define HP_FLASH_LOG_VALUE        0x534C4624UL // $FLS, the start of the marker
#define HP_FLASH_LOG_MARKER       "$FLSHLOG"
#define HP_FLASH_LOG_MAX_SIZE     0x2000
#define HP_FLASH_LOG_RECORD_START 0xAA
#define HP_FLASH_LOG_RECORD_END   0xEE
#define HP_FLASH_LOG_UPDATE_END   0x1001 // With the time in BCD
#define HP_FLASH_LOG_FILE         0x1084 // The name of the new BIOS
#define HP_FLASH_LOG_BIOS         0x1085 // The old and the new version
#define HP_FLASH_LOG_FIRMWARE     0x1180 // The same on boards that name no file

typedef struct HP_FLASH_LOG_HEADER_ {
    char Marker[8];
    UINT32 Unknown;
    UINT32 Blank;
} HP_FLASH_LOG_HEADER;

typedef struct HP_FLASH_LOG_RECORD_ {
    UINT8 Start;
    UINT8 Size; // Of the whole record
    UINT16 Type;
} HP_FLASH_LOG_RECORD;

typedef struct HP_FLASH_LOG_TIME_ {
    UINT8 Century;
    UINT8 Year;
    UINT8 Month;
    UINT8 Day;
    UINT8 Hour;
    UINT8 Minute;
    UINT8 Second;
} HP_FLASH_LOG_TIME;

// A file Insyde's firmware keeps in the flash: this header, its name in UTF-16 with a zero at the end, and its
// data. The BIOS region's backup is searched like other raw data, and one file is the SHA-256 of another's data
#define INSYDE_FILE_SIGNATURE     0x53524446UL // FDRS
#define INSYDE_FILE_MAX_NAME_SIZE 0x200
#define INSYDE_BIOS_BACKUP_FILE   "BackupSbb.bin"
#define INSYDE_ME_CAPSULE_FILE    "MeRecov.Cap"
#define INSYDE_ME_HASH_FILE       "MeHash.bin"

typedef struct INSYDE_FILE_HEADER_ {
    UINT32 Signature;
    UINT32 DataSize;
    UINT32 NameSize; // In bytes, with the zero
    UINT32 State;    // FFFFFF3Fh in known images, the meaning isn't known
} INSYDE_FILE_HEADER;

// Data in the flash of Fujitsu's laptops, packed in pieces of 64 KB. This header is followed by the pieces, each a
// header and a stream of Tiano compression. The number of pieces is all there is to find it by
#define FUJITSU_PACKED_VALUE      1 // For any number of pieces
#define FUJITSU_PACKED_MAX_PIECES 32
#define FUJITSU_PACKED_PIECE_SIZE 0x10000
#define FUJITSU_FLASH_SETTINGS    "$_IFLASH_INI_IMG" // At 8 in the settings of Insyde's flash tool

typedef struct FUJITSU_PACKED_HEADER_ {
    UINT32 PieceCount;
    UINT32 UnpackedSize;
    UINT32 Size; // Of the whole block
} FUJITSU_PACKED_HEADER;

typedef struct FUJITSU_PACKED_PIECE_ {
    UINT32 UnpackedSize;
    UINT32 StreamSize;
    EFI_TIANO_HEADER Stream; // The start of the stream, which states both sizes too
} FUJITSU_PACKED_PIECE;

// Restore previous packing rules
#pragma pack(pop)

// HP keeps the boot part of the BIOS twice, with a table of the places where the second copy differs from the
// first. It has no signature, but starts with a zero byte and the count of its one-byte differences:
//     UINT8  Zero;
//     UINT32 ByteCount;
//     UINT8  Bytes[ByteCount];
//     UINT32 WordCount;
//     UINT16 Words[WordCount];
//     UINT8  Codes[]; // A place each: its distance from the one before and its difference. An FFh ends them
#define HP_COPY_TABLE_VALUE      0x00000100UL // One such difference. Each more adds as much
#define HP_COPY_PAGE_SIZE        0x1000
#define HP_COPY_TABLE_MAX_COUNT  16
#define HP_COPY_TABLE_MIN_PLACES 200
#define HP_COPY_TABLE_MAX_SIZE   0x10000
#define HP_COPY_MIN_SIZE         0x10000 // Other data can read as a table, but then its places are close together
#define HP_COPY_MAX_SIZE         0x1000000
#define HP_COPY_SAMPLES          64 // The copies are where at least half of as many places have their difference

// Real images hold one or two tables that are checked. A crafted one could hold thousands, whose ranges could all
// cover the whole image
// The blocks of packed vendor data that are unpacked in one image. Real ones hold a few, crafted ones thousands
#define MAX_UNPACKED_VENDOR_DATA 16

#define MAX_CHECKED_VENDOR_DATA      16

// What is checked in vendor data once the whole image is parsed
enum VendorDataChecks {
    NoVendorDataCheck,
    DellHashCheck,
    DellSistCheck,
    HpCopyCheck,
    InsydeFileHashCheck,
    HpSignaturePageCheck,
    HpBootBlockCheck,
};

// What the body of vendor data is parsed as, once its item is there
enum VendorDataContents {
    NoVendorDataContents,
    RawAreaContents,
    FujitsuPackedContents,
    HpBootBlockContents,
    InsydeDmiContents,
};

// An entry of a table, which becomes an item in it
struct VENDOR_DATA_ENTRY {
    UINT32 offset; // Within the block
    UINT32 size;
    UString name;
    UString info;
    UINT8 dataSubtype; // Of the vendor data when this is data that the table leads to, or 0 for an entry
};

// What an item of vendor data shows besides its bytes
struct VENDOR_DATA_INFO {
    UINT8 type = 0;
    UINT8 subtype = 0;
    UString name;
    UString text;
    UString info; // Every line ends with a line break
    UINT32 headerSize = 0;
    std::vector<VENDOR_DATA_ENTRY> entries; // In the order of their offsets, with paddings between them
    UByteArray unpacked;                    // What the body is when it is unpacked
    MessageText error;                      // A message for the item, behind its name
    UINT8 contents = NoVendorDataContents;  // One of VendorDataContents
    UINT8 check;                            // One of VendorDataChecks
};

inline bool isFujitsuPieceCount(const UINT32 value)
{
    return value != 0 && value <= FUJITSU_PACKED_MAX_PIECES;
}

// The size of Fujitsu's packed data at the offset, or 0
UINT32 fujitsuPackedSize(const ByteReader & reader, const UINT32 offset);

inline bool isHpCopyTableValue(const UINT32 value)
{
    return value % HP_COPY_TABLE_VALUE == 0
        && value != 0
        && value <= HP_COPY_TABLE_VALUE * HP_COPY_TABLE_MAX_COUNT;
}

// Whether this value can be the one vendor data is known by. The raw area search asks this at every offset, so it
// has to be quick
inline bool isVendorDataValue(const UINT32 value)
{
    switch (value) {
        case INSYDE_VERSION_TABLE_SIGNATURE:
        case INSYDE_DMI_STORE_SIGNATURE:
        case LENOVO_VPD_SIGNATURE:
        case LENOVO_FLASH_MAP_SIGNATURE:
        case LENOVO_AREA_TABLE_SIGNATURE:
        case AMI_ROM_LAYOUT_SIGNATURE:
        case INSYDE_SOFTWARE_LIST_SIGNATURE:
        case INSYDE_HS2_SIGNATURE:
        case INSYDE_HCS_SIGNATURE:
        case INSYDE_HSS_SIGNATURE:
        case INSYDE_FILE_SIGNATURE:
        case HP_VERSION_SIGNATURE:
        case HP_BOOT_BLOCK_VALUE:
        case HP_BOOT_BLOCK_VALUE2:
        case HP_SIGNATURE_PAGE_VALUE:
        case HP_FLASH_LOG_VALUE:
        case SONY_PICTURE_SIGNATURE:
        case DELL_HASH_TABLE_SIGNATURE:
        case DELL_SIST_SIGNATURE:
        case DELL_RECORD_TABLE_GUID_VALUE:
        case ASUS_BACKUP_SIGNATURE:          return true;
    }
    return false;
}

// The size of HP's table at the offset, or 0 and how much of the data reads as one. Such tables can start in each
// other in crafted data, so what one that isn't valid covers must not be read again
UINT32 hpCopyTableSize(const UByteArray & data, const UINT32 offset, UINT32 & coveredSize);

// The size of the vendor data that starts at the offset, or 0 if there is none that fits into the data
UINT32 vendorDataSize(const UByteArray & data, const UINT32 offset);

// The same for the vendor data known by the value at the offset, which can stand behind the start of the block. A
// block that starts in front of the search start doesn't count
UINT32 findVendorData(const UByteArray & data, const UINT32 searchStart, const UINT32 valueOffset,
                      UINT32 & blockOffset);

// Whether the body of a PE32 section is MSI's data, with the section's text and info lines for it
bool isMsiData(const UByteArray & body, UString & text, UString & info);

#endif // VENDORDATA_H
