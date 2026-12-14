/* ffs.h

Copyright (c) 2016, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHWARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.
*/

#ifndef FFS_H
#define FFS_H

#include <vector>

#include "basetypes.h"
#include "bytereader.h"
#include "ubytearray.h"
#include "ustring.h"

// Make sure we use right packing rules
#pragma pack(push, 1)

extern UString guidToUString(const EFI_GUID guid, bool convertToString = true);
extern bool ustringToGuid(const UString & str, EFI_GUID & guid);
extern UString fileTypeToUString(const UINT8 type);
extern UString sectionTypeToUString(const UINT8 type);
extern UString bpdtEntryTypeToUString(const UINT16 type);
extern UString cpdExtensionTypeToUstring(const UINT32 type, const bool inMetadata);
//*****************************************************************************
// EFI Capsule
//*****************************************************************************
// Capsule header
typedef struct EFI_CAPSULE_HEADER_ {
    EFI_GUID CapsuleGuid;
    LE_UINT32 HeaderSize;
    LE_UINT32 Flags;
    LE_UINT32 CapsuleImageSize;
} EFI_CAPSULE_HEADER;

// Capsule flags
#define EFI_CAPSULE_HEADER_FLAG_SETUP                 0x00000001
#define EFI_CAPSULE_HEADER_FLAG_PERSIST_ACROSS_RESET  0x00010000
#define EFI_CAPSULE_HEADER_FLAG_POPULATE_SYSTEM_TABLE 0x00020000
#define EFI_CAPSULE_HEADER_FLAG_INITIATE_RESET        0x00040000
// The upper 16 bits are the UEFI specification's, and it defines none above these three
#define EFI_CAPSULE_HEADER_FLAG_RESERVED 0xFFF80000

// Standard FMP capsule GUID
extern const UByteArray EFI_FMP_CAPSULE_GUID; // 6DCBD5ED-E82D-4C44-BDA1-7194199AD92A

// Standard EFI capsule GUID
extern const UByteArray EFI_CAPSULE_GUID; // 3B6686BD-0D76-4030-B70E-B5519E2FC5A0

// Intel capsule GUID
extern const UByteArray INTEL_CAPSULE_GUID; // 539182B9-ABB5-4391-B69A-E3A943F72FCC

// Lenovo capsule GUID
extern const UByteArray LENOVO_CAPSULE_GUID; // E20BAFD3-9914-4F4F-9537-3129E090EB3C

// Another Lenovo capsule GUID
extern const UByteArray LENOVO2_CAPSULE_GUID; // 25B5FE76-8243-4A5C-A9BD-7EE3246198B5

// Toshiba EFI Capsule header
typedef struct TOSHIBA_CAPSULE_HEADER_ {
    EFI_GUID CapsuleGuid;
    LE_UINT32 HeaderSize;
    LE_UINT32 FullSize;
    LE_UINT32 Flags;
} TOSHIBA_CAPSULE_HEADER;

// Toshiba capsule GUID
extern const UByteArray TOSHIBA_CAPSULE_GUID; // 3BE07062-1D51-45D2-832B-F093257ED461

// AMI Aptio extended capsule header
typedef struct APTIO_CAPSULE_HEADER_ {
    EFI_CAPSULE_HEADER CapsuleHeader;
    // offset in bytes from the beginning of the capsule header to the start of the capsule volume
    LE_UINT16 RomImageOffset;
    // offset to the table of the module descriptors in the capsule's volume that are included in the signature calculation
    LE_UINT16 RomLayoutOffset;
    //FW_CERTIFICATE   FWCert;
    //ROM_AREA         RomAreaMap[];
} APTIO_CAPSULE_HEADER;

// AMI Aptio signed extended capsule GUID
extern const UByteArray APTIO_SIGNED_CAPSULE_GUID; // 4A3CA68B-7723-48FB-803D-578CC1FEC44D

// AMI firmware key file: a raw section with the big-endian RSA-2048 modulus of the key the firmware trusts to
// sign capsules, whose exponent is 65537
extern const UByteArray AMI_FW_KEY_FILE_GUID; // 3FEEC852-F14C-4E7F-97FD-4C3A8C5BBECC

// MSI's file with the capsule header of the firmware, which also holds the key of the controller firmware
extern const UByteArray MSI_FW_CAPSULE_HEADER_FILE_GUID; // 414D94AD-998D-47D2-BFCD-4E882241DE32

// AMI Aptio unsigned extended capsule GUID
extern const UByteArray APTIO_UNSIGNED_CAPSULE_GUID; // 14EEBB90-890A-43DB-AED1-5D3C4588A418

//*****************************************************************************
// EFI Firmware Volume
//*****************************************************************************
// Firmware block map entry
// FvBlockMap ends with an entry {0x00000000, 0x00000000}
typedef struct EFI_FV_BLOCK_MAP_ENTRY_ {
    LE_UINT32 NumBlocks;
    LE_UINT32 Length;
} EFI_FV_BLOCK_MAP_ENTRY;

// Volume header
typedef struct EFI_FIRMWARE_VOLUME_HEADER_ {
    UINT8 ZeroVector[16];
    EFI_GUID FileSystemGuid;
    LE_UINT64 FvLength;
    LE_UINT32 Signature;
    LE_UINT32 Attributes;
    LE_UINT16 HeaderLength;
    LE_UINT16 Checksum;
    LE_UINT16 ExtHeaderOffset; //Reserved in Revision 1
    UINT8 Reserved;
    UINT8 Revision;
    //EFI_FV_BLOCK_MAP_ENTRY FvBlockMap[2];
} EFI_FIRMWARE_VOLUME_HEADER;

// Standard file system GUIDs
extern const UByteArray EFI_FIRMWARE_FILE_SYSTEM_GUID; // 7A9354D9-0468-444A-81CE-0BF617D890DF

extern const UByteArray EFI_FIRMWARE_FILE_SYSTEM2_GUID; // 8C8CE578-8A3D-4F1C-9935-896185C32DD3

extern const UByteArray EFI_FIRMWARE_FILE_SYSTEM3_GUID; // 5473C07A-3DCB-4DCA-BD6F-1E9689E7349A

// Vendor-specific file system GUIDs
extern const UByteArray EFI_APPLE_IMMUTABLE_FV_GUID; // 04ADEEAD-61FF-4D31-B6BA-64F8BF901F5A

extern const UByteArray EFI_APPLE_AUTHENTICATION_FV_GUID; // BD001B8C-6A71-487B-A14F-0C2A2DCF7A5D

extern const UByteArray EFI_APPLE_MICROCODE_VOLUME_GUID; // 153D2197-29BD-44DC-AC59-887F70E41A6B

// An Apple volume without a known name. Apple firmware lists it with its authentication and immutable FFS volumes
extern const UByteArray EFI_APPLE_E3B980A9_FV_GUID; // E3B980A9-5FE3-48E5-9B92-2798385A9027
#define EFI_APPLE_MICROCODE_VOLUME_HEADER_SIZE 0x100

extern const UByteArray EFI_APPLE_ROM_INFO_FILE_GUID; // B535ABF6-967D-43F2-B494-A1EB8E21A28E

extern const UByteArray EFI_INTEL_FILE_SYSTEM_GUID; // AD3FFFFF-D28B-44C4-9F13-9EA98A97F9F0

extern const UByteArray EFI_INTEL_FILE_SYSTEM2_GUID; // D6A1CD70-4B33-4994-A6EA-375F2CCC5437

extern const UByteArray EFI_SONY_FILE_SYSTEM_GUID; // 4F494156-AED6-4D64-A537-B8A5557BCEEC

extern const UByteArray EFI_HP_FILE_SYSTEM_GUID; // 372B56DF-CC9F-4817-AB97-0A10A92CEAA5

// Lenovo volumes of IA32 and of x64 DXE drivers, which hold FFSv2 files. Their header checksums are computed with
// the GUID 7A9354D9 in place of theirs, so they don't add up
extern const UByteArray EFI_LENOVO_IA32_FILE_SYSTEM_GUID; // 16B45DA2-7D70-4AEA-A58D-760E9ECB841D

extern const UByteArray EFI_LENOVO_X64_FILE_SYSTEM_GUID; // E360BDBA-C3CE-46BE-8F37-B231E5CB9F35

// Vector of volume GUIDs with FFSv2-compatible files
extern const std::vector<UByteArray> FFSv2Volumes;

// Vector of volume GUIDs with FFSv3-compatible files
extern const std::vector<UByteArray> FFSv3Volumes;

// Firmware volume signature
#define EFI_FV_SIGNATURE        0x4856465F // _FVH
#define EFI_FV_SIGNATURE_OFFSET 0x28

