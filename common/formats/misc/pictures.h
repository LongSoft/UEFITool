/* pictures.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 JPEG, BMP, PNG, GIF, PCX, TGA and WebP pictures.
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

typedef struct PICTURE_COLOR_ {
    UINT8 Red;
    UINT8 Green;
    UINT8 Blue;
} PICTURE_COLOR;

// A GIF file is a header with a palette behind it, and then extensions and pictures, each with a byte in front
// that says what it is. Their data are cut into blocks of up to 255 bytes, and a block without data ends them
#define GIF_SIGNATURE             0x38464947 // GIF8
#define GIF_HAS_PALETTE           0x80       // In the flags of the header, and in those of a picture
#define GIF_PALETTE_SIZE          0x07       // The colors are 2 to the power of this and one more
#define GIF_INTERLACED            0x40       // In the flags of a picture
#define GIF_EXTENSION             0x21
#define GIF_PICTURE_START         0x2C
#define GIF_END                   0x3B
#define GIF_GRAPHIC_CONTROL_LABEL 0xF9
#define GIF_HAS_TRANSPARENT_COLOR 0x01

typedef struct GIF_HEADER_ {
    LE_UINT32 Signature;
    UINT8 Version[2]; // 7a or 9a
    LE_UINT16 Width;
    LE_UINT16 Height;
    UINT8 Flags;
    UINT8 BackgroundColor;
    UINT8 AspectRatio;
} GIF_HEADER;

typedef struct GIF_PICTURE_ {
    LE_UINT16 Left;
    LE_UINT16 Top;
    LE_UINT16 Width;
    LE_UINT16 Height;
    UINT8 Flags;
} GIF_PICTURE;

typedef struct GIF_GRAPHIC_CONTROL_ {
    UINT8 Size; // Of the rest
    UINT8 Flags;
    LE_UINT16 Delay; // Of an animation, in hundredths of a second
    UINT8 TransparentColor;
} GIF_GRAPHIC_CONTROL;

// A PCX picture is a header, the pixels in runs, and a palette at the end if there is one plane of 8 bits
#define PCX_SIGNATURE      0x01050A // The manufacturer, version 5, and that the pixels are in runs
#define PCX_SIGNATURE_MASK 0xFFFFFF
#define PCX_PALETTE_MARKER 0x0C
#define PCX_BITS_PER_PLANE 8
#define PCX_COLOR_PLANES   3    // Red, green and blue, one after the other in each row
#define PCX_RUN            0xC0 // A byte from here on says how often the next one is repeated
#define PCX_RUN_LENGTH     0x3F

typedef struct PCX_HEADER_ {
    UINT8 Manufacturer;
    UINT8 Version;
    UINT8 Encoding;
    UINT8 BitsPerPixel; // Of one plane
    LE_UINT16 Left;
    LE_UINT16 Top;
    LE_UINT16 Right; // The last column and row, not the ones behind them
    LE_UINT16 Bottom;
    LE_UINT16 HorizontalResolution;
    LE_UINT16 VerticalResolution;
    PICTURE_COLOR SmallPalette[16];
    UINT8 Reserved;
    UINT8 Planes;
    LE_UINT16 BytesPerRow; // Of one plane
    LE_UINT16 PaletteKind;
    LE_UINT16 ScreenWidth;
    LE_UINT16 ScreenHeight;
    UINT8 Unused[54];
} PCX_HEADER;

typedef struct PCX_PALETTE_ {
    UINT8 Marker;
    PICTURE_COLOR Colors[256];
} PCX_PALETTE;

// A TGA picture has no signature. Its pixels are behind the header and an ID of any bytes
#define TGA_COLORS         2 // Pixels with colors of their own, not of a palette
#define TGA_PACKED_COLORS  10
#define TGA_RIGHT_TO_LEFT  0x10
#define TGA_TOP_TO_BOTTOM  0x20 // Else the lowest row is the first
#define TGA_PACKET_IS_RUN  0x80 // In the byte in front of some pixels: they are all the same, and stored once
#define TGA_PACKET_LENGTH  0x7F // How many they are, less one
#define TGA_FOOTER_SIZE    0x1A
#define TGA_MIN_PIXEL_SIZE 2
#define TGA_MAX_PIXEL_SIZE 4
#define TGA_FOOTER_MARKER  "TRUEVISION-XFILE." // The last bytes of a footer, with the 0 behind them

typedef struct TGA_HEADER_ {
    UINT8 IdSize;
    UINT8 ColorMapType;
    UINT8 ImageType;
    LE_UINT16 ColorMapStart;
    LE_UINT16 ColorMapSize;
    UINT8 ColorMapBits;
    LE_UINT16 Left;
    LE_UINT16 Top;
    LE_UINT16 Width;
    LE_UINT16 Height;
    UINT8 BitsPerPixel;
    UINT8 Flags; // The low 4 bits are the number of bits for the opacity
} TGA_HEADER;

// A WebP picture is a RIFF file like a WAVE sound (sounds.h). Its first chunk has the dimensions and says how the
// pixels are coded. An extended header is a chunk of its own in front of the ones with the pixels
#define WEBP_FORM           0x50424557UL // WEBP
#define WEBP_LOSSY          0x20385056UL // "VP8 "
#define WEBP_LOSSLESS       0x4C385056UL // VP8L
#define WEBP_EXTENDED       0x58385056UL // VP8X
#define WEBP_ANIMATED_FRAME 0x464D4E41UL // ANMF, one for each picture of an animation

#define WEBP_LOSSY_START       0x2A019D // Behind the tag of a frame that needs no other one
#define WEBP_LOSSY_NEEDS_OTHER 0x01     // In the first byte of the tag
#define WEBP_LOSSLESS_START    0x2F

typedef struct WEBP_LOSSY_HEADER_ {
    UINT8 FrameTag[3];
    UINT8 Start[3];
    union {
        LE_UINT16 WidthValue;
        LittleEndianBits<UINT16, 0, 14> Width; // The other bits say how much a viewer enlarges it
    };
    union {
        LE_UINT16 HeightValue;
        LittleEndianBits<UINT16, 0, 14> Height;
    };
} WEBP_LOSSY_HEADER;

typedef struct WEBP_LOSSLESS_HEADER_ {
    UINT8 Start;
    union {
        LE_UINT32 Value;
        LittleEndianBits<UINT32, 0, 14> WidthLessOne;
        LittleEndianBits<UINT32, 14, 14> HeightLessOne;
        LittleEndianBits<UINT32, 28, 1> HasOpacity;
        LittleEndianBits<UINT32, 29, 3> Version; // 0
    };
} WEBP_LOSSLESS_HEADER;

typedef struct WEBP_EXTENDED_HEADER_ {
    UINT8 Flags; // 10h for opacity, 02h for an animation
    UINT8 Reserved[3];
    UINT8 WidthLessOne[3];
    UINT8 HeightLessOne[3];
} WEBP_EXTENDED_HEADER;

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
// The same for a picture with a header of the format it is kept in, which begins at the offset
USTATUS parsePictureWithHeader(ParserContext & context, const UByteArray & header, const UByteArray & data,
                               const UINT32 localOffset, const UModelIndex & parent);

UINT32 gifPictureSize(RawAreaSearch & search, const UINT32 offset);
UINT32 webpPictureSize(RawAreaSearch & search, const UINT32 offset);
// PCX and TGA pictures have too little to be found by in other data, so they have to fill the section
USTATUS parseSectionPicture(ParserContext & context, const UModelIndex & index);

// Whether the whole of the data is a picture, with its name and the lines of its info
bool isPicture(const UByteArray & data, UString & name, ItemInfo & info);

#endif // PICTURES_H
