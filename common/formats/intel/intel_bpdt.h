/* intel_bpdt.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Boot partition descriptor tables (BPDT) of IFWI images: the table of the partitions of a boot partition
 or a BIOS region, and its parser.
 */

#ifndef INTEL_BPDT_H
#define INTEL_BPDT_H

#include <vector>

#include "../../basetypes.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"
#include "../../ustring.h"
#include "intel_cpd.h"

struct ParserContext;
struct RawAreaSearch;

// Make sure we use right packing rules
#pragma pack(push, 1)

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
#define BPDT_MAX_ENTRIES      0x100

// An entry with this offset, like one with an offset or a size of 0, leads to no partition
#define BPDT_ENTRY_OFFSET_UNUSED 0xFFFFFFFF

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

// The types of entries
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

// Restore previous packing rules
#pragma pack(pop)

// The name of an entry type, or "Unknown" and its number
UString bpdtEntryTypeToUString(const UINT16 type);

// The size of a BPDT that the search found by its signature, or 0 if it only looks like one
UINT32 bpdtStoreSize(RawAreaSearch & search, const UINT32 offset);

// Leaves the parts of split partitions to a caller that passes a list for them, which joins them at its end
USTATUS parseBpdtRegion(ParserContext & context, const UByteArray & region, const UINT32 localOffset,
                        const UINT32 sbpdtOffsetFixup, const UModelIndex & parent, UModelIndex & index,
                        UString & meVersion, std::vector<SplitPartitionPart>* splitPartitions = NULL);

#endif // INTEL_BPDT_H