// Firmware volume attributes
// Revision 1
#define EFI_FVB_READ_DISABLED_CAP  0x00000001
#define EFI_FVB_READ_ENABLED_CAP   0x00000002
#define EFI_FVB_READ_STATUS        0x00000004
#define EFI_FVB_WRITE_DISABLED_CAP 0x00000008
#define EFI_FVB_WRITE_ENABLED_CAP  0x00000010
#define EFI_FVB_WRITE_STATUS       0x00000020
#define EFI_FVB_LOCK_CAP           0x00000040
#define EFI_FVB_LOCK_STATUS        0x00000080
#define EFI_FVB_STICKY_WRITE       0x00000200
#define EFI_FVB_MEMORY_MAPPED      0x00000400
#define EFI_FVB_ERASE_POLARITY     0x00000800
#define EFI_FVB_ALIGNMENT_CAP      0x00008000
#define EFI_FVB_ALIGNMENT_2        0x00010000
#define EFI_FVB_ALIGNMENT_4        0x00020000
#define EFI_FVB_ALIGNMENT_8        0x00040000
#define EFI_FVB_ALIGNMENT_16       0x00080000
#define EFI_FVB_ALIGNMENT_32       0x00100000
#define EFI_FVB_ALIGNMENT_64       0x00200000
#define EFI_FVB_ALIGNMENT_128      0x00400000
#define EFI_FVB_ALIGNMENT_256      0x00800000
#define EFI_FVB_ALIGNMENT_512      0x01000000
#define EFI_FVB_ALIGNMENT_1K       0x02000000
#define EFI_FVB_ALIGNMENT_2K       0x04000000
#define EFI_FVB_ALIGNMENT_4K       0x08000000
#define EFI_FVB_ALIGNMENT_8K       0x10000000
#define EFI_FVB_ALIGNMENT_16K      0x20000000
#define EFI_FVB_ALIGNMENT_32K      0x40000000
#define EFI_FVB_ALIGNMENT_64K      0x80000000
// Revision 2
#define EFI_FVB2_READ_DISABLED_CAP  0x00000001
#define EFI_FVB2_READ_ENABLED_CAP   0x00000002
#define EFI_FVB2_READ_STATUS        0x00000004
#define EFI_FVB2_WRITE_DISABLED_CAP 0x00000008
#define EFI_FVB2_WRITE_ENABLED_CAP  0x00000010
#define EFI_FVB2_WRITE_STATUS       0x00000020
#define EFI_FVB2_LOCK_CAP           0x00000040
#define EFI_FVB2_LOCK_STATUS        0x00000080
#define EFI_FVB2_STICKY_WRITE       0x00000200
#define EFI_FVB2_MEMORY_MAPPED      0x00000400
#define EFI_FVB2_ERASE_POLARITY     0x00000800
#define EFI_FVB2_READ_LOCK_CAP      0x00001000
#define EFI_FVB2_READ_LOCK_STATUS   0x00002000
#define EFI_FVB2_WRITE_LOCK_CAP     0x00004000
#define EFI_FVB2_WRITE_LOCK_STATUS  0x00008000
#define EFI_FVB2_ALIGNMENT          0x001F0000
#define EFI_FVB2_ALIGNMENT_1        0x00000000
#define EFI_FVB2_ALIGNMENT_2        0x00010000
#define EFI_FVB2_ALIGNMENT_4        0x00020000
#define EFI_FVB2_ALIGNMENT_8        0x00030000
#define EFI_FVB2_ALIGNMENT_16       0x00040000
#define EFI_FVB2_ALIGNMENT_32       0x00050000
#define EFI_FVB2_ALIGNMENT_64       0x00060000
#define EFI_FVB2_ALIGNMENT_128      0x00070000
#define EFI_FVB2_ALIGNMENT_256      0x00080000
#define EFI_FVB2_ALIGNMENT_512      0x00090000
#define EFI_FVB2_ALIGNMENT_1K       0x000A0000
#define EFI_FVB2_ALIGNMENT_2K       0x000B0000
#define EFI_FVB2_ALIGNMENT_4K       0x000C0000
#define EFI_FVB2_ALIGNMENT_8K       0x000D0000
#define EFI_FVB2_ALIGNMENT_16K      0x000E0000
#define EFI_FVB2_ALIGNMENT_32K      0x000F0000
#define EFI_FVB2_ALIGNMENT_64K      0x00100000
#define EFI_FVB2_ALIGNMENT_128K     0x00110000
#define EFI_FVB2_ALIGNMENT_256K     0x00120000
#define EFI_FVB2_ALIGNMENT_512K     0x00130000
#define EFI_FVB2_ALIGNMENT_1M       0x00140000
#define EFI_FVB2_ALIGNMENT_2M       0x00150000
#define EFI_FVB2_ALIGNMENT_4M       0x00160000
#define EFI_FVB2_ALIGNMENT_8M       0x00170000
#define EFI_FVB2_ALIGNMENT_16M      0x00180000
#define EFI_FVB2_ALIGNMENT_32M      0x00190000
#define EFI_FVB2_ALIGNMENT_64M      0x001A0000
#define EFI_FVB2_ALIGNMENT_128M     0x001B0000
#define EFI_FVB2_ALIGNMENT_256M     0x001C0000
#define EFI_FVB2_ALIGNMENT_512M     0x001D0000
#define EFI_FVB2_ALIGNMENT_1G       0x001E0000
#define EFI_FVB2_ALIGNMENT_2G       0x001F0000
#define EFI_FVB2_WEAK_ALIGNMENT     0x80000000

// Extended firmware volume header
typedef struct EFI_FIRMWARE_VOLUME_EXT_HEADER_ {
    EFI_GUID FvName;
    LE_UINT32 ExtHeaderSize;
} EFI_FIRMWARE_VOLUME_EXT_HEADER;

// Extended header entry
// The extended header entries follow each other and are
// terminated by ExtHeaderType EFI_FV_EXT_TYPE_END
#define EFI_FV_EXT_TYPE_END 0x0000
typedef struct EFI_FIRMWARE_VOLUME_EXT_ENTRY_ {
    LE_UINT16 ExtEntrySize;
    LE_UINT16 ExtEntryType;
} EFI_FIRMWARE_VOLUME_EXT_ENTRY;

// GUID that maps OEM file types to GUIDs
#define EFI_FV_EXT_TYPE_OEM_TYPE 0x0001
typedef struct EFI_FIRMWARE_VOLUME_EXT_HEADER_OEM_TYPE_ {
    EFI_FIRMWARE_VOLUME_EXT_ENTRY Header;
    LE_UINT32 TypeMask;
    //EFI_GUID                    Types[];
} EFI_FIRMWARE_VOLUME_EXT_HEADER_OEM_TYPE;

#define EFI_FV_EXT_TYPE_GUID_TYPE 0x0002
typedef struct EFI_FIRMWARE_VOLUME_EXT_ENTRY_GUID_TYPE_ {
    EFI_FIRMWARE_VOLUME_EXT_ENTRY Header;
    EFI_GUID FormatType;
    //UINT8 Data[];
} EFI_FIRMWARE_VOLUME_EXT_ENTRY_GUID_TYPE;

//*****************************************************************************
// EFI FFS File
//*****************************************************************************
// Integrity check
typedef union {
    struct {
        UINT8 Header;
        UINT8 File;
    } Checksum;
    LE_UINT16 TailReference; // Revision 1
    LE_UINT16 Checksum16;    // Revision 2
} EFI_FFS_INTEGRITY_CHECK;
// File header
typedef struct EFI_FFS_FILE_HEADER_ {
    EFI_GUID Name;
    EFI_FFS_INTEGRITY_CHECK IntegrityCheck;
    UINT8 Type;
    UINT8 Attributes;
    UINT8 Size[3];
    UINT8 State;
} EFI_FFS_FILE_HEADER;

// Large file header
typedef struct EFI_FFS_FILE_HEADER2_ {
    EFI_GUID Name;
    EFI_FFS_INTEGRITY_CHECK IntegrityCheck;
    UINT8 Type;
    UINT8 Attributes;
    UINT8 Size[3]; // Set to 0xFFFFFF or 0x000000
    UINT8 State;
    LE_UINT64 ExtendedSize;
} EFI_FFS_FILE_HEADER2;

// Lenovo large file header
typedef struct EFI_FFS_FILE_HEADER2_LENOVO_ {
    EFI_GUID Name;
    EFI_FFS_INTEGRITY_CHECK IntegrityCheck;
    UINT8 Type;
    UINT8 Attributes;
    UINT8 Size[3]; // Set to 0x000000
    UINT8 State;
    LE_UINT32 ExtendedSize;
} EFI_FFS_FILE_HEADER2_LENOVO;

