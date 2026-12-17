/* intel_imd.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The $IMD image directory that region 2 holds instead of ME firmware on server flash without a PCH.
 */

#ifndef INTEL_IMD_H
#define INTEL_IMD_H

#include "../../basetypes.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

struct ParserContext;

// Make sure we use right packing rules
#pragma pack(push, 1)

// The image directory that region 2 holds instead of ME firmware on server flash without a PCH. It names the parts
// the image was built from and their versions, with no offsets or sizes
#define IMD_SIGNATURE 0x444D4924 // "$IMD"

typedef struct IMD_HEADER_ {
    LE_UINT32 Signature;
    LE_UINT32 Size; // The header and every record
    LE_UINT32 Unknown;
    LE_UINT32 Crc32; // CRC-32 of Size bytes, this field left out
} IMD_HEADER;

// Records follow the header up to Size, one after another. Properties fill a record past this fixed part up to its
// length: a key and a value, each a length byte and that many bytes
typedef struct IMD_RECORD_ {
    UINT8 Type;
    LE_UINT16 Length; // The whole record
    CHAR8 Name[32];
    LE_UINT16 Version[4];
    LE_UINT16 Unknown;
    LE_UINT16 Value;
} IMD_RECORD;

// Restore previous packing rules
#pragma pack(pop)

bool isImdRegion(const UByteArray & region);
USTATUS parseImdRegionBody(ParserContext & context, const UModelIndex & index);

#endif // INTEL_IMD_H
