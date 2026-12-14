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
#define MAX_CHECKED_VENDOR_DATA      16

// What is checked in vendor data once the whole image is parsed
enum VendorDataChecks {
    NoVendorDataCheck,
    DellHashCheck,
    DellSistCheck,
    HpCopyCheck,
    HpSignaturePageCheck,
    HpBootBlockCheck,
};

// What the body of vendor data is parsed as, once its item is there
enum VendorDataContents {
    NoVendorDataContents,
    RawAreaContents,
    FujitsuPackedContents,
    HpBootBlockContents,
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
        case HP_BOOT_BLOCK_VALUE:
        case HP_BOOT_BLOCK_VALUE2:
        case HP_SIGNATURE_PAGE_VALUE:
        case DELL_HASH_TABLE_SIGNATURE:
        case DELL_SIST_SIGNATURE:
        case DELL_RECORD_TABLE_GUID_VALUE: return true;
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

#endif // VENDORDATA_H