// Standard data checksum, used if FFS_ATTRIB_CHECKSUM is clear
#define FFS_FIXED_CHECKSUM  0x5A
#define FFS_FIXED_CHECKSUM2 0xAA

// File types
#define EFI_FV_FILETYPE_ALL                   0x00
#define EFI_FV_FILETYPE_RAW                   0x01
#define EFI_FV_FILETYPE_FREEFORM              0x02
#define EFI_FV_FILETYPE_SECURITY_CORE         0x03
#define EFI_FV_FILETYPE_PEI_CORE              0x04
#define EFI_FV_FILETYPE_DXE_CORE              0x05
#define EFI_FV_FILETYPE_PEIM                  0x06
#define EFI_FV_FILETYPE_DRIVER                0x07
#define EFI_FV_FILETYPE_COMBINED_PEIM_DRIVER  0x08
#define EFI_FV_FILETYPE_APPLICATION           0x09
#define EFI_FV_FILETYPE_MM                    0x0A
#define EFI_FV_FILETYPE_FIRMWARE_VOLUME_IMAGE 0x0B
#define EFI_FV_FILETYPE_COMBINED_MM_DXE       0x0C
#define EFI_FV_FILETYPE_MM_CORE               0x0D
#define EFI_FV_FILETYPE_MM_STANDALONE         0x0E
#define EFI_FV_FILETYPE_MM_CORE_STANDALONE    0x0F
#define EFI_FV_FILETYPE_OEM_MIN               0xC0
#define PHOENIX_FILETYPE_FLASH_CODE           0xC3 // Specific to Phoenix images without FFS volumes
#define EFI_FV_FILETYPE_OEM_MAX               0xDF
#define EFI_FV_FILETYPE_DEBUG_MIN             0xE0
#define EFI_FV_FILETYPE_DEBUG_MAX             0xEF
#define EFI_FV_FILETYPE_PAD                   0xF0
#define EFI_FV_FILETYPE_FFS_MIN               0xF0
#define EFI_FV_FILETYPE_FFS_MAX               0xFF

// File attributes
#define FFS_ATTRIB_TAIL_PRESENT    0x01 // Valid only for revision 1 volumes
#define FFS_ATTRIB_RECOVERY        0x02 // Valid only for revision 1 volumes
#define FFS_ATTRIB_LARGE_FILE      0x01 // Valid only for FFSv3 volumes or FFSv2 volumes with Lenovo large files
#define FFS_ATTRIB_DATA_ALIGNMENT2 0x02 // Valid only for revision 2 volumes, added in UEFI PI 1.6
#define FFS_ATTRIB_FIXED           0x04
#define FFS_ATTRIB_DATA_ALIGNMENT  0x38
#define FFS_ATTRIB_CHECKSUM        0x40

// FFS alignment table
extern const UINT8 ffsAlignmentTable[];

// Extended FFS alignment table, added in UEFI PI 1.6
extern const UINT8 ffsAlignment2Table[];

// File states
#define EFI_FILE_HEADER_CONSTRUCTION 0x01
#define EFI_FILE_HEADER_VALID        0x02
#define EFI_FILE_DATA_VALID          0x04
#define EFI_FILE_MARKED_FOR_UPDATE   0x08
#define EFI_FILE_DELETED             0x10
#define EFI_FILE_HEADER_INVALID      0x20
#define EFI_FILE_ERASE_POLARITY      0x80 // Defined as "all other bits must be set to ERASE_POLARITY" in UEFI PI

// PEI apriori file
extern const UByteArray EFI_PEI_APRIORI_FILE_GUID; // 1B45CC0A-156A-428A-AF62-49864DA0E6E6

// DXE apriori file
extern const UByteArray EFI_DXE_APRIORI_FILE_GUID; // FC510EE7-FFDC-11D4-BD41-0080C73C8881

// Volume top file
extern const UByteArray EFI_FFS_VOLUME_TOP_FILE_GUID; // 1BA0062E-C779-4582-8566-336AE8F78F09

// AMI padding file GUID
extern const UByteArray EFI_FFS_PAD_FILE_GUID; // E4536585-7909-4A60-B5C6-ECDEA6EBFB5

// AMI DXE core file
extern const UByteArray AMI_CORE_DXE_GUID; // 5AE3F37E-4EAE-41AE-8240-35465B5E81EB

// EDK2 DXE core file
extern const UByteArray EFI_DXE_CORE_GUID; // D6A2CB7F-6A18-4E2F-B43B-9920A733700A

// AMD compressed raw file
extern const UByteArray AMD_COMPRESSED_RAW_FILE_GUID; //20BC8AC9-94D1-4208-AB28-5D673FD73487

// TE/PE files containing AMD microcode
extern const UByteArray AMD_MICROCODE_FILE_GUID; // DE3E049C-A218-4891-8658-5FC0FA84C788

// FFS size conversion routines
extern VOID uint32ToUint24(UINT32 size, UINT8* ffsSize);
extern UINT32 uint24ToUint32(const UINT8* ffsSize);
extern bool readValidFileHeader(const ByteReader & reader, const UINT64 offset, EFI_FFS_FILE_HEADER & header);

// Whether data is the body of a raw file outside a volume. To the normal parse such files are data, and what one
// holds stays with it: the brute-force search, which finds the files, would miss one cut into pieces
extern bool isBodyOfRawFile(const ByteReader & reader, const UINT32 offset, const UINT32 size);

//*****************************************************************************
// EFI FFS File Section
//*****************************************************************************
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

#define WIN_CERT_TYPE_EFI_GUID 0x0EF1

// AMD Zlib-compressed section header
typedef struct EFI_AMD_ZLIB_SECTION_HEADER_ {
    UINT8 ZeroHeader[0x14];
    LE_UINT32 CompressedSize;
    UINT8 ZeroFooter[0x100 - sizeof(UINT32) - 0x14];
    //UINT8  CompressedData[]
} EFI_AMD_ZLIB_SECTION_HEADER;

// Brotli-compressed section header
typedef struct EFI_BROTLI_SECTION_HEADER_ {
    LE_UINT64 DecompressedSize;
    LE_UINT64 ScratchBufferSize;
    //UINT8  CompressedData[]
} EFI_BROTLI_SECTION_HEADER;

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

// WIN_CERTIFICATE_UEFI_GUID.CertData
typedef struct EFI_CERT_BLOCK_RSA2048_SHA256_ {
    EFI_GUID HashType;
    UINT8 PublicKey[256];
    UINT8 Signature[256];
} EFI_CERT_BLOCK_RSA2048_SHA256;

extern const UByteArray EFI_HASH_ALGORITHM_SHA256_GUID; // 51AA59DE-FDF2-4EA3-BC63-875FB7842EE9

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
// EFI DXE Dependency Expression
//*****************************************************************************
#define EFI_DEP_OPCODE_SIZE 1

///
/// If present, this must be the first and only opcode,
/// EFI_DEP_BEFORE is only used by DXE drivers
///
#define EFI_DEP_BEFORE 0x00

///
/// If present, this must be the first and only opcode,
/// EFI_DEP_AFTER is only used by DXE drivers
///
#define EFI_DEP_AFTER 0x01

#define EFI_DEP_PUSH  0x02
#define EFI_DEP_AND   0x03
#define EFI_DEP_OR    0x04
#define EFI_DEP_NOT   0x05
#define EFI_DEP_TRUE  0x06
#define EFI_DEP_FALSE 0x07
#define EFI_DEP_END   0x08


///
/// If present, this must be the first opcode,
/// EFI_DEP_SOR is only used by DXE drivers
///
#define EFI_DEP_SOR 0x09

// Data of the startup code in padding files. The first is the address of the reset vector as 64 bits. The
// second is code for the block that comes to the top of the address space when the top two 64 KB blocks are
// swapped: it has a jump where the reset vector is then, and sets the lowest bit of CR0 for protected mode
#define RESET_VECTOR_ADDRESS                      0xFFFFFFF0UL
#define TOP_SWAP_STARTUP_BLOCK_SIZE               0x10000
#define TOP_SWAP_STARTUP_CODE_SIZE                0x80
#define TOP_SWAP_STARTUP_CODE_JUMP_OFFSET         0x70
#define TOP_SWAP_STARTUP_CODE_PROTECTED_MODE      "\x0F\x20\xC0\x0C\x01\x0F\x22\xC0"
#define TOP_SWAP_STARTUP_CODE_PROTECTED_MODE_SIZE 8

