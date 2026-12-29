/* uefi_file.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The files of firmware volumes.
 */

#ifndef UEFI_FILE_H
#define UEFI_FILE_H

#include "../../basetypes.h"
#include "../../bytereader.h"
#include "../../messages.h"
#include "../../records.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"
#include "../../ustring.h"

#pragma pack(push, 1)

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

#define FFS_LARGEST_SHORT_FILE 0xFFFFFF // A larger file needs one of the headers below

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
#define EFI_FILE_UNUSED_STATE_BITS   0xC0 // Never written, so they keep the erase polarity

// PEI apriori file
extern const UByteArray EFI_PEI_APRIORI_FILE_GUID; // 1B45CC0A-156A-428A-AF62-49864DA0E6E6

// DXE apriori file
extern const UByteArray EFI_DXE_APRIORI_FILE_GUID; // FC510EE7-FFDC-11D4-BD41-0080C73C8881

// Volume top file
extern const UByteArray EFI_FFS_VOLUME_TOP_FILE_GUID; // 1BA0062E-C779-4582-8566-336AE8F78F09

// AMI padding file GUID
extern const UByteArray EFI_FFS_PAD_FILE_GUID; // E4536585-7909-4A60-B5C6-ECDEA6EBFB54

// AMI DXE core file
extern const UByteArray AMI_CORE_DXE_GUID; // 5AE3F37E-4EAE-41AE-8240-35465B5E81EB

// EDK2 DXE core file
extern const UByteArray EFI_DXE_CORE_GUID; // D6A2CB7F-6A18-4E2F-B43B-9920A733700A

// AMD compressed raw file
extern const UByteArray AMD_COMPRESSED_RAW_FILE_GUID; //20BC8AC9-94D1-4208-AB28-5D673FD73487

// TE/PE files containing AMD microcode
extern const UByteArray AMD_MICROCODE_FILE_GUID; // DE3E049C-A218-4891-8658-5FC0FA84C788

extern bool readValidFileHeader(const ByteReader & reader, const UINT64 offset, EFI_FFS_FILE_HEADER & header);

// Whether data is the body of a raw file outside a volume. To the normal parse such files are data, and what one
// holds stays with it: the brute-force search, which finds the files, would miss one cut into pieces
extern bool isBodyOfRawFile(const ByteReader & reader, const UINT32 offset, const UINT32 size);

// Data of the startup code in padding files. The first is the address of the reset vector as 64 bits. The
// second is code for the block that comes to the top of the address space when the top two 64 KB blocks are
// swapped: it has a jump where the reset vector is then, and sets the lowest bit of CR0 for protected mode
#define RESET_VECTOR_ADDRESS                      0xFFFFFFF0UL
#define TOP_SWAP_STARTUP_BLOCK_SIZE               0x10000
#define TOP_SWAP_STARTUP_CODE_SIZE                0x80
#define TOP_SWAP_STARTUP_CODE_JUMP_OFFSET         0x70
#define TOP_SWAP_STARTUP_CODE_PROTECTED_MODE      "\x0F\x20\xC0\x0C\x01\x0F\x22\xC0"
#define TOP_SWAP_STARTUP_CODE_PROTECTED_MODE_SIZE 8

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

//*****************************************************************************
// X86 Reset Vector Data
//*****************************************************************************
typedef struct X86_RESET_VECTOR_DATA_ {
    UINT8 ApEntryVector[8]; // Base: 0xffffffd0
    UINT8 Reserved0[8];
    LE_UINT32 PeiCoreEntryPoint; // Base: 0xffffffe0
    UINT8 Reserved1[12];
    UINT8 ResetVector[8];        // Base: 0xfffffff0
    LE_UINT32 ApStartupSegment;  // Base: 0xfffffff8
    LE_UINT32 BootFvBaseAddress; // Base: 0xfffffffc
} X86_RESET_VECTOR_DATA;

// The instructions the reset vector starts with, here and at the end of AMD's BIOS binaries, and that the startup
// code of a top swap block jumps with
#define X86_NOP_OPCODE       0x90 // No operation
#define X86_TWO_BYTE_OPCODE  0x0F // The first byte of WBINVD (0F 09), which writes back and empties the caches
#define X86_WBINVD_OPCODE    0x09 // The second byte of WBINVD
#define X86_JMP_NEAR_OPCODE  0xE9 // A jump by a 16-bit distance
#define X86_JMP_FAR_OPCODE   0xEA // A jump to an offset in another segment
#define X86_JMP_SHORT_OPCODE 0xEB // A jump by an 8-bit distance

#pragma pack(pop)

struct ParserContext;
struct RawAreaItem;
struct RawAreaSearch;
struct VolumeEntries;

// The data alignment of a file takes bits 3 to 5 of its attributes
#define FFS_ATTRIB_DATA_ALIGNMENT_SHIFT 3

// The name of a file type
UString fileTypeToUString(const UINT8 type);
bool isKnownFileType(const UINT8 type);
// Whether the header of a file sums to 0 without its state and the checksum of its body
bool hasRightHeaderChecksum(const UByteArray & volume, const UINT32 fileOffset, const UINT8 ffsVersion,
                            const UINT8 revision);

namespace FileMessages {
enum FileMessage {
    SizeInvalid = MessageFormats::File + 1,
    HeaderFailed = MessageFormats::File + 2,
    FilesNotAligned = MessageFormats::File + 3,
    AlignmentBytesUnexpected = MessageFormats::File + 4,
    DuplicateGuid = MessageFormats::File + 5,
    TooManyPadFileGuids = MessageFormats::File + 6,
    Unaligned = MessageFormats::File + 7,
    AlignmentAboveVolume = MessageFormats::File + 8,
    HeaderChecksumInvalid = MessageFormats::File + 9,
    DataChecksumInvalid = MessageFormats::File + 10,
    TailInvalid = MessageFormats::File + 11,
    TypeUnknown = MessageFormats::File + 12,
    TooSmallForTail = MessageFormats::File + 13,
    EmptyWithDataChecksum = MessageFormats::File + 14,
    NonUefiDataInPadFile = MessageFormats::File + 15,
    FixedChecksumOfRevision1 = MessageFormats::File + 16,
};
}

// Whether the state of a file, which is read by the empty byte of its volume, says that it is complete and neither
// deleted nor waiting for the file that replaces it
bool isValidFileState(const UINT8 state, const UINT8 emptyByte);
UINT32 getFileSize(const UByteArray & volume, const UINT32 fileOffset, const UINT8 ffsVersion,
                   const UINT8 revision);
// The size of the header of a file, which has another field behind it for the size of a large one
UINT32 fileHeaderSize(const UINT8 attributes, const UINT8 ffsVersion, const UINT8 volumeRevision);
// The alignment of the data of a file. Volumes from revision 2 on can give a larger one from a second table
UINT32 fileAlignment(const UINT8 attributes, const UINT8 volumeRevision);
USTATUS parseFileHeader(ParserContext & context, const UByteArray & file, const UINT32 localOffset,
                        const UModelIndex & parent, UModelIndex & index);
USTATUS parseFile(ParserContext & context, const UByteArray & file, const UINT32 localOffset,
                  const UModelIndex & parent);
USTATUS parseFileBody(ParserContext & context, const UModelIndex & index);
USTATUS parsePadFileBody(ParserContext & context, const UModelIndex & index);

#endif // UEFI_FILE_H
