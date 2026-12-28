/* uefi_volume.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 UEFI firmware volumes, which hold the files of the firmware.
 */

#ifndef UEFI_VOLUME_H
#define UEFI_VOLUME_H

#include "../../basetypes.h"
#include "../../iteminfo.h"
#include "../../messages.h"
#include "../../records.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"
#include "../../ustring.h"
#include <vector>

#pragma pack(push, 1)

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
// All the alignment bits above, which count only with the alignment capability
#define EFI_FVB_ALIGNMENT_BITS 0xFFFF0000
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

// The file of the main volume can hold this header, the encrypted data and an ECDSA signature. The size in the
// header of such a file is the one it had before the encryption, which is smaller
#define ENCRYPTED_DATA_SIGNATURE      0x534F4942UL // BIOS
#define ENCRYPTED_DATA_BLOCK_SIZE     16
#define ENCRYPTED_DATA_SIGNATURE_SIZE 0x48 // Room for the longest signature with a key of 256 bits
// The signature is a DER sequence of two integers, each with a tag and a length in front
#define ENCRYPTED_DATA_DER_SEQUENCE         0x30
#define ENCRYPTED_DATA_DER_INTEGER          0x02
#define ENCRYPTED_DATA_DER_HEADER_SIZE      2
#define ENCRYPTED_DATA_DER_INTEGER_MAX_SIZE 33 // Of the first integer

typedef struct ENCRYPTED_DATA_HEADER_ {
    LE_UINT32 Signature;
    LE_UINT32 TotalSize; // With this header and the signature
    UINT8 Unknown[8];
} ENCRYPTED_DATA_HEADER;

#pragma pack(pop)

struct ParserContext;
struct RawAreaItem;
struct RawAreaSearch;
struct VolumeEntries;

// The versions of the file system, which the GUID of a volume names. Files and sections of version 3 can be
// larger than 16 MB and then keep their size in an extended field behind the header
#define FFS_VERSION_2 2
#define FFS_VERSION_3 3
// A volume without an alignment field is taken as aligned to 64 KB
#define VOLUME_DEFAULT_ALIGNMENT 0x10000
// Flash chips have blocks of two or three sizes. A block map of more runs than this is shown cut short
#define MAX_SHOWN_BLOCK_MAP_RUNS 8
// Some firmware keeps an Apple CRC32 of the body and the used space of the volume in its zero vector
#define VOLUME_ZERO_VECTOR_APPLE_CRC32_OFFSET 8
#define VOLUME_ZERO_VECTOR_USED_SPACE_OFFSET  12

namespace VolumeMessages {
enum VolumeMessage {
    CutShortByFreeSpace = MessageFormats::Volume + 1,
    OverlapsNextVolume = MessageFormats::Volume + 2,
    SizeDiffersFromBlockMap = MessageFormats::Volume + 3,
    SmallerThanHeader = MessageFormats::Volume + 4,
    HeaderTooBig = MessageFormats::Volume + 5,
    ExtendedHeaderTooBig = MessageFormats::Volume + 6,
    HeaderLengthTooSmall = MessageFormats::Volume + 7,
    HeaderLengthOdd = MessageFormats::Volume + 8,
    FileSystemUnknown = MessageFormats::Volume + 9,
    HeaderChecksumInvalid = MessageFormats::Volume + 10,
    AlignmentWithoutCapability = MessageFormats::Volume + 11,
    Unaligned = MessageFormats::Volume + 12,
    RevisionUnknown = MessageFormats::Volume + 13,
    NonUefiDataInFreeSpace = MessageFormats::Volume + 14,
    EntrySizeInvalid = MessageFormats::Volume + 16,
    SignatureInvalid = MessageFormats::Volume + 17,
    FreeSpaceFilledWrong = MessageFormats::Volume + 18,
};
}

// Whether HP's firmware wrote its marker over the start of a volume
bool hasHpVolumeMarker(const UByteArray & volume);
// The sum of the 16-bit words of a volume's header, 0 if its checksum is right. The marker of HP, which comes
// after the checksum, isn't a part of it. The volume holds the whole header
UINT16 volumeHeaderSum(const UByteArray & volume, const UINT32 headerLength);
// What the checksum field of a volume's header should hold
UINT16 volumeHeaderChecksum(const UByteArray & volume, const EFI_FIRMWARE_VOLUME_HEADER & volumeHeader);
// The size of a block map with one run more. A run can have nearly 2^64 bytes, so a sum that needs more than 64
// bits stays at the largest number, which is the size of no volume
UINT64 blockMapSizeWith(const UINT64 size, const EFI_FV_BLOCK_MAP_ENTRY & run);
// The fields of a volume's header up to its block map. The header and its block map are whole
void addVolumeHeaderInfo(const UByteArray & volume, const EFI_FIRMWARE_VOLUME_HEADER & volumeHeader,
                         const UINT32 volumeSize, ItemInfo & info);

// Where alignment of what stands at an offset in an item is counted from: its address, if it lies in a segment
// that is loaded to one, or its place in the image, without a header in front of that
UINT64 placeForAlignment(const ParserContext & context, const UModelIndex & parent, const UINT32 localOffset);
bool volumeFacts(ParserContext & context, const UModelIndex & index, VOLUME_RECORD & facts);
// Where the last file of a volume ends that has free space behind it, by its bytes alone. 0 if it has no files or
// no free space, or if they can't be read
UINT32 endOfVolumeFiles(const UByteArray & volume);
// The size of an encrypted volume in the body of a file, or 0 when there is none. The signature behind the data is
// two numbers, each with a type, a size and at most 33 bytes, in a sequence that has a type and a size too
UINT32 encryptedDataSize(const ByteReader & reader, const UINT64 offset);
void addVolumeSignatureRecord(ParserContext & context, const UModelIndex & index, const VolumeEntries & entries,
                              const UINT32 signedOffset, const UINT32 volumeSize);
USTATUS parseVolumeHeader(ParserContext & context, const UByteArray & volume, const UINT32 localOffset,
                          const UModelIndex & parent, UModelIndex & index);
USTATUS parseVolumeNonUefiData(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                               const UModelIndex & index);
USTATUS parseVolumeBody(ParserContext & context, const UModelIndex & index, const bool probe = false);

#endif // UEFI_VOLUME_H
