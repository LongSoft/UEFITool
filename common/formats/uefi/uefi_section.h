/* uefi_section.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The sections of files.
 */

#ifndef UEFI_SECTION_H
#define UEFI_SECTION_H

#include "../../basetypes.h"
#include "../../messages.h"
#include "../../records.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"
#include "../../ustring.h"

#pragma pack(push, 1)

// AMI firmware key file: a raw section with the big-endian RSA-2048 modulus of the key the firmware trusts to
// sign capsules, whose exponent is 65537
extern const UByteArray AMI_FW_KEY_FILE_GUID; // 3FEEC852-F14C-4E7F-97FD-4C3A8C5BBECC
// The same key as the SHA-256 of that modulus
extern const UByteArray AMI_FW_KEY_HASH_FILE_GUID; // 5B85965C-455D-4CC6-9C4C-7F086967D2B0

// Common section header
typedef struct EFI_COMMON_SECTION_HEADER_ {
    UINT8 Size[3];
    UINT8 Type;
} EFI_COMMON_SECTION_HEADER;

// Large file common section header
typedef struct EFI_COMMON_SECTION_HEADER2_ {
    UINT8 Size[3]; // Must be 0xFFFFFF for this header to be used
    UINT8 Type;
    LE_UINT32 ExtendedSize;
} EFI_COMMON_SECTION_HEADER2;

// Section2 usage indicator
#define EFI_SECTION2_IS_USED 0xFFFFFF

// File section types
#define EFI_SECTION_ALL 0x00 // Impossible attribute for file in the FS

// Encapsulation section types
#define EFI_SECTION_COMPRESSION  0x01
#define EFI_SECTION_GUID_DEFINED 0x02
#define EFI_SECTION_DISPOSABLE   0x03

// Leaf section types
#define EFI_SECTION_PE32                  0x10
#define EFI_SECTION_PIC                   0x11
#define EFI_SECTION_TE                    0x12
#define EFI_SECTION_DXE_DEPEX             0x13
#define EFI_SECTION_VERSION               0x14
#define EFI_SECTION_USER_INTERFACE        0x15
#define EFI_SECTION_COMPATIBILITY16       0x16
#define EFI_SECTION_FIRMWARE_VOLUME_IMAGE 0x17
#define EFI_SECTION_FREEFORM_SUBTYPE_GUID 0x18
#define EFI_SECTION_RAW                   0x19
#define EFI_SECTION_PEI_DEPEX             0x1B
#define EFI_SECTION_MM_DEPEX              0x1C
#define PHOENIX_SECTION_POSTCODE          0xF0 // Specific to Phoenix SCT images
#define INSYDE_SECTION_POSTCODE           0x20 // Specific to Insyde H2O images
#define PHOENIX_SECTION_PE32              0x1A // Specific to Phoenix images without FFS volumes
#define PHOENIX_SECTION_CODE_REFERENCE    0xC4 // The same
#define PHOENIX_SECTION_UNKNOWN_C6        0xC6 // The same, a 32-bit value in front of compressed data
#define PHOENIX_SECTION_UNKNOWN_D1        0xD1 // The same, a 16-bit value of a module

// Compression section
typedef struct EFI_COMPRESSION_SECTION_ {
    LE_UINT32 UncompressedLength;
    UINT8 CompressionType;
} EFI_COMPRESSION_SECTION;

// Compression types
#define EFI_NOT_COMPRESSED                 0x00
#define EFI_STANDARD_COMPRESSION           0x01
#define EFI_CUSTOMIZED_COMPRESSION         0x02
#define EFI_CUSTOMIZED_COMPRESSION_LZMAF86 0x86

//GUID defined section
typedef struct EFI_GUID_DEFINED_SECTION_ {
    EFI_GUID SectionDefinitionGuid;
    LE_UINT16 DataOffset;
    LE_UINT16 Attributes;
} EFI_GUID_DEFINED_SECTION;

// Attributes for GUID defined section
#define EFI_GUIDED_SECTION_PROCESSING_REQUIRED 0x01
#define EFI_GUIDED_SECTION_AUTH_STATUS_VALID   0x02

// GUIDs of GUID-defined sections
extern const UByteArray EFI_GUIDED_SECTION_CRC32;          // FC1BCDB0-7D31-49AA-936A-A4600D9DD083
extern const UByteArray EFI_GUIDED_SECTION_TIANO;          // A31280AD-481E-41B6-95E8-127F4C984779
extern const UByteArray EFI_GUIDED_SECTION_LZMA;           // EE4E5898-3914-4259-9D6E-DC7BD79403CF
extern const UByteArray EFI_GUIDED_SECTION_LZMA_HP;        // 0ED85E23-F253-413F-A03C-901987B04397
extern const UByteArray EFI_GUIDED_SECTION_LZMA_MS;        // BD9921EA-ED91-404A-8B2F-B4D724747C8C
extern const UByteArray EFI_GUIDED_SECTION_LZMAF86;        // D42AE6BD-1352-4BFB-909A-CA72A6EAE889
extern const UByteArray EFI_GUIDED_SECTION_GZIP;           // 1D301FE9-BE79-4353-91C2-D23BC959AE0C
extern const UByteArray EFI_GUIDED_SECTION_ZLIB_AMD;       // CE3233F5-2CD6-4D87-9152-4A238BB6D1C4
extern const UByteArray EFI_GUIDED_SECTION_ZLIB_AMD2;      // 991EFAC0-E260-416B-A4B8-3B153072B804
extern const UByteArray EFI_GUIDED_SECTION_BROTLI;         // 3D532050-5CDA-4FD0-879E-0F7F630D5AFB
extern const UByteArray EFI_FIRMWARE_CONTENTS_SIGNED_GUID; // 0F9D89E8-9259-4F76-A5AF-0C89E34023DF

