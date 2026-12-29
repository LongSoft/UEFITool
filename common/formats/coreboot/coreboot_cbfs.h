/* coreboot_cbfs.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The file system of coreboot images.
 */

#ifndef COREBOOT_CBFS_H
#define COREBOOT_CBFS_H

#include <set>
#include <utility>
#include <vector>

#include "../../basetypes.h"
#include "../../messages.h"
#include "../../protectedranges.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"
#include "../../ustring.h"

struct ParserContext;
struct RawAreaSearch;

namespace CbfsMessages {
enum CbfsMessage {
    FileHashInvalid = MessageFormats::Cbfs + 1,
    UnpackFailed = MessageFormats::Cbfs + 2,
    HeadersHashInvalid = MessageFormats::Cbfs + 3,
    FlashMapHashInvalid = MessageFormats::Cbfs + 4,
    Lz4ChecksumInvalid = MessageFormats::Cbfs + 5,
};
}

// Make sure we use right packing rules
#pragma pack(push, 1)

#define CBFS_FILE_SIGNATURE  0x4352414CUL // LARC
#define CBFS_FILE_SIGNATURE2 0x45564948UL // HIVE
#define CBFS_FILE_ALIGNMENT  64           // From the start of the file system

// All numbers of the file system have their highest byte first
typedef struct CBFS_FILE_HEADER_ {
    LE_UINT32 Signature;
    LE_UINT32 Signature2;
    UINT8 DataSize[4];
    UINT8 Type[4];
    UINT8 AttributesOffset[4]; // From the start of the header, 0 if there are none
    UINT8 DataOffset[4];       // From the start of the header
    // The name follows, up to a zero, and the attributes
} CBFS_FILE_HEADER;

// The header of an empty file, with a name of one zero that is padded to 4 bytes
#define CBFS_EMPTY_FILE_SIZE (sizeof(CBFS_FILE_HEADER) + 4)

#define CBFS_FILE_DELETED       0x00
#define CBFS_FILE_BOOT_BLOCK    0x01
#define CBFS_FILE_MASTER_HEADER 0x02
#define CBFS_FILE_CACHE         0x03
#define CBFS_FILE_OLD_STAGE     0x10
#define CBFS_FILE_STAGE         0x11
#define CBFS_FILE_PAYLOAD       0x20
#define CBFS_FILE_FIT_PAYLOAD   0x21
#define CBFS_FILE_OPTION_ROM    0x30
#define CBFS_FILE_BOOT_SPLASH   0x40
#define CBFS_FILE_RAW           0x50
#define CBFS_FILE_VSA           0x51
#define CBFS_FILE_MBI           0x52
#define CBFS_FILE_MICROCODE     0x53
#define CBFS_FILE_INTEL_FIT     0x54
#define CBFS_FILE_FSP           0x60
#define CBFS_FILE_MRC           0x61
#define CBFS_FILE_MMA           0x62
#define CBFS_FILE_EFI           0x63
#define CBFS_FILE_STRUCTURE     0x70
#define CBFS_FILE_AMD_FIRMWARE  0x80
#define CBFS_FILE_CMOS_DEFAULT  0xAA
#define CBFS_FILE_SPD           0xAB
#define CBFS_FILE_MRC_CACHE     0xAC
#define CBFS_FILE_CMOS_LAYOUT   0x1AA
#define CBFS_FILE_EMPTY         0xFFFFFFFFUL // Free space

// The subtype of a file is its type. These stand for types that don't fit into a byte
#define CBFS_SUBTYPE_CMOS_LAYOUT 0xFE
#define CBFS_SUBTYPE_EMPTY       0xFF
#define CBFS_SUBTYPE_UNKNOWN     0xFD

typedef struct CBFS_ATTRIBUTE_ {
    UINT8 Tag[4];
    UINT8 Size[4]; // With the tag and the size
} CBFS_ATTRIBUTE;

#define CBFS_ATTRIBUTE_COMPRESSION 0x42435A4CUL // BCZL
#define CBFS_ATTRIBUTE_HASH        0x68736148UL // hsaH
#define CBFS_ATTRIBUTE_POSITION    0x42435350UL // BCSP
#define CBFS_ATTRIBUTE_ALIGNMENT   0x42434C41UL // BCLA
#define CBFS_ATTRIBUTE_BOOT_BLOCK  0x32494242UL // 2IBB
#define CBFS_ATTRIBUTE_PADDING     0x47444150UL // GDAP
#define CBFS_ATTRIBUTE_STAGE       0x53746748UL // StgH

