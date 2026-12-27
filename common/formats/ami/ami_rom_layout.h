/* ami_rom_layout.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 AMI's table of the areas of the image it was built with.
 */

#ifndef AMI_ROM_LAYOUT_H
#define AMI_ROM_LAYOUT_H

#include "../../basetypes.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

class ItemInfo;
struct ParserContext;
struct RawAreaSearch;

// Make sure we use right packing rules
#pragma pack(push, 1)

#define AMI_ROM_LAYOUT_SIGNATURE 0x4C4D4F52UL // ROML
#define AMI_ROM_LAYOUT_VERSION   1

typedef struct AMI_ROM_LAYOUT_HEADER_ {
    LE_UINT32 Signature;
    LE_UINT32 Version;
    LE_UINT32 EntrySize;
    LE_UINT32 EntryCount;
} AMI_ROM_LAYOUT_HEADER;

#define AMI_ROM_AREA_VOLUME 0
#define AMI_ROM_AREA_DATA   1

typedef struct AMI_ROM_AREA_ {
    LE_UINT64 Address; // Where the area is used, which can be in RAM
    LE_UINT32 Offset;  // From the start of the image, which can lie anywhere in a flash dump or an update file
    LE_UINT32 Size;
    LE_UINT32 Type; // One of AMI_ROM_AREA_*
    LE_UINT32 Attributes;
} AMI_ROM_AREA;
// The first ones tell when the firmware makes a volume known to its parts
#define AMI_ROM_AREA_EARLY_PEI    0x00000002U
#define AMI_ROM_AREA_PEI_MEMORY   0x00000004U
#define AMI_ROM_AREA_DXE_IPL      0x00000008U
#define AMI_ROM_AREA_BDS          0x00000010U
#define AMI_ROM_AREA_PEI_COPIED   0x00000020U
#define AMI_ROM_AREA_VERIFY       0x00000040U
#define AMI_ROM_AREA_NOT_CRITICAL 0x00000080U
#define AMI_ROM_AREA_SIGNED       0x00000200U // The signature of an update file covers the area
#define AMI_ROM_AREA_VITAL        0x00000400U
#define AMI_ROM_AREA_EARLY_DXE    0x00000800U
#define AMI_ROM_AREA_READ_ONLY    0x00001000U
#define AMI_ROM_AREA_BOOT_UPDATE  0x00002000U
#define AMI_ROM_AREA_RUN_UPDATE   0x00004000U
#define AMI_ROM_AREA_MEASURED     0x00008000U

typedef struct AMI_ROM_LAYOUT_ENTRY_ {
    EFI_GUID Guid; // Zeros for an area without a name
    AMI_ROM_AREA Area;
} AMI_ROM_LAYOUT_ENTRY;

// Restore previous packing rules
#pragma pack(pop)

// The subtype of the item of an area, and its lines in the info
UINT8 amiRomAreaSubtype(const UINT32 type);
void addAmiRomAreaFields(const AMI_ROM_AREA & area, ItemInfo & info);

// The section with the older layout: areas without a header or GUIDs, and one of zeros at the end
extern const UByteArray AMI_ROM_LAYOUT_SECTION_GUID; // 88A15A4F-977D-4682-B17C-DA1F316C1F32

// Parses the body of that section. Adds nothing to the tree and fails if it is no whole layout
USTATUS parseAmiOlderRomLayout(ParserContext & context, const UModelIndex & index);

// The size of the table at the offset, or 0 if there is none
UINT32 amiRomLayoutSize(RawAreaSearch & search, const UINT32 offset);
USTATUS parseAmiRomLayout(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                          const UModelIndex & parent);

#endif // AMI_ROM_LAYOUT_H
