/* intel_fpt.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The partition tables (FPT) of ME regions, their entries and partitions.
 */

#ifndef INTEL_FPT_H
#define INTEL_FPT_H

#include "../../basetypes.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"
#include "../../ustring.h"

struct ParserContext;

// Make sure we use right packing rules
#pragma pack(push, 1)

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
    UINT8 HeaderChecksum;      // One bit for Redundant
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

// In an IFWI 1.7 layout with the redundancy flag, the backup of a partition table stands this far behind it
#define FPT_BACKUP_DISTANCE 0x1000

// A table with this many entries or more is taken for damage
#define FPT_ENTRIES_LIMIT 0x100
// An entry leads to no partition with this offset or EntryValid
#define FPT_ENTRY_OFFSET_ERASED 0xFFFFFFFF
#define FPT_ENTRY_NOT_VALID     0xFF
// The size of a partition whose maker didn't set one. It takes the rest of the region
#define FPT_ENTRY_SIZE_NOT_SET 0xFFFFFFFF
// Each number of the tool version of a table written without one
#define FPT_FITC_VERSION_NOT_SET 0xFFFF
// Code partitions behind the last one a table lists start at these boundaries, counted from the first of them
#define FPT_UNLISTED_PARTITION_ALIGNMENT 0x1000

// Restore previous packing rules
#pragma pack(pop)

// An FPT and its partitions, laid out as in an ME region, at localOffset of parent: the table at the start or
// behind the ROM bypass vector, the partitions where its entries put them. meVersion gets the version of the FTPR
// or RBEP partition, checksumValid whether the header has a checksum the parser can check, and it matches, and
// hasBackup asks for the backup of the table at FPT_BACKUP_DISTANCE
USTATUS parseFptRegion(ParserContext & context, const UByteArray & region, const UModelIndex & parent,
                       UModelIndex & index, UString & meVersion, const UINT32 localOffset = 0,
                       bool* checksumValid = NULL, const bool hasBackup = false);

// An FPT and its partitions at localOffset of parent, laid out as in an ME region. checksumValid tells whether the
// header has a checksum the parser knows how to check, and it matches
USTATUS parseFptStore(ParserContext & context, const UByteArray & store, const UINT32 localOffset,
                      const UModelIndex & parent, UModelIndex & index, bool & checksumValid);

#endif // INTEL_FPT_H
