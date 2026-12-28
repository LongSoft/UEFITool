/* ami_hashed_rom_layout.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The areas of an image with the hash of each, which newer Aptio firmware signs.
 */

#ifndef AMI_HASHED_ROM_LAYOUT_H
#define AMI_HASHED_ROM_LAYOUT_H

#include "../../basetypes.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

struct ParserContext;

// Make sure we use right packing rules
#pragma pack(push, 1)

#define AMI_HASHED_ROM_LAYOUT_SIGNATURE 0x54464D48UL // HMFT
#define AMI_HASHED_ROM_LAYOUT_VERSION   2

#define AMI_HASHED_ROM_LAYOUT_SHA256 1
#define AMI_HASHED_ROM_LAYOUT_SHA384 2

// The entries follow the header, each an AMI_ROM_AREA, and then a hash for each of them
typedef struct AMI_HASHED_ROM_LAYOUT_HEADER_ {
    LE_UINT32 Signature;
    LE_UINT32 Version;
    LE_UINT32 HeaderSize;
    LE_UINT32 TotalSize; // Of the header, the entries and the hashes
    LE_UINT16 Year;
    UINT8 Month;
    UINT8 Day;
    UINT8 Hour;
    UINT8 Minute;
    UINT8 Second;
    UINT8 Reserved[9];
    LE_UINT32 EntrySize;
    LE_UINT32 EntryCount;
    LE_UINT32 HashAlgorithm; // One of AMI_HASHED_ROM_LAYOUT_*
    LE_UINT32 HashSize;
    LE_UINT32 HashOffset; // From the start of the header
} AMI_HASHED_ROM_LAYOUT_HEADER;

// Restore previous packing rules
#pragma pack(pop)

// The size of the table the data starts with, or 0 if it starts with none of a known layout
UINT32 amiHashedRomLayoutSize(const UByteArray & data);

// Parses the body of a capsule header copy. Adds nothing to the tree and fails if it doesn't start with a table
USTATUS parseAmiHashedRomLayout(ParserContext & context, const UModelIndex & index);

// Compares the hashes with the areas of the image
void verifyAmiHashedRomLayouts(ParserContext & context);

// Whether a signed layout lies in this range of the opened image, and its hashes prove all the rest of the range:
// one of IntegrityResults, which is NotVerified when there was too much to hash to tell
UINT8 onlyHashedRomLayoutDiffers(const ParserContext & context, const UINT32 start, const UINT32 size);

#endif // AMI_HASHED_ROM_LAYOUT_H