//*****************************************************************************
// X86 Reset Vector Data
//*****************************************************************************
typedef struct X86_RESET_VECTOR_DATA_ {
    UINT8 ApEntryVector[8]; // Base: 0xffffffd0
    UINT8 Reserved0[8];
    LE_UINT32 PeiCoreEntryPoint; // Base: 0xffffffe0
    UINT8 Reserved1[12];
    UINT8 ResetVector[8];     // Base: 0xfffffff0
    LE_UINT32 ApStartupSegment;  // Base: 0xfffffff8
    LE_UINT32 BootFvBaseAddress; // Base: 0xfffffffc
} X86_RESET_VECTOR_DATA;

#define X86_RESET_VECTOR_DATA_UNPOPULATED 0x12345678

//*****************************************************************************
// IFWI
//*****************************************************************************

// BPDT
#define BPDT_GREEN_SIGNATURE  0x000055AA
#define BPDT_YELLOW_SIGNATURE 0x00AA55AA

typedef struct BPDT_HEADER_ {
    LE_UINT32 Signature;
    LE_UINT16 NumEntries;
    UINT8 HeaderVersion;
    UINT8 RedundancyFlag; // Reserved zero in version 1
    LE_UINT32 Checksum;
    LE_UINT32 IfwiVersion;
    LE_UINT16 FitcMajor;
    LE_UINT16 FitcMinor;
    LE_UINT16 FitcHotfix;
    LE_UINT16 FitcBuild;
} BPDT_HEADER;

#define BPDT_HEADER_VERSION_1 1
#define BPDT_HEADER_VERSION_2 2

typedef struct BPDT_ENTRY_ {
    union {
        LittleEndianBits<UINT32, 0, 16> Type;
        LittleEndianBits<UINT32, 16, 1> SplitSubPartitionFirstPart;
        LittleEndianBits<UINT32, 17, 1> SplitSubPartitionSecondPart;
        LittleEndianBits<UINT32, 18, 1> CodeSubPartition;
        LittleEndianBits<UINT32, 19, 1> UmaCacheable;
        LittleEndianBits<UINT32, 20, 12> Reserved;
    };
    LE_UINT32 Offset;
    LE_UINT32 Size;
} BPDT_ENTRY;

// https://github.com/platomav/MEAnalyzer/blob/master/MEA.py#L10595
#define BPDT_ENTRY_TYPE_SMIP        0
#define BPDT_ENTRY_TYPE_RBEP        1
#define BPDT_ENTRY_TYPE_FTPR        2
#define BPDT_ENTRY_TYPE_UCOD        3
#define BPDT_ENTRY_TYPE_IBBP        4
#define BPDT_ENTRY_TYPE_S_BPDT      5
#define BPDT_ENTRY_TYPE_OBBP        6
#define BPDT_ENTRY_TYPE_NFTP        7
#define BPDT_ENTRY_TYPE_ISHC        8
#define BPDT_ENTRY_TYPE_DLMP        9
#define BPDT_ENTRY_TYPE_UEBP        10
#define BPDT_ENTRY_TYPE_UTOK        11
#define BPDT_ENTRY_TYPE_UFS_PHY     12
#define BPDT_ENTRY_TYPE_UFS_GPP_LUN 13
#define BPDT_ENTRY_TYPE_PMCP        14
#define BPDT_ENTRY_TYPE_IUNP        15
#define BPDT_ENTRY_TYPE_NVMC        16
#define BPDT_ENTRY_TYPE_UEP         17
#define BPDT_ENTRY_TYPE_WCOD        18
#define BPDT_ENTRY_TYPE_LOCL        19
#define BPDT_ENTRY_TYPE_OEMP        20
#define BPDT_ENTRY_TYPE_FITC        21
#define BPDT_ENTRY_TYPE_PAVP        22
#define BPDT_ENTRY_TYPE_IOMP        23
#define BPDT_ENTRY_TYPE_XPHY        24
#define BPDT_ENTRY_TYPE_TBTP        25
#define BPDT_ENTRY_TYPE_PLTS        26
#define BPDT_ENTRY_TYPE_RES27       27
#define BPDT_ENTRY_TYPE_RES28       28
#define BPDT_ENTRY_TYPE_RES29       29
#define BPDT_ENTRY_TYPE_RES30       30
#define BPDT_ENTRY_TYPE_DPHY        31
#define BPDT_ENTRY_TYPE_PCHC        32
#define BPDT_ENTRY_TYPE_ISIF        33
#define BPDT_ENTRY_TYPE_ISIC        34
#define BPDT_ENTRY_TYPE_HBMI        35
#define BPDT_ENTRY_TYPE_OMSM        36
#define BPDT_ENTRY_TYPE_GTGP        37
#define BPDT_ENTRY_TYPE_MDFI        38
#define BPDT_ENTRY_TYPE_PUNP        39
#define BPDT_ENTRY_TYPE_PHYP        40
#define BPDT_ENTRY_TYPE_SAMF        41
#define BPDT_ENTRY_TYPE_PPHY        42
#define BPDT_ENTRY_TYPE_GBST        43
#define BPDT_ENTRY_TYPE_TCCP        44
#define BPDT_ENTRY_TYPE_PSEP        45
#define BPDT_ENTRY_TYPE_EFW         46
#define BPDT_ENTRY_TYPE_EFWP        47
#define BPDT_ENTRY_TYPE_DCOD        48
#define BPDT_ENTRY_TYPE_PCOD        49
#define BPDT_ENTRY_TYPE_ADSP        50
#define BPDT_ENTRY_TYPE_SOCC        51
#define BPDT_ENTRY_TYPE_SOC_ESE     52
#define BPDT_ENTRY_TYPE_EFWS        53
#define BPDT_ENTRY_TYPE_SSPH        54
#define BPDT_ENTRY_TYPE_PMCS        55
#define BPDT_ENTRY_TYPE_ACOD        56
#define BPDT_ENTRY_TYPE_CNVI        57
// OSSE partitions. No source names these types, so they take the names
// of the CPD directories they hold
// clang-format off
#define BPDT_ENTRY_TYPE_OSSR        0x800
#define BPDT_ENTRY_TYPE_OSKM        0x801
#define BPDT_ENTRY_TYPE_OSRT        0x802
// clang-format on

// CPD
#define CPD_SIGNATURE 0x44504324 //$CPD

typedef struct CPD_REV1_HEADER_ {
    LE_UINT32 Signature;
    LE_UINT32 NumEntries;
    UINT8 HeaderVersion; // 1
    UINT8 EntryVersion;
    UINT8 HeaderLength;
    UINT8 HeaderChecksum;
    UINT8 ShortName[4];
} CPD_REV1_HEADER;

typedef struct CPD_REV2_HEADER_ {
    LE_UINT32 Signature;
    LE_UINT32 NumEntries;
    UINT8 HeaderVersion; // 2
    UINT8 EntryVersion;
    UINT8 HeaderLength;
    UINT8 Reserved;
    UINT8 ShortName[4];
    LE_UINT32 Checksum;
} CPD_REV2_HEADER;

typedef struct CPD_ENTRY_ {
    UINT8 EntryName[12];
    union {
        LittleEndianBits<UINT32, 0, 25> Offset;
        LittleEndianBits<UINT32, 25, 1> HuffmanCompressed;
        LittleEndianBits<UINT32, 26, 6> Reserved;
    } Offset;
    LE_UINT32 Length;
    LE_UINT32 Reserved;
} CPD_ENTRY;

typedef struct CPD_MANIFEST_HEADER_ {
    LE_UINT32 HeaderType;
    LE_UINT32 HeaderLength;
    LE_UINT32 HeaderVersion;
    LE_UINT32 Flags;
    LE_UINT32 Vendor;
    LE_UINT32 Date;
    LE_UINT32 Size;
    LE_UINT32 HeaderId;
    LE_UINT32 Reserved1;
    LE_UINT16 VersionMajor;
    LE_UINT16 VersionMinor;
    LE_UINT16 VersionBugfix;
    LE_UINT16 VersionBuild;
    LE_UINT32 SecurityVersion;
    UINT8 Reserved2[8];
    UINT8 Reserved3[64];
    LE_UINT32 ModulusSize;
    LE_UINT32 ExponentSize;
    //manifest_rsa_key_t public_key;
    //manifest_signature_t signature;
} CPD_MANIFEST_HEADER;

typedef struct CPD_EXTENTION_HEADER_ {
    LE_UINT32 Type;
    LE_UINT32 Length;
} CPD_EXTENTION_HEADER;

