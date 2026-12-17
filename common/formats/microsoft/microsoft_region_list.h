/* microsoft_region_list.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 List of flash regions in update capsules for Surface devices.
 */

#ifndef MICROSOFT_REGION_LIST_H
#define MICROSOFT_REGION_LIST_H

#include "../../basetypes.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

struct ParserContext;
struct RawAreaSearch;

// Make sure we use right packing rules
#pragma pack(push, 1)

#define SURFACE_REGION_LIST_SIGNATURE 0x48554355UL // UCUH
#define SURFACE_REGION_LIST_VERSION1  1            // Regions without names
#define SURFACE_REGION_LIST_VERSION2  2            // Regions with names
#define SURFACE_REGION_MAX_COUNT      16           // Known lists have 4 or 7

typedef struct SURFACE_REGION_LIST_HEADER_ {
    LE_UINT32 Signature;
    UINT8 Version;
    UINT8 ListSize; // Of this header and the entries
    UINT8 Unknown;
    UINT8 EntryCount; // 0 in version 1
} SURFACE_REGION_LIST_HEADER;

typedef struct SURFACE_REGION_ {
    LE_UINT32 Offset; // From the end of the list
    LE_UINT32 Size;
} SURFACE_REGION;

typedef struct SURFACE_NAMED_REGION_ {
    char Name[4];
    LE_UINT32 Offset; // From the start of the list
    LE_UINT32 Size;
} SURFACE_NAMED_REGION;

// Restore previous packing rules
#pragma pack(pop)

// The size of the list at the offset, or 0 if there is none
UINT32 surfaceRegionListSize(RawAreaSearch & search, const UINT32 offset);
USTATUS parseSurfaceRegionList(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                               const UModelIndex & parent);

#endif // MICROSOFT_REGION_LIST_H
