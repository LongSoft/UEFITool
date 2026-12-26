/* intel_pfr_update.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The pages that an update capsule of Intel's platform firmware resilience (PFR) writes to the flash.
 */

#ifndef INTEL_PFR_UPDATE_H
#define INTEL_PFR_UPDATE_H

#include "../../basetypes.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"
#include "../formats.h"

// Make sure we use right packing rules
#pragma pack(push, 1)

#define PFR_UPDATE_SIGNATURE 0x5F504243UL // CBP_

// Two maps with a bit for each page of the flash follow, the highest bit of a byte first: the pages the update
// changes, and those of them it stores. The stored pages come last, and the other changed ones are erased
typedef struct PFR_UPDATE_HEADER_ {
    LE_UINT32 Signature;
    LE_UINT32 Version;
    LE_UINT32 PageSize;
    LE_UINT32 PatternSize; // of what an erased page is filled with
    LE_UINT32 Pattern;
    LE_UINT32 PageCount;
    LE_UINT32 DataSize; // of the stored pages
    UINT8 Reserved[100];
} PFR_UPDATE_HEADER;

// Restore previous packing rules
#pragma pack(pop)

#define PFR_UPDATE_PAGE_SIZE 0x1000U
#define MAX_PFR_UPDATE_PAGES 0x10000U // The largest flash of real boards has 256 MB

// The size of the header at the offset with its maps and pages, or 0 if there is none that fits
UINT32 pfrUpdatePagesSize(RawAreaSearch & search, const UINT32 offset);

// Adds the pages as an item. Those for the flash of the chipset are put together to an image of the flash, which
// is parsed below it. What the update leaves out of it says so
USTATUS parsePfrUpdatePages(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                            const UModelIndex & parent);

// Whether an update writes or erases all of a range of the flash, by the header of the item of its pages
bool pfrUpdateHasRange(const UByteArray & pagesHeader, const UINT32 start, const UINT32 end);

// Whether the content of a capsule has pages behind its manifests
bool pfrUpdateHasPages(ParserContext & context, const UByteArray & content);

#endif // INTEL_PFR_UPDATE_H
