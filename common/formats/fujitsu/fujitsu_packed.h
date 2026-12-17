/* fujitsu_packed.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Data in the flash of Fujitsu's laptops, packed in pieces.
 */

#ifndef FUJITSU_PACKED_H
#define FUJITSU_PACKED_H

#include "../../compression/tiano.h"
#include "../../basetypes.h"
#include "../../messages.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

struct ParserContext;
struct RawAreaSearch;

namespace FujitsuMessages {
enum FujitsuMessage {
    UnpackFailed = MessageFormats::Fujitsu + 1,
};
}

// Make sure we use right packing rules
#pragma pack(push, 1)

// The number of pieces is all there is to find the data by. The table of formats has only its upper bits
#define FUJITSU_PACKED_MAX_PIECES 32
#define FUJITSU_PACKED_VALUE      0
#define FUJITSU_PACKED_VALUE_MASK 0xFFFFFFC0UL
#define FUJITSU_PACKED_PIECE_SIZE 0x10000

typedef struct FUJITSU_PACKED_HEADER_ {
    LE_UINT32 PieceCount;
    LE_UINT32 UnpackedSize;
    LE_UINT32 Size; // Of the whole block
} FUJITSU_PACKED_HEADER;

typedef struct FUJITSU_PACKED_PIECE_ {
    LE_UINT32 UnpackedSize;
    LE_UINT32 StreamSize;
    TIANO_STREAM_HEADER Stream; // The start of the stream, which states both sizes too
} FUJITSU_PACKED_PIECE;

// What some of the data are when they are unpacked: settings of Insyde's flash tool
#define INSYDE_FLASH_SETTINGS        "$_IFLASH_INI_IMG"
#define INSYDE_FLASH_SETTINGS_OFFSET 8

// Restore previous packing rules
#pragma pack(pop)

// The size of the block at the offset, or 0 if there is none
UINT32 fujitsuPackedSize(RawAreaSearch & search, const UINT32 offset);
USTATUS parseFujitsuPacked(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                           const UModelIndex & parent);

#endif // FUJITSU_PACKED_H
