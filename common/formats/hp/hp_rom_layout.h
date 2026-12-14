/* hp_rom_layout.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 HP's ROM layout table.
 */

#ifndef HP_ROM_LAYOUT_H
#define HP_ROM_LAYOUT_H

#include <vector>

#include "../../basetypes.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

struct ParserContext;

// Make sure we use right packing rules
#pragma pack(push, 1)

// The body of HP's ROM layout file: the signature, then an entry for each flash region up to an entry of zeros
#define HP_ROM_LAYOUT_SIGNATURE      "$HPROMLAYOUTDXE"
#define HP_ROM_LAYOUT_SIGNATURE_SIZE 16

typedef struct HP_ROM_LAYOUT_ENTRY_ {
    LE_UINT32 Type;
    LE_UINT32 Address;
    LE_UINT32 Size;
    LE_UINT32 Reserved;
} HP_ROM_LAYOUT_ENTRY;

// Restore previous packing rules
#pragma pack(pop)

// Reads the entries of a table from size bytes at the offset, without the one of zeros. Without that one, the
// entries end with the last whole one that fits
bool readHpRomLayout(const UByteArray & data, const UINT32 offset, const UINT32 size,
                     std::vector<HP_ROM_LAYOUT_ENTRY> & entries, bool & terminated);

// Adds the table below the file it fills, or fails without changing anything
USTATUS parseHpRomLayoutFile(ParserContext & context, const UModelIndex & index);

#endif // HP_ROM_LAYOUT_H