// AMD Zlib-compressed section header: 100h bytes, zeros but for the size of the stream behind them
#define EFI_AMD_ZLIB_HEADER_SIZE  0x100
#define EFI_AMD_ZLIB_HEADER_ZEROS 0x14
typedef struct EFI_AMD_ZLIB_SECTION_HEADER_ {
    UINT8 ZeroHeader[EFI_AMD_ZLIB_HEADER_ZEROS];
    LE_UINT32 CompressedSize;
    UINT8 ZeroFooter[EFI_AMD_ZLIB_HEADER_SIZE - sizeof(UINT32) - EFI_AMD_ZLIB_HEADER_ZEROS];
    //UINT8  CompressedData[]
} EFI_AMD_ZLIB_SECTION_HEADER;

// Brotli-compressed section header
typedef struct EFI_BROTLI_SECTION_HEADER_ {
    LE_UINT64 DecompressedSize;
    LE_UINT64 ScratchBufferSize;
    //UINT8  CompressedData[]
} EFI_BROTLI_SECTION_HEADER;

// Version section
typedef struct EFI_VERSION_SECTION_ {
    LE_UINT16 BuildNumber;
} EFI_VERSION_SECTION;

// Freeform subtype GUID section
typedef struct EFI_FREEFORM_SUBTYPE_GUID_SECTION_ {
    EFI_GUID SubTypeGuid;
} EFI_FREEFORM_SUBTYPE_GUID_SECTION;

// Phoenix SCT and Insyde postcode section
typedef struct POSTCODE_SECTION_ {
    LE_UINT32 Postcode;
} POSTCODE_SECTION;

//*****************************************************************************
// UEFI certificates
//*****************************************************************************
// Signed sections, Aptio capsules, volume entries and FMP capsules hold them
#define WIN_CERT_TYPE_EFI_GUID 0x0EF1

typedef struct WIN_CERTIFICATE_ {
    LE_UINT32 Length;
    LE_UINT16 Revision;
    LE_UINT16 CertificateType;
    //UINT8 CertData[];
} WIN_CERTIFICATE;

typedef struct WIN_CERTIFICATE_UEFI_GUID_ {
    WIN_CERTIFICATE Header; // Standard WIN_CERTIFICATE
    EFI_GUID CertType;      // Determines format of CertData
    // UINT8        CertData[]; // Certificate data follows
} WIN_CERTIFICATE_UEFI_GUID;

// WIN_CERTIFICATE_UEFI_GUID.CertType
extern const UByteArray EFI_CERT_TYPE_RSA2048_SHA256_GUID; // A7717414-C616-4977-9420-844712A735BF
extern const UByteArray EFI_CERT_TYPE_RSA3072_SHA384_GUID; // 2F1D5145-AC95-4706-95DD-05B76E0AF02C
extern const UByteArray EFI_CERT_TYPE_RSA4096_SHA384_GUID; // 455C098C-77AA-4FE2-A920-A8DC1239BBBA
extern const UByteArray EFI_CERT_TYPE_PKCS7_GUID;          // 4AAFD29D-68DF-49EE-8AA9-347D375665A7

// WIN_CERTIFICATE_UEFI_GUID.CertData
typedef struct EFI_CERT_BLOCK_RSA2048_SHA256_ {
    EFI_GUID HashType;
    UINT8 PublicKey[256];
    UINT8 Signature[256];
} EFI_CERT_BLOCK_RSA2048_SHA256;
#define RSA2048_SHA256_SECTION_EXPONENT 0x10001 // Of UEFI's RSA2048/SHA256 certificate keys, which store none

extern const UByteArray EFI_HASH_ALGORITHM_SHA256_GUID; // 51AA59DE-FDF2-4EA3-BC63-875FB7842EE9

#pragma pack(pop)

struct ParserContext;
struct RawAreaItem;
struct RawAreaSearch;
struct VolumeEntries;

// An AMI firmware key file holds the modulus of an RSA2048 key alone, big-endian
#define AMI_FIRMWARE_KEY_SIZE 256

// The name of a section type
UString sectionTypeToUString(const UINT8 type);

