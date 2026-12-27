/* asus_gpnv.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The store of ASUS laptops for data of the machine, such as its serial numbers.
 */

#ifndef ASUS_GPNV_H
#define ASUS_GPNV_H

#include "../../basetypes.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

struct ParserContext;
struct RawAreaSearch;

// Make sure we use right packing rules
#pragma pack(push, 1)

#define ASUS_GPNV_SIGNATURE    0x564E5047UL // GPNV
#define ASUS_GPNV_NAME_LETTERS 4

// A block of the store, with its data behind this header
typedef struct ASUS_GPNV_BLOCK_HEADER_ {
    LE_UINT32 Signature;
    LE_UINT16 Size; // With this header
    UINT8 State;
    char Name[ASUS_GPNV_NAME_LETTERS + 1]; // With a zero behind the letters
} ASUS_GPNV_BLOCK_HEADER;

// Restore previous packing rules
#pragma pack(pop)

namespace GpnvStates {
enum GpnvState {
    Old, // A block with the same name behind it took its place
    Current
};
}

// How large all blocks from this offset on are, or 0 when there is none
UINT32 asusGpnvSize(RawAreaSearch & search, const UINT32 offset);
USTATUS parseAsusGpnv(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                      const UModelIndex & parent);

#endif // ASUS_GPNV_H
