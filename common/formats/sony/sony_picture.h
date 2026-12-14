/* sony_picture.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Sony's picture data for the screen, a compressed stream with a header.
 */

#ifndef SONY_PICTURE_H
#define SONY_PICTURE_H

#include "../../basetypes.h"
#include "../../messages.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

struct ParserContext;
struct RawAreaSearch;

namespace SonyMessages {
enum SonyMessage {
    PictureChecksumInvalid = MessageFormats::Sony + 1,
};
}

// Make sure we use right packing rules
#pragma pack(push, 1)

#define SONY_PICTURE_SIGNATURE 0x30494124UL // $AI0

typedef struct SONY_PICTURE_HEADER_ {
    LE_UINT32 Signature;
    LE_UINT32 Size;
    UINT8 Unknown[7];
    UINT8 Checksum; // Makes all bytes of the block sum up to 0
    // The header of the EFI 1.1 compressed stream, whose sizes don't count it
    LE_UINT32 CompressedSize;
    LE_UINT32 UncompressedSize;
} SONY_PICTURE_HEADER;

// Restore previous packing rules
#pragma pack(pop)

// The size of the block at the offset, or 0 if there is none
UINT32 sonyPictureSize(RawAreaSearch & search, const UINT32 offset);
USTATUS parseSonyPicture(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                         const UModelIndex & parent);

#endif // SONY_PICTURE_H