typedef struct CBFS_COMPRESSION_ATTRIBUTE_ {
    CBFS_ATTRIBUTE Common;
    UINT8 Algorithm[4];
    UINT8 UnpackedSize[4];
} CBFS_COMPRESSION_ATTRIBUTE;

#define CBFS_COMPRESSION_NONE 0
#define CBFS_COMPRESSION_LZMA 1
#define CBFS_COMPRESSION_LZ4  2
#define CBFS_COMPRESSION_ZSTD 3
#define CBFS_MAX_LITERAL_BITS 3 // Of an LZMA stream (lc + lp), as its unpacker has a fixed amount of memory

typedef struct CBFS_HASH_ATTRIBUTE_ {
    CBFS_ATTRIBUTE Common;
    UINT8 Algorithm[4];
    // The hash of the data follows
} CBFS_HASH_ATTRIBUTE;

#define CBFS_HASH_SHA256 2

// In the program that starts first, which checks the headers of all files before it reads one
typedef struct CBFS_HEADERS_HASH_ {
    UINT8 Signature[8];
    UINT8 Algorithm[4];
    // The hash follows, over the header, name and attributes of each file that isn't empty or deleted, in their
    // order. Behind it is one of the flash map, of the same kind
} CBFS_HEADERS_HASH;

#define CBFS_HEADERS_HASH_SIGNATURE "\xADMdtHsh\x15"

// Of the position, the alignment
typedef struct CBFS_NUMBER_ATTRIBUTE_ {
    CBFS_ATTRIBUTE Common;
    UINT8 Value[4];
} CBFS_NUMBER_ATTRIBUTE;

typedef struct CBFS_STAGE_ATTRIBUTE_ {
    CBFS_ATTRIBUTE Common;
    UINT8 LoadAddressHigh[4];
    UINT8 LoadAddressLow[4];
    UINT8 EntryOffset[4]; // From the load address
    UINT8 MemorySize[4];
} CBFS_STAGE_ATTRIBUTE;

// The data of the file CBFS_FILE_MASTER_HEADER
typedef struct CBFS_MASTER_HEADER_ {
    UINT8 Signature[4];
    UINT8 Version[4];
    UINT8 FlashSize[4]; // Up to the end of the boot block
    UINT8 BootBlockSize[4];
    UINT8 Alignment[4];
    UINT8 FilesOffset[4]; // From the start of the flash
    UINT8 Architecture[4];
    UINT8 Reserved[4];
} CBFS_MASTER_HEADER;

#define CBFS_MASTER_HEADER_SIGNATURE 0x4F524243UL // ORBC
#define CBFS_ARCHITECTURE_NOT_SET    0xFFFFFFFFUL

// In front of the data of an old stage. Its numbers have their lowest byte first
typedef struct CBFS_OLD_STAGE_HEADER_ {
    LE_UINT32 Compression;
    LE_UINT64 EntryPoint;
    LE_UINT64 LoadAddress;
    LE_UINT32 DataSize;
    LE_UINT32 MemorySize;
} CBFS_OLD_STAGE_HEADER;

// The data of a payload start with the list of its segments, which the one with the entry point ends
typedef struct CBFS_PAYLOAD_SEGMENT_ {
    UINT8 Type[4];
    UINT8 Compression[4];
    UINT8 DataOffset[4]; // From the start of the list
    UINT8 AddressHigh[4];
    UINT8 AddressLow[4];
    UINT8 DataSize[4];
    UINT8 MemorySize[4];
} CBFS_PAYLOAD_SEGMENT;

#define CBFS_SEGMENT_CODE  0x434F4445UL // CODE
#define CBFS_SEGMENT_DATA  0x44415441UL // DATA
#define CBFS_SEGMENT_BSS   0x42535320UL // BSS, memory without data
#define CBFS_SEGMENT_ENTRY 0x454E5452UL // ENTR

// Restore previous packing rules
#pragma pack(pop)

UString cbfsFileSubtypeToUString(const UINT8 subtype);

// The size of the file system at the offset, or 0 if there is none
UINT32 cbfsSize(RawAreaSearch & search, const UINT32 offset);
USTATUS parseCbfs(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                  const UModelIndex & parent);

// Finds the files of a CBFS whose data hold the ranges given, all of them by their offsets in the CBFS. Returns
// false when a range that begins or ends in it isn't in the plain data of one file
bool findCbfsFilesAround(const UByteArray & system, const ByteRanges & ranges, std::set<UINT32> & files);

