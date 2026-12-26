/* intel_me_code.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Code partitions of ME 6 to 10 and TXE 1 and 2: their manifests, modules and extensions, and the update
 images of ME 6 and 7 that hold them.
 */

#ifndef INTEL_ME_CODE_H
#define INTEL_ME_CODE_H

#include "../../basetypes.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"
#include "../../ustring.h"
#include "intel_me_manifest.h"

class ItemInfo;
struct ParserContext;

// Make sure we use right packing rules
#pragma pack(push, 1)

// ME 6 to 10 code partitions start with a manifest: the header of CPD_MANIFEST_HEADER with the number of module
// entries in Reserved1, the RSA key and signature, the partition name and 8 bytes, the module entries of 60h
// bytes, then the extensions, each a signature and a length in dwords, with unused bytes between some of them.
// TXE 1 and 2 use the same layout with longer entries, which end with zeros
#define ME_MANIFEST_HEADER_TYPE     4
#define ME_MANIFEST_VENDOR_INTEL    0x8086
#define ME_MANIFEST_MODULE_SIZE     0x60
#define ME_MANIFEST_TXE_MODULE_SIZE 0x80
#define ME_MANIFEST_NAME_AREA_SIZE  0x0C
#define ME_MODULE_SIGNATURE         0x454D4D24 //$MME
#define ME_BLANK_ENTRY              0xFFFFFFFF // In place of the signature
#define ME_UDC_SIGNATURE            0x43445524 //$UDC
#define ME_MCP_SIGNATURE            0x50434D24 //$MCP
#define ME_GLT_SIGNATURE            0x544C4724 //$GLT
#define ME_UPV_SIGNATURE            0x56505524 //$UPV
#define ME_CHUNK_TABLE_SIGNATURE    0x54554C4C //LLUT
#define ME_GLUE_TABLE_SIGNATURE     0x54554C47 //GLUT, a chunk table for all partitions

#define ME_EXTENSION_SIGNATURE_START  '$'    // The first character of every known extension signature
#define ME_UPDATE_PARTITION_ALIGNMENT 0x1000 // ME 7 update images start their partitions at these boundaries

// What the extensions of a manifest start with. All known signatures start with a dollar sign
typedef struct ME_EXTENSION_HEADER_ {
    LE_UINT32 Signature;
    LE_UINT32 Length; // In dwords, this header included
} ME_EXTENSION_HEADER;

// An entry of the manifest for a module of the partition
typedef struct ME_MODULE_ENTRY_ {
    LE_UINT32 Signature;
    CHAR8 Name[16];
    UINT8 Hash[32]; // SHA-256 of the unpacked module, stored byte-reversed
    LE_UINT32 MemoryAddress;
    LE_UINT32 Offset; // From the start of the partition. Huffman modules have the one of their chunk table
    LE_UINT32 CodeSize;
    LE_UINT32 PackedSize; // 0 in some modules that aren't packed, and in the Huffman ones of ME 6
    LE_UINT32 MemorySize;
    LE_UINT32 Unknown;
    LE_UINT32 EntryPoint;
    LE_UINT32 Flags;
    LE_UINT32 Unknown2[3];
} ME_MODULE_ENTRY;

#define ME_MODULE_COMPRESSION(flags)  (((flags) >> 4) & 7)
#define ME_MODULE_COMPRESSION_NONE    0
#define ME_MODULE_COMPRESSION_HUFFMAN 1
#define ME_MODULE_COMPRESSION_LZMA    2

// The Huffman modules of a partition share one table with the places of their chunks, which are mixed in the data
// behind it. An entry is 4 bytes long
typedef struct ME_CHUNK_TABLE_HEADER_ {
    LE_UINT32 Signature;
    LE_UINT32 Count;
    LE_UINT32 MemoryAddress;
    LE_UINT32 Unknown;
    LE_UINT32 DataSize;
    LE_UINT32 DataOffset; // From the start of the ME region
    LE_UINT32 Unknown2[6];
    LE_UINT32 ChunkSize;
    LE_UINT32 Unknown3;
    CHAR8 Chipset[8];
} ME_CHUNK_TABLE_HEADER;

// An entry of a chunk table has the place of the chunk in the low 25 bits and its kind above them. Places count as
// the data offset does. Chunk 0 is the one at the table's memory address, whose top 4 bits differ from the
// modules'
#define ME_CHUNK_PLACE_MASK      0x1FFFFFF
#define ME_CHUNK_KIND_SHIFT      25
#define ME_CHUNK_STORED          0x00
#define ME_CHUNK_CODE            0x20
#define ME_CHUNK_EMPTY           0x40 // Adds nothing to its module
#define ME_CHUNK_DATA            0x60
#define ME_CHUNK_SIZE            0x400
#define ME_CHUNK_SIZE_LARGE      0x1000 // In some of ME 6
#define ME_MODULE_ADDRESS_MASK   0x0FFFFFFF
#define ME_HUFFMAN_CODES_6_MAJOR 6 // Only this version has the older set of codes
// The longest codeword has 19 bits, and each gives one byte or more
#define ME_CHUNK_MAX_PACKED_SIZE(size) ((size) * 19 / 8 + 1)
// Server firmware that comes twice in a region has one for each of its places
#define ME_MAX_CHUNK_TABLES 2

