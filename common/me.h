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
    UINT32 Signature;
    UINT32 Reserved;
    UINT16 Major;
    UINT16 Minor;
    UINT16 Bugfix;
    UINT16 Build;
} ME_VERSION;

#define ME_VERSION_SIGNATURE  0x4E414D24 //$MAN
#define ME_VERSION_SIGNATURE2 0x324E4D24 //$MN2

// FPT
#define ME_ROM_BYPASS_VECTOR_SIZE 0x10
#define FPT_HEADER_SIGNATURE      0x54504624 //$FPT

// Header version 1.0 or 2.0, default
typedef struct FPT_HEADER_ {
    UINT32 Signature;
    UINT32 NumEntries;
    UINT8 HeaderVersion; // 0x10 or 0x20
    UINT8 EntryVersion;
    UINT8 HeaderLength;
    UINT8 HeaderChecksum;   // One bit for Redundant
    UINT16 FlashCycleLife;  // Maybe also TicksToAdd
    UINT16 FlashCycleLimit; // Maybe also TokensToAdd
    UINT32 UmaSize;         // Maybe also Flags
    UINT32 Flags;           // Maybe also FlashLayout
    UINT16 FitcMajor;
    UINT16 FitcMinor;
    UINT16 FitcHotfix;
    UINT16 FitcBuild;
} FPT_HEADER;

// Header version 2.1, special case
#define FPT_HEADER_VERSION_21 0x21
typedef struct FPT_HEADER_21_ {
    UINT32 Signature;
    UINT32 NumEntries;
    UINT8 HeaderVersion; // 0x21
    UINT8 EntryVersion;
    UINT8 HeaderLength;
    UINT8 Flags; // One bit for Redundant
    UINT16 TicksToAdd;
    UINT16 TokensToAdd;
    UINT32 SPSFlags;
    UINT32 HeaderCrc32; // CRC32 of the header and entries, with this field zeroed
    UINT16 FitcMajor;
    UINT16 FitcMinor;
    UINT16 FitcHotfix;
    UINT16 FitcBuild;
} FPT_HEADER_21;

typedef struct FPT_HEADER_ENTRY_ {
    CHAR8 Name[4];
    CHAR8 Owner[4];
    UINT32 Offset;
    UINT32 Size;
    UINT32 Reserved[3];
    UINT8 Type : 7;
    UINT8 CopyToDramCache : 1;
    UINT8 Reserved1 : 7;
    UINT8 BuiltWithLength1 : 1;
    UINT8 BuiltWithLength2 : 1;
    UINT8 Reserved2 : 7;
    UINT8 EntryValid;
} FPT_HEADER_ENTRY;

// IFWI
typedef struct IFWI_HEADER_ENTRY_ {
    UINT32 Offset;
    UINT32 Size;
} IFWI_HEADER_ENTRY;

// IFWI 1.6 (ME), 2.0 (BIOS)
typedef struct IFWI_16_LAYOUT_HEADER_ {
    UINT8 RomBypassVector[16];
    IFWI_HEADER_ENTRY DataPartition;
    IFWI_HEADER_ENTRY BootPartition[5];
    UINT64 Checksum;
} IFWI_16_LAYOUT_HEADER;

// IFWI 1.7 (ME)
typedef struct IFWI_17_LAYOUT_HEADER_ {
    UINT8 RomBypassVector[16];
    UINT16 HeaderSize;
    UINT8 Flags;
    UINT8 Reserved;
    UINT32 Checksum;
    IFWI_HEADER_ENTRY DataPartition;
    IFWI_HEADER_ENTRY BootPartition[5];
    IFWI_HEADER_ENTRY TempPage;
} IFWI_17_LAYOUT_HEADER;

// The partition tables of the layout stand twice, the second copy this far behind the first
#define IFWI_17_FLAG_REDUNDANT 0x01
#define FPT_BACKUP_DISTANCE    0x1000

#define ME_MANIFEST_HEADER_ID 0x324E4D24 //$MN2

// ME 6 and 7 code partitions start with a manifest: the header of CPD_MANIFEST_HEADER with the number of module
// entries in Reserved1, the RSA key and signature, the partition name and 8 bytes, the module entries of 60h
// bytes, then the extensions, each a signature and a length in dwords, with unused bytes between some of them
#define ME_MANIFEST_HEADER_TYPE    4
#define ME_MANIFEST_VENDOR_INTEL   0x8086
#define ME_MANIFEST_MODULE_SIZE    0x60
#define ME_MANIFEST_NAME_AREA_SIZE 0x0C
#define ME_UDC_SIGNATURE           0x43445524 //$UDC
#define ME_MCP_SIGNATURE           0x50434D24 //$MCP
#define ME_GLT_SIGNATURE           0x544C4724 //$GLT

// An extension of an ME 6 update partition's manifest naming a code partition of the update image
typedef struct ME_UDC_ENTRY_ {
    UINT32 Signature;
    UINT32 Length; // In dwords
    CHAR8 Name[4];
    UINT8 Hash[32]; // SHA-256 of the whole partition, stored byte-reversed
    CHAR8 Name2[4]; // The name again
    UINT8 Reserved[12];
    UINT32 Offset; // From the start of this entry
    UINT32 Size;
} ME_UDC_ENTRY;

// An extension of an ME 6 update partition's manifest placing the glue partition of the update image, with
// offset and size 0 when there is none
typedef struct ME_GLT_ENTRY_ {
    UINT32 Signature;
    UINT32 Length; // In dwords
    UINT32 Offset; // From the start of this entry
    UINT32 Size;
} ME_GLT_ENTRY;

// An extension of a code partition's manifest since ME 7, with the sizes the partition consists of
typedef struct ME_MCP_EXTENSION_ {
    UINT32 Signature;
    UINT32 Length;   // In dwords
    UINT32 CodeSize; // Of all that follows the manifest
    UINT32 ManifestSize;
    UINT8 Reserved[40];
} ME_MCP_EXTENSION;

// Restore previous packing rules
#pragma pack(pop)

#endif // ME_H