#define CPD_EXT_TYPE_SYSTEM_INFO             0
#define CPD_EXT_TYPE_INIT_SCRIPT             1
#define CPD_EXT_TYPE_FEATURE_PERMISSIONS     2
#define CPD_EXT_TYPE_PARTITION_INFO          3
#define CPD_EXT_TYPE_SHARED_LIB_ATTRIBUTES   4
#define CPD_EXT_TYPE_PROCESS_ATTRIBUTES      5
#define CPD_EXT_TYPE_THREAD_ATTRIBUTES       6
#define CPD_EXT_TYPE_DEVICE_TYPE             7
#define CPD_EXT_TYPE_MMIO_RANGE              8
#define CPD_EXT_TYPE_SPEC_FILE_PRODUCER      9
#define CPD_EXT_TYPE_MODULE_ATTRIBUTES       10
#define CPD_EXT_TYPE_LOCKED_RANGES           11
#define CPD_EXT_TYPE_CLIENT_SYSTEM_INFO      12
#define CPD_EXT_TYPE_USER_INFO               13
#define CPD_EXT_TYPE_KEY_MANIFEST            14
#define CPD_EXT_TYPE_SIGNED_PACKAGE_INFO     15
#define CPD_EXT_TYPE_ANTI_CLONING_SKU_ID     16
#define CPD_EXT_TYPE_CAVS                    17
#define CPD_EXT_TYPE_IMR_INFO                18
#define CPD_EXT_TYPE_BOOT_POLICY             19
#define CPD_EXT_TYPE_RCIP_INFO               20
#define CPD_EXT_TYPE_SECURE_TOKEN            21
#define CPD_EXT_TYPE_IFWI_PARTITION_MANIFEST 22
#define CPD_EXT_TYPE_FD_HASH                 23
#define CPD_EXT_TYPE_IOM_METADATA            24
#define CPD_EXT_TYPE_MGP_METADATA            25
#define CPD_EXT_TYPE_TBT_METADATA            26
#define CPD_EXT_TYPE_IV_METADATA             27 // In a metadata partition
#define CPD_EXT_TYPE_KEY_REVOCATION          27 // In a manifest
#define CPD_EXT_TYPE_IPL_METADATA            28 // In a metadata partition
#define CPD_EXT_TYPE_SUB_BINARY_INFO         28 // In a manifest
#define CPD_EXT_TYPE_RID_METADATA            29
#define CPD_EXT_TYPE_GMF_CERTIFICATE         30
#define CPD_EXT_TYPE_GMF_BODY                31
#define CPD_EXT_TYPE_KEY_MANIFEST_EXT        34
#define CPD_EXT_TYPE_SIGNED_PACKAGE_INFO_EXT 35
#define CPD_EXT_TYPE_PID_BINDING             36
#define CPD_EXT_TYPE_TARGET_PLATFORM_LIST    39
#define CPD_EXT_TYPE_PARTITION_ENCRYPTION    40
#define CPD_EXT_TYPE_ENCRYPTION_KEYS_LIST    42
// What type 43 means is unknown, so it keeps no name. OSSE key manifests end with it
#define CPD_EXT_TYPE_DWORD_LIST              43
#define CPD_EXT_TYPE_SPS_PLATFORM_ID         50
#define CPD_EXT_TYPE_SE_SVN                  51

typedef struct CPD_EXT_SIGNED_PACKAGE_INFO_MODULE_ {
    UINT8 Name[12];
    UINT8 Type;
    UINT8 HashAlgorithm;
    LE_UINT16 HashSize;
    LE_UINT32 MetadataSize;
    // UINT8  MetadataHash[]; with the actual hash size is 32 or 48 bytes
} CPD_EXT_SIGNED_PACKAGE_INFO_MODULE;

static const size_t CpdExtSignedPkgMetadataHashOffset = sizeof(CPD_EXT_SIGNED_PACKAGE_INFO_MODULE);

typedef struct CPD_EXT_SIGNED_PACKAGE_INFO_ {
    LE_UINT32 ExtensionType;
    LE_UINT32 ExtensionLength;
    UINT8 PackageName[4];
    LE_UINT32 Vcn;
    UINT8 UsageBitmap[16];
    LE_UINT32 Svn;
    UINT8 FwType;
    UINT8 FwSubType;
    UINT8 NvmCompatibility;
    UINT8 Reserved[13];
    // EXT_SIGNED_PACKAGE_INFO_MODULE Modules[];
} CPD_EXT_SIGNED_PACKAGE_INFO;

typedef struct CPD_EXT_MODULE_ATTRIBUTES_ {
    LE_UINT32 ExtensionType;
    LE_UINT32 ExtensionLength;
    UINT8 CompressionType;
    UINT8 Encryption;
    LE_UINT16 Reserved;
    LE_UINT32 UncompressedSize;
    LE_UINT32 CompressedSize;
    LE_UINT32 GlobalModuleId;
    // UINT8  ImageHash[]; with the actual hash size is 32 or 48 bytes
} CPD_EXT_MODULE_ATTRIBUTES;

static const size_t CpdExtModuleImageHashOffset = sizeof(CPD_EXT_MODULE_ATTRIBUTES);

#define CPD_EXT_MODULE_COMPRESSION_TYPE_UNCOMPRESSED 0
#define CPD_EXT_MODULE_COMPRESSION_TYPE_HUFFMAN      1
#define CPD_EXT_MODULE_COMPRESSION_TYPE_LZMA         2

typedef struct CPD_EXT_IFWI_PARTITION_MANIFEST_ {
    LE_UINT32 ExtensionType;
    LE_UINT32 ExtensionLength;
    UINT8 PartitionName[4];
    LE_UINT32 CompletePartitionLength;
    LE_UINT16 PartitionVersionMinor;
    LE_UINT16 PartitionVersionMajor;
    LE_UINT32 DataFormatVersion;
    LE_UINT32 InstanceId;
    union {
        LittleEndianBits<UINT32, 0, 1> SupportMultipleInstances;
        LittleEndianBits<UINT32, 1, 1> SupportApiVersionBasedUpdate;
        LittleEndianBits<UINT32, 2, 2> ActionOnUpdate;
        LittleEndianBits<UINT32, 4, 1> ObeyFullUpdateRules;
        LittleEndianBits<UINT32, 5, 1> IfrEnableOnly;
        LittleEndianBits<UINT32, 6, 1> AllowCrossPointUpdate;
        LittleEndianBits<UINT32, 7, 1> AllowCrossHotfixUpdate;
        LittleEndianBits<UINT32, 8, 1> PartialUpdateOnly;
        LittleEndianBits<UINT32, 9, 1> NotMeasured;
        LittleEndianBits<UINT32, 10, 22> ReservedFlags;
    };
    union {
        LittleEndianBits<UINT32, 0, 8> HashAlgorithm;
        LittleEndianBits<UINT32, 8, 24> HashSize;
    };
    UINT8 CompletePartitionHash[48];
    UINT8 Reserved[4];
} CPD_EXT_IFWI_PARTITION_MANIFEST;

// The private flags of an IFWI Partition Manifest extension follow its hash
#define CPD_EXT_IFWI_PARTITION_FLAG_PRIVATE_IGNORE_FWU_DISABLE_POLICY 0x00000001

// Entries follow the fixed part of an extension; their count is in the fixed part or follows from the length
typedef struct CPD_EXT_SYSTEM_INFO_ENTRY_ {
    UINT8 Name[4];
    LE_UINT16 VersionMinor;
    LE_UINT16 VersionMajor;
    LE_UINT16 UserId;
    UINT8 KeyUsage;
    UINT8 Flags;
} CPD_EXT_SYSTEM_INFO_ENTRY;

typedef struct CPD_EXT_INIT_SCRIPT_ {
    LE_UINT32 ExtensionType;
    LE_UINT32 ExtensionLength;
    LE_UINT32 Reserved;
    LE_UINT32 EntryCount;
} CPD_EXT_INIT_SCRIPT;

// Newer firmware adds a dword to each entry
typedef struct CPD_EXT_INIT_SCRIPT_ENTRY_ {
    UINT8 PartitionName[4];
    UINT8 ModuleName[12];
    LE_UINT32 InitFlowFlags;
    LE_UINT32 BootTypeFlags;
} CPD_EXT_INIT_SCRIPT_ENTRY;

typedef struct CPD_EXT_FEATURE_PERMISSIONS_ {
    LE_UINT32 ExtensionType;
    LE_UINT32 ExtensionLength;
    LE_UINT32 EntryCount;
} CPD_EXT_FEATURE_PERMISSIONS;

typedef struct CPD_EXT_FEATURE_PERMISSIONS_ENTRY_ {
    LE_UINT16 UserId;
    LE_UINT16 Reserved;
} CPD_EXT_FEATURE_PERMISSIONS_ENTRY;