// An extension of an ME 6 update partition's manifest naming a code partition of the update image
typedef struct ME_UDC_ENTRY_ {
    LE_UINT32 Signature;
    LE_UINT32 Length; // In dwords
    CHAR8 Name[4];
    UINT8 Hash[32]; // SHA-256 of the whole partition, stored byte-reversed
    CHAR8 Name2[4]; // The name again
    UINT8 Reserved[12];
    LE_UINT32 Offset; // From the start of this entry
    LE_UINT32 Size;
} ME_UDC_ENTRY;

// An extension of an ME 6 update partition's manifest placing the glue partition of the update image, with
// offset and size 0 when there is none
typedef struct ME_GLT_ENTRY_ {
    LE_UINT32 Signature;
    LE_UINT32 Length; // In dwords
    LE_UINT32 Offset; // From the start of this entry
    LE_UINT32 Size;
} ME_GLT_ENTRY;

// An extension of a code partition's manifest since ME 7, with the sizes the partition consists of. Since ME 8,
// the version of the partition follows it
typedef struct ME_MCP_EXTENSION_ {
    LE_UINT32 Signature;
    LE_UINT32 Length;   // In dwords
    LE_UINT32 CodeSize; // Of all that follows the manifest
    LE_UINT32 ManifestSize;
    LE_UINT32 PartitionOffset; // From the start of the ME region
    UINT8 CodeHash[32];        // SHA-256 of all that follows the manifest
    LE_UINT32 Unknown;
} ME_MCP_EXTENSION;

typedef struct ME_MCP_EXTENSION_VERSION_ {
    LE_UINT32 Unknown;
    LE_UINT32 PartitionVersion;
    LE_UINT32 Unknown2;
} ME_MCP_EXTENSION_VERSION;

// An extension of the manifest with the partitions an update can replace on their own, and their versions
typedef struct ME_UPV_EXTENSION_ {
    LE_UINT32 Signature;
    LE_UINT32 Length; // In dwords
    LE_UINT32 Count;
} ME_UPV_EXTENSION;

typedef struct ME_UPV_ENTRY_ {
    CHAR8 Name[4];
    LE_UINT32 Version;
} ME_UPV_ENTRY;

// Restore previous packing rules
#pragma pack(pop)

// The manifest an ME 6 to 10 code partition starts with, all of it in the data, and its partition name
bool meManifestAt(const UByteArray & data, const UINT64 offset, CPD_MANIFEST_HEADER & header, UByteArray & name);
// Adds the version of the manifest and the number of its modules
void addMeManifestInfo(ItemInfo & info, const CPD_MANIFEST_HEADER & header);

// The glue partition of ME 6, whose chunk table places the Huffman modules of the partitions that have no table,
// and where the partition with the modules starts in the ME region, as places count from there
struct MeGlueTable {
    MeGlueTable() : partitionOffset(0) { }
    UByteArray bytes; // Nothing without such a partition
    UINT32 partitionOffset;
};

// The contents of an ME 6 to 10 or TXE 1 and 2 code partition: the manifest, the modules it lists, and in front of
// them the chunk table and the data that all Huffman modules share
void parseMeCodePartition(ParserContext & context, const UByteArray & partition, const UModelIndex & index,
                          const MeGlueTable & glue = MeGlueTable());

// An ME 6 or 7 update image, whose code partitions follow each other without a partition table. Adds nothing and
// returns an error when the data isn't one
USTATUS parseMeUpdateImage(ParserContext & context, const UByteArray & image, const UINT32 localOffset,
                           const UModelIndex & parent, UModelIndex & index);

// The size of a code partition of any ME version without the blank space its table reserves behind its contents
UINT32 mePartitionUsedSize(const UByteArray & partition);

// Adds what lies behind the contents of a partition: the blank rest of its reserved space, and the gap up to the
// next partition. Both are one padding when they are blank alike. The places count from the start of the region
struct MePartitionGap {
    UINT32 start;       // Where the contents end
    UINT32 reservedEnd; // Where the reserved space ends
    UINT32 end;         // Where the next partition starts
};
void addMePartitionGap(TreeModel* model, const UByteArray & region, const MePartitionGap & gap,
                       const UINT32 localOffset, const UModelIndex & parent);

// The line for the info of a partition whose table reserves more space than it uses
UString meReservedSizeInfo(const UINT32 reservedSize);

#endif // INTEL_ME_CODE_H
