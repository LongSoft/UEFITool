/* qualcomm_image.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The ELF files that Qualcomm's boot loaders are kept in.
 */

#ifndef QUALCOMM_IMAGE_H
#define QUALCOMM_IMAGE_H

#include <vector>

#include "../../basetypes.h"
#include "../../bytereader.h"
#include "../../messages.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

struct ParserContext;
struct RawAreaSearch;

#define MAX_VERIFIED_QUALCOMM_IMAGES 64 // Of one image. Real ones hold up to 14

namespace QualcommMessages {
enum QualcommMessage {
    SegmentHashInvalid = MessageFormats::Qualcomm + 1,
    SignatureInvalid = MessageFormats::Qualcomm + 2,
    CertificatesInvalid = MessageFormats::Qualcomm + 3,
    SecondHashSegment = MessageFormats::Qualcomm + 4,
};
}

// Make sure we use right packing rules
#pragma pack(push, 1)

#define ELF_SIGNATURE       0x464C457FUL // 7Fh, then ELF
#define ELF_CLASS_32        1
#define ELF_CLASS_64        2
#define ELF_LITTLE_ENDIAN   1
#define ELF_VERSION         1
#define ELF_MACHINE_ARM     0x28
#define ELF_MACHINE_HEXAGON 0xA4
#define ELF_MACHINE_AARCH64 0xB7
#define ELF_MACHINE_RISCV   0xF3

// Real files have fewer than 50
#define MAX_ELF_SEGMENTS 128
// Segments can overlap, but those of a real file have less data than this many files of its size
#define MAX_ELF_DATA_RATIO 4

typedef struct ELF_IDENTIFIER_ {
    LE_UINT32 Signature;
    UINT8 Class;
    UINT8 Encoding;
    UINT8 Version;
    UINT8 Abi;
    UINT8 Reserved[8];
} ELF_IDENTIFIER;

typedef struct ELF32_HEADER_ {
    ELF_IDENTIFIER Identifier;
    LE_UINT16 Type;
    LE_UINT16 Machine;
    LE_UINT32 Version;
    LE_UINT32 EntryPoint;
    LE_UINT32 SegmentsOffset;
    LE_UINT32 SectionsOffset;
    LE_UINT32 Flags;
    LE_UINT16 HeaderSize;
    LE_UINT16 SegmentSize; // Of an entry in the list of segments
    LE_UINT16 SegmentCount;
    LE_UINT16 SectionSize;
    LE_UINT16 SectionCount;
    LE_UINT16 SectionNames;
} ELF32_HEADER;

typedef struct ELF64_HEADER_ {
    ELF_IDENTIFIER Identifier;
    LE_UINT16 Type;
    LE_UINT16 Machine;
    LE_UINT32 Version;
    LE_UINT64 EntryPoint;
    LE_UINT64 SegmentsOffset;
    LE_UINT64 SectionsOffset;
    LE_UINT32 Flags;
    LE_UINT16 HeaderSize;
    LE_UINT16 SegmentSize;
    LE_UINT16 SegmentCount;
    LE_UINT16 SectionSize;
    LE_UINT16 SectionCount;
    LE_UINT16 SectionNames;
} ELF64_HEADER;

typedef struct ELF32_SEGMENT_ {
    LE_UINT32 Type;
    LE_UINT32 Offset;
    LE_UINT32 VirtualAddress;
    LE_UINT32 PhysicalAddress;
    LE_UINT32 FileSize;
    LE_UINT32 MemorySize;
    LE_UINT32 Flags;
    LE_UINT32 Alignment;
} ELF32_SEGMENT;

typedef struct ELF64_SEGMENT_ {
    LE_UINT32 Type;
    LE_UINT32 Flags;
    LE_UINT64 Offset;
    LE_UINT64 VirtualAddress;
    LE_UINT64 PhysicalAddress;
    LE_UINT64 FileSize;
    LE_UINT64 MemorySize;
    LE_UINT64 Alignment;
} ELF64_SEGMENT;

// Restore previous packing rules
#pragma pack(pop)

// What Qualcomm keeps in three bits of a segment's flags. Any other number is a kind of data
#define QUALCOMM_SEGMENT_KIND_SHIFT 24
#define QUALCOMM_SEGMENT_KIND_MASK  7
namespace QualcommSegments {
enum : UINT32 { Data = 0, Hashes = 2, NestedElf = 5, Headers = 7 };
}

struct ElfSegment {
    UINT32 number; // In the list, from 0 on
    UINT32 flags;
    UINT32 offset; // Meaningless without data
    UINT32 size;
    UINT64 address; // Where it is loaded to
    UINT64 memorySize;

    UINT32 kind() const { return (flags >> QUALCOMM_SEGMENT_KIND_SHIFT) & QUALCOMM_SEGMENT_KIND_MASK; }
};

struct ElfFile {
    bool is64;
    UINT16 machine;
    UINT64 entryPoint;
    UINT32 headersSize; // With the list of segments
    UINT32 size;        // Up to the end of the last data
    std::vector<ElfSegment> segments;

    bool hasHashes() const;
};

// Reads the file at the offset. Returns false for one that isn't there as a whole, or that isn't laid out the way
// Qualcomm's files are
bool readElfFile(const ByteReader & reader, const UINT32 offset, ElfFile & file);

// The size of the ELF file at the offset, or 0 if neither it nor one right behind it has Qualcomm's hashes
UINT32 qualcommImageSize(RawAreaSearch & search, const UINT32 offset);
USTATUS parseQualcommImage(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                           const UModelIndex & parent);

#endif // QUALCOMM_IMAGE_H