typedef struct CPD_EXT_PARTITION_INFO_ {
    LE_UINT32 ExtensionType;
    LE_UINT32 ExtensionLength;
    UINT8 PartitionName[4];
    LE_UINT32 PartitionLength;
    UINT8 PartitionHash[32];
    LE_UINT32 Vcn;
    LE_UINT16 PartitionVersionMinor;
    LE_UINT16 PartitionVersionMajor;
    LE_UINT32 DataFormatVersion;
    LE_UINT32 InstanceId;
    LE_UINT32 Flags;
    UINT8 Reserved[20];
} CPD_EXT_PARTITION_INFO;

typedef struct CPD_EXT_PARTITION_INFO_MODULE_ {
    UINT8 Name[12];
    UINT8 Type;
    UINT8 Compression;
    LE_UINT16 Reserved;
    LE_UINT32 MetadataSize;
    UINT8 MetadataHash[32];
} CPD_EXT_PARTITION_INFO_MODULE;

typedef struct CPD_EXT_SHARED_LIB_ATTRIBUTES_ {
    LE_UINT32 ExtensionType;
    LE_UINT32 ExtensionLength;
    LE_UINT32 ContextSize;
    LE_UINT32 TotalAllocVirtualSpace;
    LE_UINT32 CodeBaseAddress;
    LE_UINT32 TlsSize;
    LE_UINT32 Reserved;
} CPD_EXT_SHARED_LIB_ATTRIBUTES;

// Group IDs, 16 bits each, follow
typedef struct CPD_EXT_PROCESS_ATTRIBUTES_ {
    LE_UINT32 ExtensionType;
    LE_UINT32 ExtensionLength;
    LE_UINT32 Flags;
    LE_UINT32 MainThreadId;
    LE_UINT32 CodeBaseAddress;
    LE_UINT32 UncompressedCodeSize;
    LE_UINT32 Cm0HeapSize;
    LE_UINT32 BssSize;
    LE_UINT32 DefaultHeapSize;
    LE_UINT32 MainThreadEntry;
    LE_UINT32 AllowedSysCalls[3];
    LE_UINT16 UserId;
    LE_UINT32 Reserved0;
    LE_UINT16 Reserved1;
    LE_UINT64 Reserved2;
} CPD_EXT_PROCESS_ATTRIBUTES;

typedef struct CPD_EXT_THREAD_ENTRY_ {
    LE_UINT32 StackSize;
    LE_UINT32 Flags;
    LE_UINT32 SchedulingPolicy;
    LE_UINT32 Reserved;
} CPD_EXT_THREAD_ENTRY;

typedef struct CPD_EXT_DEVICE_ENTRY_ {
    LE_UINT32 DeviceId;
    LE_UINT32 Reserved;
} CPD_EXT_DEVICE_ENTRY;

typedef struct CPD_EXT_MMIO_RANGE_ENTRY_ {
    LE_UINT32 BaseAddress;
    LE_UINT32 SizeLimit;
    LE_UINT32 Flags;
} CPD_EXT_MMIO_RANGE_ENTRY;

typedef struct CPD_EXT_SPEC_FILE_PRODUCER_ {
    LE_UINT32 ExtensionType;
    LE_UINT32 ExtensionLength;
    LE_UINT16 MajorNumber;
    LE_UINT16 Flags;
} CPD_EXT_SPEC_FILE_PRODUCER;

typedef struct CPD_EXT_SPEC_FILE_PRODUCER_ENTRY_ {
    UINT8 Name[12];
    LE_UINT16 AccessMode;
    LE_UINT16 UserId;
    LE_UINT16 GroupId;
    UINT8 MinorNumber;
    UINT8 Reserved0;
    LE_UINT32 Reserved1;
} CPD_EXT_SPEC_FILE_PRODUCER_ENTRY;

typedef struct CPD_EXT_LOCKED_RANGE_ENTRY_ {
    LE_UINT32 RangeBase;
    LE_UINT32 RangeSize;
} CPD_EXT_LOCKED_RANGE_ENTRY;

typedef struct CPD_EXT_CLIENT_SYSTEM_INFO_ {
    LE_UINT32 ExtensionType;
    LE_UINT32 ExtensionLength;
    LE_UINT32 FwSkuCapabilities;
    LE_UINT32 FwSkuCapabilitiesReserved[7];
    LE_UINT32 FwSkuAttributes;
    LE_UINT32 FwSkuAttributesReserved;
} CPD_EXT_CLIENT_SYSTEM_INFO;

// Most firmware adds a working directory, CpdExtUserInfoWorkingDirSize bytes, to each entry
typedef struct CPD_EXT_USER_INFO_ENTRY_ {
    LE_UINT16 UserId;
    LE_UINT16 Reserved;
    LE_UINT32 NvStorageQuota;
    LE_UINT32 RamStorageQuota;
    LE_UINT32 WopQuota;
} CPD_EXT_USER_INFO_ENTRY;

static const UINT32 CpdExtUserInfoWorkingDirSize = 36;

typedef struct CPD_EXT_KEY_MANIFEST_ {
    LE_UINT32 ExtensionType;
    LE_UINT32 ExtensionLength;
    LE_UINT32 KeyManifestType;
    LE_UINT32 KeyManifestSvn;
    LE_UINT16 OemId;
    UINT8 KeyManifestId;
    UINT8 Reserved[17];
} CPD_EXT_KEY_MANIFEST;

// The key hash, HashSize bytes, follows
typedef struct CPD_EXT_KEY_MANIFEST_ENTRY_ {
    UINT8 UsageBitmap[16];
    UINT8 Reserved[16];
    UINT8 Policy;
    UINT8 HashAlgorithm;
    LE_UINT16 HashSize;
} CPD_EXT_KEY_MANIFEST_ENTRY;

typedef struct CPD_EXT_ANTI_CLONING_SKU_ID_ {
    LE_UINT32 ExtensionType;
    LE_UINT32 ExtensionLength;
    LE_UINT32 SkuType;
    UINT8 Reserved[16];
} CPD_EXT_ANTI_CLONING_SKU_ID;

// A 32- or 48-byte hash, two dwords and 16 reserved bytes follow
typedef struct CPD_EXT_ANTI_CLONING_SKU_ID_ENTRY_ {
    LE_UINT32 Chunk;
    LE_UINT32 Size;
    UINT8 Day;
    UINT8 Month;
    LE_UINT16 Year;
} CPD_EXT_ANTI_CLONING_SKU_ID_ENTRY;

static const UINT32 CpdExtAntiCloningSkuIdEntryTailSize = 24;

typedef struct CPD_EXT_IMR_INFO_ {
    LE_UINT32 ExtensionType;
    LE_UINT32 ExtensionLength;
    LE_UINT32 EntryCount;
    UINT8 Reserved[16];
} CPD_EXT_IMR_INFO;

// No source names the fields of an IMR Info entry
static const UINT32 CpdExtImrInfoEntrySize = 56;

typedef struct CPD_EXT_BOOT_POLICY_ {
    LE_UINT32 ExtensionType;
    LE_UINT32 ExtensionLength;
    LE_UINT32 NemDataPages;
    LE_UINT32 IbblHashAlgorithm;
    LE_UINT32 IbblHashSize;
    UINT8 IbblHash[32];
    LE_UINT32 IbbHashAlgorithm;
    LE_UINT32 IbbHashSize;
    UINT8 IbbHash[32];
    LE_UINT32 ObbHashAlgorithm;
    LE_UINT32 ObbHashSize;
    UINT8 ObbHash[32];
    LE_UINT32 IbbFlags;
    LE_UINT64 IbbMchBar;
    LE_UINT64 IbbVtdBar;
    LE_UINT32 PmrlBase;
    LE_UINT32 PmrlLimit;
    LE_UINT32 PmrhBase;
    LE_UINT32 PmrhLimit;
    LE_UINT32 IbbEntryPoint;
    LE_UINT32 IbbSegmentCount;
    LE_UINT32 VendorAttributesSize;
} CPD_EXT_BOOT_POLICY;

// IOM, MGP and TBT metadata hold hashes; the hash, HashSize bytes, follows each entry
typedef struct CPD_EXT_TCSS_METADATA_ {
    LE_UINT32 ExtensionType;
    LE_UINT32 ExtensionLength;
    LE_UINT32 Reserved;
} CPD_EXT_TCSS_METADATA;

typedef struct CPD_EXT_TCSS_HASH_ENTRY_ {
    LE_UINT32 HashType;
    LE_UINT32 HashAlgorithm;
    LE_UINT32 HashSize;
} CPD_EXT_TCSS_HASH_ENTRY;

