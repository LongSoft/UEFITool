/* intel_ifwi.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The layouts of ME regions: a partition table at the start, or an IFWI 1.6 or 1.7 layout.
 */

#ifndef INTEL_IFWI_H
#define INTEL_IFWI_H

#include "../../basetypes.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

struct ParserContext;

// Make sure we use right packing rules
#pragma pack(push, 1)

// The number of boot partitions an IFWI layout has entries for
#define IFWI_BOOT_PARTITIONS 5
// The offset of an unused entry, besides 0
#define IFWI_ENTRY_OFFSET_ERASED 0xFFFFFFFF

// IFWI
typedef struct IFWI_HEADER_ENTRY_ {
    LE_UINT32 Offset;
    LE_UINT32 Size;
} IFWI_HEADER_ENTRY;

// IFWI 1.6 (ME), 2.0 (BIOS)
typedef struct IFWI_16_LAYOUT_HEADER_ {
    UINT8 RomBypassVector[16];
    IFWI_HEADER_ENTRY DataPartition;
    IFWI_HEADER_ENTRY BootPartition[IFWI_BOOT_PARTITIONS];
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
    IFWI_HEADER_ENTRY BootPartition[IFWI_BOOT_PARTITIONS];
    IFWI_HEADER_ENTRY TempPage;
} IFWI_17_LAYOUT_HEADER;

// The partition tables of the layout stand twice, the second copy FPT_BACKUP_DISTANCE behind the first
#define IFWI_17_FLAG_REDUNDANT 0x01

// Where the copy of the header lies, with the flag or without it. Some headers of 58h bytes have it 6 bytes early
static const UINT32 Ifwi17BackupOffsets[] = { 0x1000, 0xFFA };

// Restore previous packing rules
#pragma pack(pop)

// Whether a file is an ME region extract or an update image of ME 8 and later, with the partition table behind
// the ROM bypass vector
bool isMeRegionFile(const UByteArray & data);
// Whether an ME region starts with an IFWI 1.7 layout
bool isIfwi17MeRegion(const UByteArray & region);
// Whether region 10 is an IFWI 1.7 layout whose boot partitions start with a BPDT
bool isOsseRegion(const UByteArray & region);

// The layout of an ME region, below its item: a partition table, or an IFWI 1.6 or 1.7 layout. Adds the version
// of the ME to the region's info
USTATUS parseMeRegionBody(ParserContext & context, const UModelIndex & index);
// The IFWI 1.7 layout of an OSSE region
USTATUS parseOsseRegionBody(ParserContext & context, const UModelIndex & index);

#endif // INTEL_IFWI_H
