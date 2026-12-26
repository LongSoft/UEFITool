/* pictures.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of pictures, called through the table of formats.
 */

#include "pictures.h"

#include <algorithm>

#include "../../bytereader.h"
#include "../../parsercontext.h"
#include "../../types.h"
#include "../../utility.h"
#include "../formats.h"

struct Picture {
    Picture()
        : subtype(0),
          width(0),
          height(0),
          bitsPerPixel(0),
          size(0),
          statedSize(0),
          marked(false),
          checksumsValid(false)
    { }

    UINT8 subtype;
    UINT32 width;
    UINT32 height;
    UINT32 bitsPerPixel; // 0 if the format doesn't have it
    UINT32 size;         // What was read of it when it isn't a whole picture
    UINT32 statedSize;   // By the header of a BMP picture, which can be wrong
    bool marked;         // A BMP picture with "IMA" in its header
    bool checksumsValid; // Of all chunks of a PNG picture, once they are verified
};

bool readJpegMarker(const ByteReader & reader, const UINT64 offset, UINT8 & marker)
{
    UINT8 prefix = 0;
    return reader.read(offset, prefix)
        && prefix == JPEG_MARKER_PREFIX
        && reader.read(offset + sizeof(prefix), marker);
}

UINT32 jpegScanEnd(const ByteReader & reader, UINT32 offset, const UINT32 end)
{
    for (; offset + 1 < end; offset++) {
        UINT8 marker = 0;
        if (!readJpegMarker(reader, offset, marker) || marker == 0)
            continue;
        if (marker < JPEG_FIRST_RESTART || marker > JPEG_LAST_RESTART)
            break;
    }
    return offset;
}

// Whether a segment follows the marker. A start can't come again
static bool hasSegment(const UINT8 marker)
{
    const bool isRestartOrStart = marker >= JPEG_FIRST_RESTART && marker <= JPEG_START;
    return marker >= JPEG_FIRST_MARKER && !isRestartOrStart && marker != JPEG_MARKER_PREFIX;
}

static bool readJpeg(const ByteReader & reader, const UINT32 start, Picture & picture)
{
    const UINT32 end = (UINT32)std::min(reader.size(), (UINT64)start + JPEG_MAX_SIZE);
    UINT32 offset = start + JPEG_MARKER_SIZE;
    bool hasScan = false;
    UINT8 marker = 0;
    picture.subtype = Subtypes::JpegPicture;
    while (offset + 1 < end && readJpegMarker(reader, offset, marker)) {
        if (marker == JPEG_END) {
            picture.size = offset + JPEG_MARKER_SIZE - start;
            return picture.width != 0 && picture.height != 0 && hasScan;
        }
        const UINT64 segment = (UINT64)offset + JPEG_MARKER_SIZE;
        UINT8 sizeBytes[2];
        if (!hasSegment(marker) || !reader.read(segment, sizeBytes))
            break;
        const UINT32 segmentSize = bigEndian16(sizeBytes);
        if (segmentSize < sizeof(sizeBytes) || segment + segmentSize > end)
            break;
        JPEG_FRAME frame;
        if (marker <= JPEG_FRAME_MAX) {
            if (segmentSize < sizeof(frame) || !reader.read(segment, frame))
                break;
            picture.height = bigEndian16(frame.Height);
            picture.width = bigEndian16(frame.Width);
        }
        offset = (UINT32)segment + segmentSize;
        if (marker == JPEG_SCAN) {
            hasScan = true;
            offset = jpegScanEnd(reader, offset, end);
        }
    }
    picture.size = std::min(offset, end) - start;
    return false;
}

// Takes the marker out of the header. Returns whether there was one
static bool clearBmpMarker(BMP_HEADER & header)
{
    if (header.BitsPerPixel >> 8 != BMP_MARKER_BITS_PER_PIXEL
        || (UINT16)header.Compression != BMP_MARKER_COMPRESSION)
        return false;
    header.BitsPerPixel = (UINT8)header.BitsPerPixel;
    header.Compression = header.Compression >> 16;
    return true;
}

UByteArray simplifiedBmp(const UByteArray & picture)
{
    BMP_HEADER header;
    if (!ByteReader(picture).read(0, header))
        return picture;
    clearBmpMarker(header);
    if (header.InfoSize == BMP_INFO_SIZE_3)
        header.InfoSize = BMP_INFO_SIZE;
    return UByteArray(reinterpret_cast<const char*>(&header), sizeof(header)) + picture.mid(sizeof(header));
}