// Parses a CBFS, but leaves the data of the files at these offsets to the caller. Returns the items of these files
std::vector<UModelIndex> parseCbfsAround(ParserContext & context, const UByteArray & data,
                                         const UINT32 localOffset, const UModelIndex & parent,
                                         const std::set<UINT32> & files);

// Where a file has an attribute, from its start on, or 0 if it has none of this kind
UINT32 cbfsAttributeOffset(const UByteArray & file, const UINT32 tag);

// How the data of a file or of a segment is packed, one of COMPRESSION_ALGORITHM_*
UINT8 cbfsCompressionOf(const TreeModel* model, const UModelIndex & index);

// How many bytes the data of a file or of a segment may have in memory, UINT32_MAX where nothing says that
UINT32 cbfsMemorySizeOf(const TreeModel* model, const UModelIndex & index);

// Whether a file is a payload whose segments are items of their own
bool holdsCbfsSegments(const TreeModel* model, const UModelIndex & index);

// Unpacks new data for a file or a segment, or copies them where nothing is packed. Returns false when that
// fails, or for a compression that nothing unpacks here
bool unpackCbfsData(const UByteArray & data, const UINT8 algorithm, UByteArray & unpacked);

// Data as firmware unpacks them, or uses them as they are
struct CbfsStream {
    UByteArray bytes;
    UINT8 algorithm;   // One of COMPRESSION_ALGORITHM_*
    UINT32 memorySize; // How many bytes they may have in memory, UINT32_MAX where nothing says that
    bool isStage;      // coreboot unpacks one that is packed with LZ4 over itself
};

// The data of a file with its header, or those of each segment of a payload
std::vector<CbfsStream> cbfsStreamsOf(const UByteArray & file);

// New data for a file or a segment, which are packed and used like the old ones
CbfsStream cbfsStreamLike(const TreeModel* model, const UModelIndex & index, const UByteArray & data);

// Where the data of a file begins, with the list of segments or the header of a stage in it
UINT32 cbfsDataOffset(const UByteArray & file);

// Where the data of a file ends. One whose header doesn't fit its bytes is used up to its end
UINT32 cbfsDataEnd(const UByteArray & file);

// The parts of a CBFS that has files with other known items in them, each of which is an item. They have to lie
// next to each other in the tree, and to be in the image. Any other CBFS is its only part
std::vector<UModelIndex> cbfsPartsOf(const TreeModel* model, const UModelIndex & system);

// Whether another file has a name, in any part of the CBFS that a file is in
bool hasCbfsNamesake(const TreeModel* model, const UModelIndex & file, const UString & name);

// The name in the header of a file
UString cbfsFileName(const UByteArray & file);

// Whether data is one file with its header, and nothing behind it but the bytes up to the place for the next one
bool isWholeCbfsFile(const UByteArray & data);

// Whether the header of a file gives it a place or an alignment. Tools fill up a header only for the same reason
bool hasCbfsPlace(const UByteArray & file);

// Whether firmware has to unpack a file, or a segment in it, before it uses it
bool isPackedCbfsFile(const UByteArray & file);

// An empty file of a size, and whether a file is one with nothing in it
UByteArray emptyCbfsFile(const UINT32 size);
bool isEmptyCbfsFile(const UByteArray & file);

// Where a file has the SHA-256 of its data, from its start on, or 0 if it has none. Then the hash that it needs
UINT32 cbfsDataHashOffset(const UByteArray & file);
UByteArray cbfsDataHash(const UByteArray & file);

// The header of a payload whose segments are at other places or have other sizes. Each new one is the place from
// the start of the list and the size of a segment with data, in their order
UByteArray cbfsPayloadHeader(const UByteArray & header, const std::vector<std::pair<UINT32, UINT32>> & places);

// Where the headers of the files are that the hash over them covers, with the names and the attributes, from the
// first file of a CBFS on. They are read from the image, as the tree can have the CBFS in parts
ByteRanges cbfsHeaderRanges(const UByteArray & image, const UINT32 start);

// The place of the first file of the CBFS with these headers. Returns false if there is none
bool findCbfsWithHeaders(const TreeModel* model, const ByteRanges & headers, UINT32 & start);

// Verifies the hashes over the headers of the files. They can lie anywhere in the image, so they need all items
void verifyCbfsHeaders(ParserContext & context);

#endif // COREBOOT_CBFS_H