// Types 1Bh and 1Ch mean one thing in a metadata partition and another in a manifest
typedef struct CPD_EXT_IV_METADATA_ {
    LE_UINT32 ExtensionType;
    LE_UINT32 ExtensionLength;
    UINT8 Iv[16];
    UINT8 ImageHash[48];
} CPD_EXT_IV_METADATA;

// Extension 43: a count, then that many dwords
typedef struct CPD_EXT_DWORD_LIST_ {
    LE_UINT32 ExtensionType;
    LE_UINT32 ExtensionLength;
    LE_UINT32 EntryCount;
} CPD_EXT_DWORD_LIST;

typedef struct CPD_EXT_SUB_BINARY_INFO_ {
    LE_UINT32 ExtensionType;
    LE_UINT32 ExtensionLength;
    LE_UINT32 EntryCount;
    UINT8 Reserved[8];
} CPD_EXT_SUB_BINARY_INFO;

typedef struct CPD_EXT_SUB_BINARY_INFO_ENTRY_ {
    UINT8 Name[12];
    LE_UINT16 VersionMajor;
    LE_UINT16 VersionMinor;
    LE_UINT16 VersionHotfix;
    LE_UINT16 VersionBuild;
    LE_UINT32 Metadata;
} CPD_EXT_SUB_BINARY_INFO_ENTRY;

typedef struct CPD_EXT_IPL_METADATA_ {
    LE_UINT32 ExtensionType;
    LE_UINT32 ExtensionLength;
    LE_UINT32 Parameters[4];
    LE_UINT64 Reserved;
} CPD_EXT_IPL_METADATA;

typedef struct CPD_EXT_RID_METADATA_ {
    LE_UINT32 ExtensionType;
    LE_UINT32 ExtensionLength;
    LE_UINT32 Reserved;
    LE_UINT16 Rids[16];
} CPD_EXT_RID_METADATA;

typedef struct CPD_EXT_GMF_CERTIFICATE_ {
    LE_UINT32 ExtensionType;
    LE_UINT32 ExtensionLength;
    LE_UINT32 CertificateSize;
} CPD_EXT_GMF_CERTIFICATE;

typedef struct CPD_EXT_KEY_MANIFEST_V2_ {
    LE_UINT32 ExtensionType;
    LE_UINT32 ExtensionLength;
    LE_UINT32 KeyManifestType;
    LE_UINT16 OemId;
    UINT8 KeyManifestId;
    UINT8 KeyInfoType;
    LE_UINT32 EpsKeyType;
    UINT8 Reserved[7];
    UINT8 KeyCount;
} CPD_EXT_KEY_MANIFEST_V2;

// Older firmware keeps the usage in 16 bits, with the key type's byte zero
typedef struct CPD_EXT_KEY_MANIFEST_V2_ENTRY_ {
    UINT8 Usage;
    UINT8 KeyType;
    UINT8 Flags;
    UINT8 HashAlgorithm;
    UINT8 MinimalSvn;
    UINT8 Reserved[3];
    UINT8 Hash[48];
} CPD_EXT_KEY_MANIFEST_V2_ENTRY;

typedef struct CPD_EXT_SIGNED_PACKAGE_INFO_V2_ {
    LE_UINT32 ExtensionType;
    LE_UINT32 ExtensionLength;
    UINT8 PackageName[4];
    LE_UINT32 Vcn;
    LE_UINT32 Svn;
    UINT8 Usage;
    UINT8 Reserved0;
    UINT8 FwType;
    UINT8 FwSubType;
    UINT8 ModuleCount;
    UINT8 Reserved[15];
} CPD_EXT_SIGNED_PACKAGE_INFO_V2;

typedef struct CPD_EXT_PARTITION_ENCRYPTION_INFO_ {
    LE_UINT32 ExtensionType;
    LE_UINT32 ExtensionLength;
    UINT8 TestVector[16];
    UINT8 TestVectorIv[16];
    UINT8 Reserved[7];
    UINT8 WrapKeySvn;
    UINT8 WrappedCekIv[16];
    UINT8 WrappedCek[32];
} CPD_EXT_PARTITION_ENCRYPTION_INFO;

typedef struct CPD_EXT_SPS_PLATFORM_ID_ {
    LE_UINT32 ExtensionType;
    LE_UINT32 ExtensionLength;
    UINT8 FwType[2];
    UINT8 Platform[2];
    LE_UINT32 Reserved;
} CPD_EXT_SPS_PLATFORM_ID;

//*****************************************************************************
// Encrypted volume
//*****************************************************************************
// The file of the main volume can hold this header, the encrypted data and an ECDSA signature. The size in the
// header of such a file is the one it had before the encryption, which is smaller
#define ENCRYPTED_DATA_SIGNATURE      0x534F4942UL // BIOS
#define ENCRYPTED_DATA_BLOCK_SIZE     16
#define ENCRYPTED_DATA_SIGNATURE_SIZE 0x48 // Room for the longest signature with a key of 256 bits

typedef struct ENCRYPTED_DATA_HEADER_ {
    LE_UINT32 Signature;
    LE_UINT32 TotalSize; // With this header and the signature
    UINT8 Unknown[8];
} ENCRYPTED_DATA_HEADER;

//
// AMI ROM Hole files
//
extern const UByteArray AMI_ROM_HOLE_FILE_GUID_0;  // 05CA01FC-0FC1-11DC-9011-00173153EBA8
extern const UByteArray AMI_ROM_HOLE_FILE_GUID_1;  // 05CA01FD-0FC1-11DC-9011-00173153EBA8
extern const UByteArray AMI_ROM_HOLE_FILE_GUID_2;  // 05CA01FE-0FC1-11DC-9011-00173153EBA8
extern const UByteArray AMI_ROM_HOLE_FILE_GUID_3;  // 05CA01FF-0FC1-11DC-9011-00173153EBA8
extern const UByteArray AMI_ROM_HOLE_FILE_GUID_4;  // 05CA0200-0FC1-11DC-9011-00173153EBA8
extern const UByteArray AMI_ROM_HOLE_FILE_GUID_5;  // 05CA0201-0FC1-11DC-9011-00173153EBA8
extern const UByteArray AMI_ROM_HOLE_FILE_GUID_6;  // 05CA0202-0FC1-11DC-9011-00173153EBA8
extern const UByteArray AMI_ROM_HOLE_FILE_GUID_7;  // 05CA0203-0FC1-11DC-9011-00173153EBA8
extern const UByteArray AMI_ROM_HOLE_FILE_GUID_8;  // 05CA0204-0FC1-11DC-9011-00173153EBA8
extern const UByteArray AMI_ROM_HOLE_FILE_GUID_9;  // 05CA0205-0FC1-11DC-9011-00173153EBA8
extern const UByteArray AMI_ROM_HOLE_FILE_GUID_10; // 05CA0206-0FC1-11DC-9011-00173153EBA8
extern const UByteArray AMI_ROM_HOLE_FILE_GUID_11; // 05CA0207-0FC1-11DC-9011-00173153EBA8
extern const UByteArray AMI_ROM_HOLE_FILE_GUID_12; // 05CA0208-0FC1-11DC-9011-00173153EBA8
extern const UByteArray AMI_ROM_HOLE_FILE_GUID_13; // 05CA0209-0FC1-11DC-9011-00173153EBA8
extern const UByteArray AMI_ROM_HOLE_FILE_GUID_14; // 05CA020A-0FC1-11DC-9011-00173153EBA8
extern const UByteArray AMI_ROM_HOLE_FILE_GUID_15; // 05CA020B-0FC1-11DC-9011-00173153EBA8

//
// HP ROM layout file
//
extern const UByteArray HP_ROM_LAYOUT_FILE_GUID; // A2C45DA7-D068-48F7-8916-8D0573E7D850

// File with the end of the flash in HP's backup of the boot block
extern const UByteArray HP_BOOT_BLOCK_BIOS_FILE_GUID; // 6C2625BF-FCEF-4F5E-A3A0-7AB20086C4FB

// File with the RSA-2048 public key of HP's signatures, big-endian
extern const UByteArray HP_PUBLIC_KEY_FILE_GUID; // D1500A61-B121-4468-819C-FA54D7513E51

// Dell's volume of hash tables
extern const UByteArray DELL_HASH_TABLE_VOLUME_GUID; // 41218296-CE80-41FC-BDF3-001CBD0395C7

//
// Insyde Flash Device Map
//
#define INSYDE_FLASH_DEVICE_MAP_SIGNATURE 0x4D444648 // HFDM