static bool isBmpInfoSize(const UINT32 size)
{
    return size == BMP_INFO_SIZE || size == BMP_INFO_SIZE_3 || size == BMP_INFO_SIZE_4 || size == BMP_INFO_SIZE_5;
}

static bool isBmpUnpacked(const UINT32 compression, const UINT32 bitsPerPixel)
{
    if (compression == BMP_COMPRESSION_MASKS)
        return bitsPerPixel == 16 || bitsPerPixel == 32;
    return compression == BMP_COMPRESSION_NONE && bitsPerPixel != 0;
}

// Whether that many bytes hold pixels of this size, with nothing else behind them
static bool isBmpSize(const UINT64 size, const UINT64 pixelsEnd)
{
    return pixelsEnd <= size && size - pixelsEnd <= BMP_MAX_EXTRA_BYTES;
}

// The size stands in the header, and is that of the pixels: every row takes a multiple of 4 bytes. Only a picture
// that fills the data counts without that
static bool readBmp(const ByteReader & reader, const UINT32 start, Picture & picture)
{
    BMP_HEADER header;
    if (!reader.read(start, header) || header.DataOffset < sizeof(header))
        return false;
    picture.marked = clearBmpMarker(header);
    const UINT32 bitsPerPixel = header.BitsPerPixel;
    if (!isBmpInfoSize(header.InfoSize) || header.Planes != 1 || !isBmpUnpacked(header.Compression, bitsPerPixel))
        return false;
    if (header.Width <= 0 || header.Height == 0)
        return false;
    picture.subtype = Subtypes::BmpPicture;
    picture.width = (UINT32)header.Width;
    picture.height = (UINT32)header.Height;
    if (header.Height < 0)
        picture.height = 0U - picture.height;
    picture.bitsPerPixel = bitsPerPixel;
    picture.statedSize = header.FileSize;
    const UINT64 rowSize = ((UINT64)picture.width * bitsPerPixel + 31) / 32 * 4;
    const UINT64 pixelsEnd = header.DataOffset + rowSize * picture.height;
    if (isBmpSize(header.FileSize, pixelsEnd) && reader.fits(start, header.FileSize)) {
        picture.size = header.FileSize;
        return true;
    }
    picture.size = (UINT32)reader.size();
    return start == 0 && isBmpSize(reader.size(), pixelsEnd);
}

// The channels of a pixel, by the color type
static const UINT8 PNG_CHANNELS[PNG_COLOR_TYPES] = { 1, 0, 3, 1, 2, 0, 4 };

// The header comes first, and the chunks go on up to the last one
static bool readPng(const ByteReader & reader, const UINT32 start, Picture & picture)
{
    UINT32 signatureRest = 0;
    PNG_CHUNK_HEADER chunk;
    PNG_HEADER header;
    const UINT64 headerOffset = (UINT64)start + PNG_SIGNATURE_SIZE;
    if (!reader.read((UINT64)start + sizeof(UINT32), signatureRest) || signatureRest != PNG_SIGNATURE_REST)
        return false;
    if (!reader.read(headerOffset, chunk)
        || chunk.Name != PNG_HEADER_NAME
        || bigEndian32(chunk.Size) != sizeof(header))
        return false;
    if (!reader.read(headerOffset + sizeof(chunk), header))
        return false;

    // Every chunk takes at least the bytes of its header, so the walk ends with the data
    UINT64 offset = headerOffset;
    for (;;) {
        if (!reader.read(offset, chunk))
            return false;
        const UINT64 end = offset + sizeof(chunk) + bigEndian32(chunk.Size) + sizeof(PNG_CHUNK_END);
        if (!reader.fits(offset, end - offset))
            return false;
        offset = end;
        if (chunk.Name == PNG_END_NAME)
            break;
    }
    picture.subtype = Subtypes::PngPicture;
    picture.width = bigEndian32(header.Width);
    picture.height = bigEndian32(header.Height);
    if (header.ColorType < PNG_COLOR_TYPES)
        picture.bitsPerPixel = (UINT32)header.BitDepth * PNG_CHANNELS[header.ColorType];
    picture.size = (UINT32)(offset - start);
    return picture.width != 0 && picture.height != 0;
}