namespace SectionMessages {
enum SectionMessage {
    NonUefiData = MessageFormats::Section + 1,
    HeaderFailed = MessageFormats::Section + 2,
    AlignmentBytesUnexpected = MessageFormats::Section + 3,
    TypeUnknown = MessageFormats::Section + 4,
    GuidedSigned = MessageFormats::Section + 5,
    GuidedKeyLeaked = MessageFormats::Section + 6,
    Crc32WithoutAuthStatus = MessageFormats::Section + 7,
    CompressedWithoutProcessing = MessageFormats::Section + 8,
    SignedWithoutProcessing = MessageFormats::Section + 9,
    SignedDataOffsetInvalid = MessageFormats::Section + 10,
    Crc32Invalid = MessageFormats::Section + 11,
    CertificateTypeUnknown = MessageFormats::Section + 12,
    CertificateSubtypeUnknown = MessageFormats::Section + 13,
    UnknownGuidNeedsProcessing = MessageFormats::Section + 14,
    AmdZlibSizeInvalid = MessageFormats::Section + 15,
    CompressedUnpackFailed = MessageFormats::Section + 16,
    CompressedSizeDiffers = MessageFormats::Section + 17,
    CompressedDataDamaged = MessageFormats::Section + 18,
    CompressedDataEmpty = MessageFormats::Section + 19,
    TianoUnpackFailed = MessageFormats::Section + 20,
    TianoDataDamaged = MessageFormats::Section + 21,
    LzmaUnpackFailed = MessageFormats::Section + 22,
    Lzmaf86UnpackFailed = MessageFormats::Section + 23,
    GzipUnpackFailed = MessageFormats::Section + 24,
    ZlibUnpackFailed = MessageFormats::Section + 25,
    BrotliUnpackFailed = MessageFormats::Section + 26,
    GuidedDataEmpty = MessageFormats::Section + 27,
    GuidedNotProcessed = MessageFormats::Section + 28,
    AprioriSizeInvalid = MessageFormats::Section + 29,
    SignatureInvalid = MessageFormats::Section + 30,
    LzmaDataDamaged = MessageFormats::Section + 31,
    BytesBehindLzmaStream = MessageFormats::Section + 32,
};
}

UINT32 getSectionSize(const UByteArray & file, const UINT32 sectionOffset, const UINT8 ffsVersion);
// Whether data that should be sections starts with one, by its size alone
bool startsWithSection(ParserContext & context, const UByteArray & sections, const UModelIndex & index);
USTATUS parseSections(ParserContext & context, const UByteArray & sections, const UModelIndex & index,
                      const bool probe = false, const UINT32 areaOffset = 0);
USTATUS parseSectionHeader(ParserContext & context, const UByteArray & section, const UINT32 localOffset,
                           const UModelIndex & parent, UModelIndex & index, const bool probe = false);
USTATUS parseCommonSectionHeader(ParserContext & context, const UByteArray & section, const UINT32 localOffset,
                                 const UModelIndex & parent, UModelIndex & index, const bool probe = false);
USTATUS parseCompressedSectionHeader(ParserContext & context, const UByteArray & section, const UINT32 localOffset,
                                     const UModelIndex & parent, UModelIndex & index, const bool probe = false);
USTATUS parseGuidedSectionHeader(ParserContext & context, const UByteArray & section, const UINT32 localOffset,
                                 const UModelIndex & parent, UModelIndex & index, const bool probe = false);
USTATUS parseFreeformGuidedSectionHeader(ParserContext & context, const UByteArray & section,
                                         const UINT32 localOffset, const UModelIndex & parent, UModelIndex & index,
                                         const bool probe = false);
USTATUS parseVersionSectionHeader(ParserContext & context, const UByteArray & section, const UINT32 localOffset,
                                  const UModelIndex & parent, UModelIndex & index, const bool probe = false);
USTATUS parsePostcodeSectionHeader(ParserContext & context, const UByteArray & section, const UINT32 localOffset,
                                   const UModelIndex & parent, UModelIndex & index, const bool probe = false);
USTATUS parseSectionBody(ParserContext & context, const UModelIndex & index);
USTATUS parseFreeformGuidedSectionBody(ParserContext & context, const UModelIndex & index);
USTATUS parseCompressedSectionBody(ParserContext & context, const UModelIndex & index);
USTATUS parseGuidedSectionBody(ParserContext & context, const UModelIndex & index);
// The compression the GUID of a section names, COMPRESSION_ALGORITHM_NONE for one that names none
UINT8 compressionOfGuid(const EFI_GUID & guid);
// The compression of the data in a section, none for other items
UINT8 compressionOfSection(const TreeModel* model, const UModelIndex & index);
// The memory a Brotli section states for its unpacker, 0 for other items
UINT64 statedUnpackerMemory(const TreeModel* model, const UModelIndex & index);
USTATUS parseVersionSectionBody(ParserContext & context, const UModelIndex & index);
USTATUS parseUiSectionBody(ParserContext & context, const UModelIndex & index);
USTATUS parseRawSectionBody(ParserContext & context, const UModelIndex & index);

#endif // UEFI_SECTION_H
