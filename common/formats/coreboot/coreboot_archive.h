/* coreboot_archive.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The archives in which coreboot images keep pictures.
 */

#ifndef COREBOOT_ARCHIVE_H
#define COREBOOT_ARCHIVE_H

#include "../../basetypes.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

struct ParserContext;
struct RawAreaSearch;

// Make sure we use right packing rules
#pragma pack(push, 1)

#define COREBOOT_ARCHIVE_SIGNATURE 0x52414243UL // CBAR
#define COREBOOT_ARCHIVE_VERSION   0

typedef struct COREBOOT_ARCHIVE_HEADER_ {
    LE_UINT32 Signature;
    LE_UINT32 Version;
    LE_UINT32 Size; // Of the whole archive
    LE_UINT32 FileCount;
} COREBOOT_ARCHIVE_HEADER;

// The entries follow the header, and the files follow the entries in the same order
typedef struct COREBOOT_ARCHIVE_ENTRY_ {
    CHAR8 Name[32];
    LE_UINT32 Offset; // From the start of the archive
    LE_UINT32 Size;
} COREBOOT_ARCHIVE_ENTRY;

// Restore previous packing rules
#pragma pack(pop)

// The size of the archive at the offset, or 0 if there is none
UINT32 corebootArchiveSize(RawAreaSearch & search, const UINT32 offset);
USTATUS parseCorebootArchive(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                             const UModelIndex & parent);

#endif // COREBOOT_ARCHIVE_H