// Every chunk of the picture, which fills the data, ends with the CRC32 of its name and data
static bool pngChecksumsValid(const UByteArray & data)
{
    const ByteReader reader(data);
    UINT64 offset = PNG_SIGNATURE_SIZE;
    PNG_CHUNK_HEADER chunk;
    while (reader.read(offset, chunk)) {
        const UINT32 size = bigEndian32(chunk.Size);
        const UINT64 endOffset = offset + sizeof(chunk) + size;
        PNG_CHUNK_END end;
        if (!reader.read(endOffset, end))
            return false;
        const UByteArray covered = data.mid((int)(offset + sizeof(chunk.Size)), (int)(sizeof(chunk.Name) + size));
        const UINT32 computed =
            (UINT32)crc32(0, reinterpret_cast<const Bytef*>(covered.constData()), (uInt)covered.size());
        if (bigEndian32(end.Crc) != computed)
            return false;
        offset = endOffset + sizeof(end);
    }
    return true;
}

static bool readPicture(const ByteReader & reader, const UINT32 start, Picture & picture)
{
    UINT32 value = 0;
    if (!reader.read(start, value))
        return false;
    if ((value & JPEG_SIGNATURE_MASK) == JPEG_SIGNATURE)
        return readJpeg(reader, start, picture);
    if (value == PNG_SIGNATURE)
        return readPng(reader, start, picture);
    return (value & BMP_SIGNATURE_MASK) == BMP_SIGNATURE && readBmp(reader, start, picture);
}

// A picture without an end covers the data read to find that out: no other one starts in it, and looking for it
// would read the same data again and again
UINT32 jpegPictureSize(RawAreaSearch & search, const UINT32 offset)
{
    Picture picture;
    if (offset < search.coveredEnd)
        return 0;
    if (readJpeg(search.reader, offset, picture))
        return picture.size;
    search.coveredEnd = offset + picture.size;
    return 0;
}

UINT32 bmpPictureSize(RawAreaSearch & search, const UINT32 offset)
{
    Picture picture;
    if (offset < search.coveredEnd || !readBmp(search.reader, offset, picture))
        return 0;
    return picture.size;
}

UINT32 pngPictureSize(RawAreaSearch & search, const UINT32 offset)
{
    Picture picture;
    if (offset < search.coveredEnd || !readPng(search.reader, offset, picture))
        return 0;
    return picture.size;
}

static UString pictureName(const Picture & picture)
{
    if (picture.subtype == Subtypes::JpegPicture)
        return UString("JPEG picture");
    if (picture.subtype == Subtypes::PngPicture)
        return UString("PNG picture");
    return UString("BMP picture");
}

static UString dimensions(const Picture & picture)
{
    return usprintf("%u x %u", picture.width, picture.height);
}

static ItemInfo pictureInfo(const Picture & picture)
{
    ItemInfo info;
    info.text("Dimensions", dimensions(picture));
    if (picture.bitsPerPixel != 0)
        info.number("Bits per pixel", picture.bitsPerPixel);
    if (picture.subtype == Subtypes::BmpPicture && picture.statedSize != picture.size)
        info.text("Stated size", usprintf("%Xh (%u), wrong", picture.statedSize, picture.statedSize));
    if (picture.marked)
        info.text("Marker", UString("IMA, in the bit count and compression fields"));
    if (picture.subtype == Subtypes::PngPicture)
        info.result("Chunk checksums", picture.checksumsValid);
    return info;
}

USTATUS parsePicture(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                     const UModelIndex & parent)
{
    Picture picture;
    if (!readPicture(ByteReader(data), 0, picture))
        return U_INVALID_PARAMETER;
    if (picture.subtype == Subtypes::PngPicture)
        picture.checksumsValid = pngChecksumsValid(data);
    const UModelIndex index = context.model->addItem(
        localOffset, Types::Picture, picture.subtype, pictureName(picture), dimensions(picture),
        pictureInfo(picture).toString(), UByteArray(), data, UByteArray(), parent);
    const bool checksumInvalid = picture.subtype == Subtypes::PngPicture && !picture.checksumsValid;
    if (checksumInvalid)
        context.msgError(PictureMessages::PngChecksumInvalid,
                         UString("PNG picture has a chunk with an invalid checksum"), index);
    return U_SUCCESS;
}

bool isPicture(const UByteArray & data, UString & name, ItemInfo & info)
{
    Picture picture;
    if (!readPicture(ByteReader(data), 0, picture) || picture.size != (UINT32)data.size())
        return false;
    if (picture.subtype == Subtypes::PngPicture)
        picture.checksumsValid = pngChecksumsValid(data);
    name = pictureName(picture);
    info = pictureInfo(picture);
    return true;
}
