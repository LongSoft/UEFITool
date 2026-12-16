/* pictures.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 JPEG and BMP pictures.
 */

#ifndef PICTURES_H
#define PICTURES_H

#include "../../basetypes.h"
#include "../../iteminfo.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"
#include "../../ustring.h"

struct ParserContext;
struct RawAreaSearch;

// Make sure we use right packing rules
#pragma pack(push, 1)

// A JPEG picture is a row of segments, each with a marker and, but for a few, a big-endian size. Coded data
// follows a scan's segment up to the next marker that isn't a stuffed byte or a restart marker
#define JPEG_SIGNATURE      0xFFD8FF
#define JPEG_SIGNATURE_MASK 0xFFFFFF
#define JPEG_MARKER_PREFIX  0xFF
#define JPEG_MARKER_SIZE    2 // With the prefix
#define JPEG_FIRST_MARKER   0xC0
#define JPEG_FRAME_MAX      0xC2 // Baseline, extended and progressive frames
#define JPEG_FIRST_RESTART  0xD0
#define JPEG_LAST_RESTART   0xD7
#define JPEG_START          0xD8
#define JPEG_END            0xD9
#define JPEG_SCAN           0xDA
#define JPEG_MAX_SIZE       0x400000

typedef struct JPEG_FRAME_ {
    UINT8 Size[2]; // Of the segment without its marker, big-endian like the others
    UINT8 Precision;
    UINT8 Height[2];
    UINT8 Width[2];
} JPEG_FRAME;

#define BMP_SIGNATURE       0x4D42 // BM
#define BMP_SIGNATURE_MASK  0xFFFF
#define BMP_INFO_SIZE       0x28 // Of the header from InfoSize on
#define BMP_MAX_EXTRA_BYTES 3    // Some files have a few bytes more at their end

// Some pictures have "IMA" in the high byte of the bit count and the low two bytes of the compression. The other
// bytes of those fields hold their values
#define BMP_MARKER_BITS_PER_PIXEL 0x49   // I
#define BMP_MARKER_COMPRESSION    0x414D // MA

typedef struct BMP_HEADER_ {
    UINT16 Signature;
    UINT32 FileSize;
    UINT32 Reserved;
    UINT32 DataOffset;
    UINT32 InfoSize;
    INT32 Width;
    INT32 Height; // Negative if the rows go from the top to the bottom
    UINT16 Planes;
    UINT16 BitsPerPixel;
    UINT32 Compression;
} BMP_HEADER;

// Restore previous packing rules
#pragma pack(pop)

// The size of the picture at the offset, or 0 if there is none
UINT32 jpegPictureSize(RawAreaSearch & search, const UINT32 offset);
UINT32 bmpPictureSize(RawAreaSearch & search, const UINT32 offset);
USTATUS parsePicture(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                     const UModelIndex & parent);

// Whether the whole of the data is a picture, with its name and the lines of its info
bool isPicture(const UByteArray & data, UString & name, ItemInfo & info);

#endif // PICTURES_H
