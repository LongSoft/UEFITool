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
    UINT32 Signature;
    UINT16 NumEntries;
    UINT8 HeaderVersion;
    UINT8 RedundancyFlag; // Reserved zero in version 1
    UINT32 Checksum;
    UINT32 IfwiVersion;
    UINT16 FitcMajor;
    UINT16 FitcMinor;
    UINT16 FitcHotfix;
    UINT16 FitcBuild;
} BPDT_HEADER;

#define BPDT_HEADER_VERSION_1 1
#define BPDT_HEADER_VERSION_2 2

// An entry with this offset, like one with an offset or a size of 0, leads to no partition
#define BPDT_ENTRY_OFFSET_UNUSED 0xFFFFFFFF

typedef struct BPDT_ENTRY_ {
    UINT32 Type : 16;
    UINT32 SplitSubPartitionFirstPart : 1;
    UINT32 SplitSubPartitionSecondPart : 1;
    UINT32 CodeSubPartition : 1;
    UINT32 UmaCacheable : 1;
    UINT32 Reserved : 12;
    UINT32 Offset;
    UINT32 Size;
} BPDT_ENTRY;

// Restore previous packing rules
#pragma pack(pop)

// The size of a BPDT that the search found by its signature, or 0 if it only looks like one
UINT32 bpdtStoreSize(RawAreaSearch & search, const UINT32 offset);

// Leaves the parts of split partitions to a caller that passes a list for them, which joins them at its end
USTATUS parseBpdtRegion(ParserContext & context, const UByteArray & region, const UINT32 localOffset,
                        const UINT32 sbpdtOffsetFixup, const UModelIndex & parent, UModelIndex & index,
                        UString & meVersion, std::vector<SplitPartitionPart>* splitPartitions = NULL);

#endif // INTEL_BPDT_H
