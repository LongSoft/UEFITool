/* me.h

Copyright (c) 2015, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHWARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.
*/

#ifndef ME_H
#define ME_H

#include "basetypes.h"

// Make sure we use right packing rules
#pragma pack(push, 1)

typedef struct ME_VERSION_ {
    LE_UINT32 Signature;
    LE_UINT32 Reserved;
    LE_UINT16 Major;
    LE_UINT16 Minor;
    LE_UINT16 Bugfix;
    LE_UINT16 Build;
} ME_VERSION;

#define ME_VERSION_SIGNATURE  0x4E414D24 //$MAN
#define ME_VERSION_SIGNATURE2 0x324E4D24 //$MN2

// FPT
#define ME_ROM_BYPASS_VECTOR_SIZE 0x10
#define FPT_HEADER_SIGNATURE      0x54504624 //$FPT

// Header version 1.0 or 2.0, default
typedef struct FPT_HEADER_ {
    LE_UINT32 Signature;
    LE_UINT32 NumEntries;
    UINT8 HeaderVersion; // 0x10 or 0x20
    UINT8 EntryVersion;
    UINT8 HeaderLength;
    UINT8 HeaderChecksum;   // One bit for Redundant
    LE_UINT16 FlashCycleLife;  // Maybe also TicksToAdd
    LE_UINT16 FlashCycleLimit; // Maybe also TokensToAdd
    LE_UINT32 UmaSize;         // Maybe also Flags
    LE_UINT32 Flags;           // Maybe also FlashLayout
    LE_UINT16 FitcMajor;
    LE_UINT16 FitcMinor;
    LE_UINT16 FitcHotfix;
    LE_UINT16 FitcBuild;
} FPT_HEADER;

// Header version 2.1, special case
#define FPT_HEADER_VERSION_21 0x21
typedef struct FPT_HEADER_21_ {
    LE_UINT32 Signature;
    LE_UINT32 NumEntries;
    UINT8 HeaderVersion; // 0x21
    UINT8 EntryVersion;
    UINT8 HeaderLength;
    UINT8 Flags; // One bit for Redundant
    LE_UINT16 TicksToAdd;
    LE_UINT16 TokensToAdd;
    LE_UINT32 SPSFlags;
    LE_UINT32 HeaderCrc32; // CRC32 of the header and entries, with this field zeroed
    LE_UINT16 FitcMajor;
    LE_UINT16 FitcMinor;
    LE_UINT16 FitcHotfix;
    LE_UINT16 FitcBuild;
} FPT_HEADER_21;

typedef struct FPT_HEADER_ENTRY_ {
    CHAR8 Name[4];
    CHAR8 Owner[4];
    LE_UINT32 Offset;
    LE_UINT32 Size;
    LE_UINT32 Reserved[3];
    union {
        LittleEndianBits<UINT8, 0, 7> Type;
        LittleEndianBits<UINT8, 7, 1> CopyToDramCache;
    };
    union {
        LittleEndianBits<UINT8, 0, 7> Reserved1;
        LittleEndianBits<UINT8, 7, 1> BuiltWithLength1;
    };
    union {
        LittleEndianBits<UINT8, 0, 1> BuiltWithLength2;
        LittleEndianBits<UINT8, 1, 7> Reserved2;
    };
    UINT8 EntryValid;
} FPT_HEADER_ENTRY;

// IFWI
typedef struct IFWI_HEADER_ENTRY_ {
    LE_UINT32 Offset;
    LE_UINT32 Size;
} IFWI_HEADER_ENTRY;

// IFWI 1.6 (ME), 2.0 (BIOS)
typedef struct IFWI_16_LAYOUT_HEADER_ {
    UINT8 RomBypassVector[16];
    IFWI_HEADER_ENTRY DataPartition;
    IFWI_HEADER_ENTRY BootPartition[5];
    LE_UINT64 Checksum;
} IFWI_16_LAYOUT_HEADER;

// IFWI 1.7 (ME)
typedef struct IFWI_17_LAYOUT_HEADER_ {
    UINT8 RomBypassVector[16];
    LE_UINT16 HeaderSize;
    UINT8 Flags;
    UINT8 Reserved;
    LE_UINT32 Checksum;
    IFWI_HEADER_ENTRY DataPartition;
    IFWI_HEADER_ENTRY BootPartition[5];
    IFWI_HEADER_ENTRY TempPage;
} IFWI_17_LAYOUT_HEADER;

// The partition tables of the layout stand twice, the second copy this far behind the first
#define IFWI_17_FLAG_REDUNDANT 0x01
#define FPT_BACKUP_DISTANCE    0x1000

#define ME_MANIFEST_HEADER_ID 0x324E4D24 //$MN2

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
#define ME_UDC_SIGNATURE            0x43445524 //$UDC
#define ME_MCP_SIGNATURE            0x50434D24 //$MCP
#define ME_GLT_SIGNATURE            0x544C4724 //$GLT
#define ME_UPV_SIGNATURE            0x56505524 //$UPV
#define ME_CHUNK_TABLE_SIGNATURE    0x54554C4C //LLUT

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
    UINT8 CodeHash[32];     // SHA-256 of all that follows the manifest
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

#endif // ME_H