typedef struct _INSYDE_FLASH_DEVICE_MAP_HEADER {
    LE_UINT32 Signature;
    LE_UINT32 Size;
    LE_UINT32 DataOffset;
    LE_UINT32 EntrySize;
    UINT8 EntryFormat;
    UINT8 Revision;
    UINT8 ExtensionCount;
    UINT8 Checksum;
    LE_UINT64 FdBaseAddress;
    //INSYDE_FLASH_DEVICE_MAP_EXTENSION Extensions[ExtensionCount];
} INSYDE_FLASH_DEVICE_MAP_HEADER;

typedef struct _INSYDE_FLASH_DEVICE_MAP_EXTENSION {
    LE_UINT16 EntryOffset;
    LE_UINT16 EntryCount;
} INSYDE_FLASH_DEVICE_MAP_EXTENSION;

typedef struct _INSYDE_FLASH_DEVICE_MAP_ENTRY {
    EFI_GUID RegionTypeGuid;
    UINT8 RegionId[16];
    LE_UINT64 RegionOffset;
    LE_UINT64 RegionSize;
    LE_UINT32 Attributes;
    //UINT8    Hash[]; // Size depends on EntryFormat and EntrySize of the header
} INSYDE_FLASH_DEVICE_MAP_ENTRY;

#define INSYDE_FLASH_DEVICE_MAP_ENTRY_ATTRIBUTE_MODIFIABLE 0x00000001
#define INSYDE_FLASH_DEVICE_MAP_ENTRY_ATTRIBUTE_IGNORED    0x00000002

extern const UByteArray INSYDE_FLASH_MAP_REGION_AUX_FV_GUID;
extern const UByteArray INSYDE_FLASH_MAP_REGION_BOOT_FV_GUID;
extern const UByteArray INSYDE_FLASH_MAP_REGION_BVDT_GUID;
extern const UByteArray INSYDE_FLASH_MAP_REGION_EC_GUID;
extern const UByteArray INSYDE_FLASH_MAP_REGION_FTW_BACKUP_GUID;
extern const UByteArray INSYDE_FLASH_MAP_REGION_FTW_STATE_GUID;
extern const UByteArray INSYDE_FLASH_MAP_REGION_FV_GUID;
extern const UByteArray INSYDE_FLASH_MAP_REGION_FV_OTHER_GUID;
extern const UByteArray INSYDE_FLASH_MAP_REGION_FLASH_DEVICE_MAP_GUID;
extern const UByteArray INSYDE_FLASH_MAP_REGION_GPNV_GUID;
extern const UByteArray INSYDE_FLASH_MAP_REGION_LICENSE_GUID;
extern const UByteArray INSYDE_FLASH_MAP_REGION_LOGO_GUID;
extern const UByteArray INSYDE_FLASH_MAP_REGION_MICROCODE_GUID;
extern const UByteArray INSYDE_FLASH_MAP_REGION_MSDM_TABLE_GUID;
extern const UByteArray INSYDE_FLASH_MAP_REGION_MULTI_CONFIG_GUID;
extern const UByteArray INSYDE_FLASH_MAP_REGION_ODM_GUID;
extern const UByteArray INSYDE_FLASH_MAP_REGION_OEM_GUID;
extern const UByteArray INSYDE_FLASH_MAP_REGION_PASSWORD_GUID;
extern const UByteArray INSYDE_FLASH_MAP_REGION_SMBIOS_EVENT_LOG_GUID;
extern const UByteArray INSYDE_FLASH_MAP_REGION_SMBIOS_UPDATE_GUID;
extern const UByteArray INSYDE_FLASH_MAP_REGION_VAR_GUID;
extern const UByteArray INSYDE_FLASH_MAP_REGION_VAR_DEFAULT_GUID;
extern const UByteArray INSYDE_FLASH_MAP_REGION_UNKNOWN_GUID;
extern const UByteArray INSYDE_FLASH_MAP_REGION_UNUSED_GUID;
extern const UByteArray INSYDE_FLASH_MAP_REGION_USB_OPTION_ROM_GUID;
extern const UByteArray INSYDE_FLASH_MAP_REGION_DXE_FV_GUID;
extern const UByteArray INSYDE_FLASH_MAP_REGION_PEI_FV_GUID;
extern const UByteArray INSYDE_FLASH_MAP_REGION_UNSIGNED_FV_GUID;
extern const UByteArray INSYDE_FLASH_MAP_REGION_FACTORY_COPY_GUID;
extern const UByteArray INSYDE_FLASH_MAP_REGION_OPTION_ROM_GUID;
extern const UByteArray INSYDE_FLASH_MAP_REGION_BDF_OPTION_ROM_GUID;
extern const UByteArray INSYDE_FLASH_MAP_REGION_VERB_TABLE_GUID;

// Lenovo-specific
extern const UByteArray INSYDE_FLASH_MAP_REGION_LENOVO_VARIABLE1_GUID;
extern const UByteArray INSYDE_FLASH_MAP_REGION_LENOVO_VARIABLE2_GUID;
extern const UByteArray INSYDE_FLASH_MAP_REGION_LENOVO_EEPROM_GUID;
extern const UByteArray INSYDE_FLASH_MAP_REGION_LENOVO_SUPERVISOR_PASSWORD_GUID;
extern const UByteArray INSYDE_FLASH_MAP_REGION_LENOVO_USER_PASSWORD_GUID;
extern const UByteArray INSYDE_FLASH_MAP_REGION_LENOVO_SLP20_GUID;
extern const UByteArray INSYDE_FLASH_MAP_REGION_LENOVO_COMPUTRACE_GUID;
extern const UByteArray INSYDE_FLASH_MAP_REGION_LENOVO_CUSTOM_MULTI_LOGO_GUID;
extern const UByteArray INSYDE_FLASH_MAP_REGION_LENOVO_RESERVED_GUID;
extern const UByteArray INSYDE_FLASH_MAP_REGION_LENOVO_COMPUTRACE_FV_GUID;
extern const UByteArray INSYDE_FLASH_MAP_REGION_LENOVO_BACKUP_IBB_GUID;
extern const UByteArray INSYDE_FLASH_MAP_REGION_LENOVO_VARIABLE_DEBUG_GUID;
extern const UByteArray INSYDE_FLASH_MAP_REGION_LENOVO_VARIABLE_SUB1_GUID;
extern const UByteArray INSYDE_FLASH_MAP_REGION_LENOVO_VARIABLE_SUB2_GUID;
//
// Dell variables
//
#define DVAR_STORE_SIGNATURE 0x52415644

typedef struct _DVAR_STORE_HEADER {
    LE_UINT32 Signature;
    LE_UINT32 StoreSizeC;
    UINT8 FlagsC;
    // DVAR_ENTRY Entries[];
} DVAR_STORE_HEADER;

typedef struct _DVAR_ENTRY_HEADER {
    UINT8 StateC; // Values are stored in 2-complement format, can be converted with (Val = 0xFF - ValC)
    UINT8 FlagsC;
    UINT8 TypeC;
    UINT8 AttributesC;
    UINT8 NamespaceIdC;
    // The rest is variable depending on Flags and Types
    // EFI_GUID NamespaceGuid;
    // UINT8 or UINT16 NameId, or UINT8 NameSize and NameSize characters;
    // UINT8 or UINT16 DataSize;
    // UINT8 Data[DataSize];
} DVAR_ENTRY_HEADER;

#define DVAR_ENTRY_STATE_STORING  0x01
#define DVAR_ENTRY_STATE_STORED   0x05
#define DVAR_ENTRY_STATE_DELETING 0x15
#define DVAR_ENTRY_STATE_DELETED  0x55

// The name is an ID, or a string of plain characters after a UINT8 length
#define DVAR_ENTRY_FLAG_NAME_STRING 0x01
#define DVAR_ENTRY_FLAG_NAME_ID     0x02
// This kind of variables is used to store namespace guids, the "deleted" state for them is ignored
#define DVAR_ENTRY_FLAG_NAMESPACE_GUID 0x04

// Bit 0 stands for a data size of 16 bits, bit 2 for a name ID of 16 bits. Entries with a string for a name have
// the first two of these types
#define DVAR_ENTRY_TYPE_NAME_ID_8_DATA_SIZE_8   0x00 // Both NameId and DataSize are UINT8
#define DVAR_ENTRY_TYPE_DATA_SIZE_16            0x01 // DataSize is UINT16, there is no NameId
#define DVAR_ENTRY_TYPE_NAME_ID_16_DATA_SIZE_8  0x04 // NameId is UINT16, DataSize is UINT8
#define DVAR_ENTRY_TYPE_NAME_ID_16_DATA_SIZE_16 0x05 // Both NameId and DataSize are UINT16

// Restore previous packing rules
#pragma pack(pop)

#endif // FFS_H
