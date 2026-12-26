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
#include "../../messages.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"
#include "../../ustring.h"

class ByteReader;
struct ParserContext;
struct RawAreaSearch;

namespace PictureMessages {
enum PictureMessage {
    PngChecksumInvalid = MessageFormats::Picture + 1,
};
}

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
#define BMP_INFO_SIZE_3     0x38 // The later ones hold the masks of the colors, then the color space
#define BMP_INFO_SIZE_4     0x6C
#define BMP_INFO_SIZE_5     0x7C
#define BMP_MAX_EXTRA_BYTES 3    // Some files have a few bytes more at their end

#define BMP_COMPRESSION_NONE  0
#define BMP_COMPRESSION_MASKS 3 // Not packed either: masks tell which bits of a pixel are red, green and blue

// Some pictures have "IMA" in the high byte of the bit count and the low two bytes of the compression. The other
// bytes of those fields hold their values
#define BMP_MARKER_BITS_PER_PIXEL 0x49   // I
#define BMP_MARKER_COMPRESSION    0x414D // MA

// A PNG picture is its signature and a row of chunks up to the one named IEND, of which IHDR is the first. A
// chunk is the size of its data and its name, the data, and the CRC32 of name and data. Numbers have the highest
// byte first
#define PNG_SIGNATURE      0x474E5089 // The first four bytes of the signature
#define PNG_SIGNATURE_REST 0x0A1A0A0D // The last four
#define PNG_SIGNATURE_SIZE 8
#define PNG_HEADER_NAME    0x52444849 // IHDR, as the signature is read
#define PNG_END_NAME       0x444E4549 // IEND
#define PNG_COLOR_TYPES    7          // Gray, none, RGB, palette, gray with alpha, none, RGB with alpha

typedef struct PNG_CHUNK_HEADER_ {
    UINT8 Size[4]; // Of the data
    LE_UINT32 Name;
} PNG_CHUNK_HEADER;

typedef struct PNG_CHUNK_END_ {
    UINT8 Crc[4];
} PNG_CHUNK_END;

typedef struct PNG_HEADER_ {
    UINT8 Width[4];
    UINT8 Height[4];
    UINT8 BitDepth; // Of each channel
    UINT8 ColorType;
    UINT8 Compression;
    UINT8 Filter;
    UINT8 Interlace;
} PNG_HEADER;

typedef struct BMP_HEADER_ {
    LE_UINT16 Signature;
    LE_UINT32 FileSize;
    LE_UINT32 Reserved; // For the program that made the picture
    LE_UINT32 DataOffset;
    LE_UINT32 InfoSize;
    LE_INT32 Width;
    LE_INT32 Height; // Negative if the rows go from the top to the bottom
    LE_UINT16 Planes;
    LE_UINT16 BitsPerPixel;
    LE_UINT32 Compression;
} BMP_HEADER;

// Restore previous packing rules
#pragma pack(pop)

// The picture for a program that knows neither the marker nor the header of 38h bytes. What follows the first 28h
// bytes of that header lies where it would behind the shortest one
UByteArray simplifiedBmp(const UByteArray & picture);

// The byte behind the prefix of a marker of a JPEG picture
bool readJpegMarker(const ByteReader & reader, const UINT64 offset, UINT8 & marker);
// The offset of the marker behind the coded data of a scan, which starts at the offset
UINT32 jpegScanEnd(const ByteReader & reader, UINT32 offset, const UINT32 end);

// The size of the picture at the offset, or 0 if there is none
UINT32 jpegPictureSize(RawAreaSearch & search, const UINT32 offset);
UINT32 bmpPictureSize(RawAreaSearch & search, const UINT32 offset);
UINT32 pngPictureSize(RawAreaSearch & search, const UINT32 offset);
USTATUS parsePicture(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                     const UModelIndex & parent);

// Whether the whole of the data is a picture, with its name and the lines of its info
bool isPicture(const UByteArray & data, UString & name, ItemInfo & info);

#endif // PICTURES_H
