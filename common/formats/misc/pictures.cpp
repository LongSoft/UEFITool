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
#include <cstddef>

#include "../../bytereader.h"
#include "../../parsercontext.h"
#include "../../types.h"
#include "../../utility.h"
#include "../formats.h"
#include "sounds.h"

struct Picture {
    Picture()
        : subtype(0),
          width(0),
          height(0),
          bitsPerPixel(0),
          size(0),
          statedSize(0),
          pictureCount(0),
          lossless(false),
          marked(false),
          checksumsValid(false)
    { }

    UINT8 subtype;
    UINT32 width;
    UINT32 height;
    UINT32 bitsPerPixel; // 0 if the format doesn't have it
    UINT32 size;         // What was read of it when it isn't a whole picture
    UINT32 statedSize;   // By the header of a BMP picture, which can be wrong
    UINT32 pictureCount; // Of a GIF picture, which is an animation if it has several, and of an animated WebP one
    bool lossless;       // A WebP picture that isn't lossy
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
        picture.size = (UINT32)(offset - start);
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

static UINT32 gifPaletteSize(const UINT8 flags)
{
    if ((flags & GIF_HAS_PALETTE) == 0)
        return 0;
    return (2U << (flags & GIF_PALETTE_SIZE)) * (UINT32)sizeof(PICTURE_COLOR);
}

// Goes over the blocks of an extension or a picture, up to the one without data
static bool passGifBlocks(const ByteReader & reader, UINT64 & offset)
{
    UINT8 size = 0;
    do {
        if (!reader.read(offset, size))
            return false;
        offset += sizeof(size) + size;
    } while (size != 0);
    return true;
}

// Goes over an extension or a picture
static bool passGifPart(const ByteReader & reader, const UINT8 kind, UINT64 & offset, Picture & picture)
{
    offset += sizeof(kind);
    if (kind == GIF_EXTENSION) {
        offset += sizeof(UINT8); // Its label
        return passGifBlocks(reader, offset);
    }
    GIF_PICTURE place;
    if (!reader.read(offset, place))
        return false;
    offset += sizeof(place) + gifPaletteSize(place.Flags) + sizeof(UINT8); // The bits of the first codes
    picture.pictureCount++;
    if (picture.bitsPerPixel == 0 && (place.Flags & GIF_HAS_PALETTE) != 0)
        picture.bitsPerPixel = (place.Flags & GIF_PALETTE_SIZE) + 1U;
    return passGifBlocks(reader, offset);
}

static bool isGifVersion(const UINT8* const version)
{
    return (version[0] == '7' || version[0] == '9') && version[1] == 'a';
}

static bool readGif(const ByteReader & reader, const UINT32 start, Picture & picture)
{
    GIF_HEADER header;
    if (!reader.read(start, header) || header.Signature != GIF_SIGNATURE || !isGifVersion(header.Version))
        return false;
    picture.subtype = Subtypes::GifPicture;
    picture.width = header.Width;
    picture.height = header.Height;
    if ((header.Flags & GIF_HAS_PALETTE) != 0)
        picture.bitsPerPixel = (header.Flags & GIF_PALETTE_SIZE) + 1U;
    UINT64 offset = (UINT64)start + sizeof(header) + gifPaletteSize(header.Flags);
    UINT8 kind = 0;
    while (reader.read(offset, kind) && (kind == GIF_EXTENSION || kind == GIF_PICTURE_START)) {
        if (!passGifPart(reader, kind, offset, picture))
            break;
    }
    if (kind == GIF_END)
        offset += sizeof(kind);
    picture.size = (UINT32)(std::min(offset, reader.size()) - start);
    return kind == GIF_END && picture.pictureCount != 0 && picture.width != 0 && picture.height != 0;
}

static bool readWebpLossy(const ByteReader & reader, const UINT64 offset, Picture & picture)
{
    WEBP_LOSSY_HEADER header;
    if (!reader.read(offset, header) || uint24ToUint32(header.Start) != WEBP_LOSSY_START)
        return false;
    picture.width = header.Width;
    picture.height = header.Height;
    return (header.FrameTag[0] & WEBP_LOSSY_NEEDS_OTHER) == 0;
}

static bool readWebpLossless(const ByteReader & reader, const UINT64 offset, Picture & picture)
{
    WEBP_LOSSLESS_HEADER header;
    if (!reader.read(offset, header) || header.Start != WEBP_LOSSLESS_START || header.Version != 0)
        return false;
    picture.width = header.WidthLessOne + 1U;
    picture.height = header.HeightLessOne + 1U;
    return true;
}

static bool readWebpExtended(const ByteReader & reader, const UINT64 offset, Picture & picture)
{
    WEBP_EXTENDED_HEADER header;
    if (!reader.read(offset, header))
        return false;
    picture.width = uint24ToUint32(header.WidthLessOne) + 1U;
    picture.height = uint24ToUint32(header.HeightLessOne) + 1U;
    return true;
}

// The data of a chunk that begins at the offset, by which the picture has its dimensions
static bool readWebpHeader(const ByteReader & reader, const UINT64 offset, const RIFF_CHUNK & chunk,
                           Picture & picture)
{
    if (chunk.Name == WEBP_LOSSY)
        return chunk.Size >= sizeof(WEBP_LOSSY_HEADER) && readWebpLossy(reader, offset, picture);
    if (chunk.Name == WEBP_LOSSLESS)
        return chunk.Size >= sizeof(WEBP_LOSSLESS_HEADER) && readWebpLossless(reader, offset, picture);
    return chunk.Name == WEBP_EXTENDED
        && chunk.Size >= sizeof(WEBP_EXTENDED_HEADER)
        && readWebpExtended(reader, offset, picture);
}

// The chunks have to fill the size that stands in the header
static bool readWebp(const ByteReader & reader, const UINT32 start, Picture & picture)
{
    RIFF_HEADER header;
    RIFF_CHUNK chunk;
    UINT64 offset = (UINT64)start + sizeof(header);
    if (!reader.read(start, header) || header.Form != WEBP_FORM || !reader.read(offset, chunk))
        return false;
    const UINT64 size = (UINT64)header.Size + offsetof(RIFF_HEADER, Form);
    if (!reader.fits(start, size) || !readWebpHeader(reader, offset + sizeof(chunk), chunk, picture))
        return false;
    picture.subtype = Subtypes::WebpPicture;
    const UINT64 end = start + size;
    bool hasPixels = false;
    while (offset < end && reader.read(offset, chunk)) {
        const UINT64 next = offset + sizeof(chunk) + chunk.Size + chunk.Size % 2;
        if (next > end)
            break;
        if (chunk.Name == WEBP_ANIMATED_FRAME)
            picture.pictureCount++;
        if (chunk.Name == WEBP_LOSSY || chunk.Name == WEBP_LOSSLESS) {
            hasPixels = true;
            picture.lossless = chunk.Name == WEBP_LOSSLESS;
        }
        offset = next;
    }
    picture.size = (UINT32)(offset - start);
    const bool hasDimensions = picture.width != 0 && picture.height != 0;
    return offset == end && hasDimensions && (hasPixels || picture.pictureCount != 0);
}

// The offset behind the runs that stand for the size, or 0 if they don't end with it
static UINT64 pcxRunsEnd(const ByteReader & reader, UINT64 offset, const UINT64 size)
{
    UINT64 unpackedSize = 0;
    UINT8 value = 0;
    while (unpackedSize < size) {
        if (!reader.read(offset, value))
            return 0;
        offset += sizeof(value);
        if (value < PCX_RUN) {
            unpackedSize++;
            continue;
        }
        unpackedSize += value & PCX_RUN_LENGTH;
        offset += sizeof(value);
    }
    return unpackedSize == size ? offset : 0;
}

// The picture has to fill the data
static bool readPcx(const ByteReader & reader, Picture & picture)
{
    UINT32 signature = 0;
    PCX_HEADER header;
    if (!reader.read(0, signature) || (signature & PCX_SIGNATURE_MASK) != PCX_SIGNATURE || !reader.read(0, header))
        return false;
    if (header.BitsPerPixel != PCX_BITS_PER_PLANE || (header.Planes != 1 && header.Planes != PCX_COLOR_PLANES))
        return false;
    if (header.Right < header.Left || header.Bottom < header.Top)
        return false;
    picture.subtype = Subtypes::PcxPicture;
    picture.width = header.Right - header.Left + 1U;
    picture.height = header.Bottom - header.Top + 1U;
    picture.bitsPerPixel = (UINT32)header.Planes * header.BitsPerPixel;
    picture.size = (UINT32)reader.size();
    if (header.BytesPerRow < picture.width)
        return false;

    const UINT64 rowSize = (UINT64)header.BytesPerRow * header.Planes;
    const UINT64 end = pcxRunsEnd(reader, sizeof(header), rowSize * picture.height);
    if (end == 0 || end > reader.size())
        return false;
    PCX_PALETTE palette;
    const bool hasPalette = reader.read(end, palette) && palette.Marker == PCX_PALETTE_MARKER;
    if (!hasPalette)
        return end == reader.size() && header.Planes != 1;
    return end + sizeof(palette) == reader.size();
}

// The offset behind the packets that stand for the count of pixels, or 0 if they don't end with it
static UINT64 tgaPacketsEnd(const ByteReader & reader, UINT64 offset, const UINT64 count, const UINT32 pixelSize)
{
    UINT64 unpackedCount = 0;
    UINT8 packet = 0;
    while (unpackedCount < count) {
        if (!reader.read(offset, packet))
            return 0;
        const UINT32 pixels = (packet & TGA_PACKET_LENGTH) + 1U;
        unpackedCount += pixels;
        offset += sizeof(packet);
        offset += (packet & TGA_PACKET_IS_RUN) != 0 ? pixelSize : (UINT64)pixels * pixelSize;
    }
    return unpackedCount == count ? offset : 0;
}

// Whether the header tells of pixels with colors of their own. Some state the size of a palette all the same
static bool isTgaHeader(const TGA_HEADER & header)
{
    if (header.ImageType != TGA_COLORS && header.ImageType != TGA_PACKED_COLORS)
        return false;
    if (header.ColorMapType != 0 || header.Width == 0 || header.Height == 0)
        return false;
    const UINT32 pixelSize = header.BitsPerPixel / 8U;
    return header.BitsPerPixel % 8 == 0 && pixelSize >= TGA_MIN_PIXEL_SIZE && pixelSize <= TGA_MAX_PIXEL_SIZE;
}

static bool hasTgaFooter(const ByteReader & reader, const UINT64 offset)
{
    static const char MARKER[] = TGA_FOOTER_MARKER;
    std::vector<char> marker;
    return offset + TGA_FOOTER_SIZE == reader.size()
        && reader.readArray(reader.size() - sizeof(MARKER), sizeof(MARKER), marker)
        && std::equal(marker.begin(), marker.end(), MARKER);
}

// Without a signature, it is the size that tells a picture from other data: the pixels have to end with the data,
// or a footer has to follow them
static bool readTga(const ByteReader & reader, Picture & picture)
{
    TGA_HEADER header;
    if (!reader.read(0, header) || !isTgaHeader(header))
        return false;
    picture.subtype = Subtypes::TgaPicture;
    picture.width = header.Width;
    picture.height = header.Height;
    picture.bitsPerPixel = header.BitsPerPixel;
    picture.size = (UINT32)reader.size();
    const UINT32 pixelSize = header.BitsPerPixel / 8U;
    const UINT64 count = (UINT64)picture.width * picture.height;
    const UINT64 pixels = sizeof(header) + (UINT64)header.IdSize;
    UINT64 end = pixels + count * pixelSize;
    if (header.ImageType == TGA_PACKED_COLORS)
        end = tgaPacketsEnd(reader, pixels, count, pixelSize);
    return end == reader.size() || (end != 0 && hasTgaFooter(reader, end));
}

// A picture of a kind that is only known by filling the data
static bool readWholePicture(const ByteReader & reader, Picture & picture)
{
    return readPcx(reader, picture) || readTga(reader, picture);
}

static bool readPicture(const ByteReader & reader, const UINT32 start, Picture & picture)
{
    UINT32 value = 0;
    if (!reader.read(start, value))
        return false;
    if (value == GIF_SIGNATURE)
        return readGif(reader, start, picture);
    if (value == RIFF_SIGNATURE)
        return readWebp(reader, start, picture);
    if ((value & JPEG_SIGNATURE_MASK) == JPEG_SIGNATURE)
        return readJpeg(reader, start, picture);
    if (value == PNG_SIGNATURE)
        return readPng(reader, start, picture);
    if ((value & BMP_SIGNATURE_MASK) == BMP_SIGNATURE)
        return readBmp(reader, start, picture);
    return start == 0 && readWholePicture(reader, picture);
}

typedef bool (*PictureReader)(const ByteReader & reader, const UINT32 start, Picture & picture);

// A picture without an end covers the data read to find that out: no other one starts in it, and looking for it
// would read the same data again and again
static UINT32 pictureSizeWith(const PictureReader read, const CoveringFormats::CoveringFormat format,
                              RawAreaSearch & search, const UINT32 offset)
{
    Picture picture;
    if (search.isCovered(format, offset))
        return 0;
    if (read(search.reader, offset, picture))
        return picture.size;
    search.covered.ends[format] = offset + picture.size;
    return 0;
}

UINT32 jpegPictureSize(RawAreaSearch & search, const UINT32 offset)
{
    return pictureSizeWith(readJpeg, CoveringFormats::Jpeg, search, offset);
}

UINT32 gifPictureSize(RawAreaSearch & search, const UINT32 offset)
{
    return pictureSizeWith(readGif, CoveringFormats::Gif, search, offset);
}

UINT32 webpPictureSize(RawAreaSearch & search, const UINT32 offset)
{
    return pictureSizeWith(readWebp, CoveringFormats::Webp, search, offset);
}

UINT32 bmpPictureSize(RawAreaSearch & search, const UINT32 offset)
{
    Picture picture;
    if (!readBmp(search.reader, offset, picture))
        return 0;
    return picture.size;
}

UINT32 pngPictureSize(RawAreaSearch & search, const UINT32 offset)
{
    return pictureSizeWith(readPng, CoveringFormats::Png, search, offset);
}

static UString pictureName(const Picture & picture)
{
    if (picture.subtype == Subtypes::JpegPicture)
        return UString("JPEG picture");
    if (picture.subtype == Subtypes::PngPicture)
        return UString("PNG picture");
    if (picture.subtype == Subtypes::GifPicture)
        return UString("GIF picture");
    if (picture.subtype == Subtypes::WebpPicture)
        return UString("WebP picture");
    if (picture.subtype == Subtypes::PcxPicture)
        return UString("PCX picture");
    if (picture.subtype == Subtypes::TgaPicture)
        return UString("TGA picture");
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
    if (picture.pictureCount != 0)
        info.number("Pictures", picture.pictureCount);
    const char* const compression = picture.lossless ? "lossless" : "lossy";
    if (picture.pictureCount == 0 && picture.subtype == Subtypes::WebpPicture)
        info.text("Compression", UString(compression));
    if (picture.marked)
        info.text("Marker", UString("IMA, in the bit count and compression fields"));
    if (picture.subtype == Subtypes::PngPicture)
        info.result("Chunk checksums", picture.checksumsValid);
    return info;
}

USTATUS parsePicture(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                     const UModelIndex & parent)
{
    return parsePictureWithHeader(context, UByteArray(), data, localOffset, parent);
}

USTATUS parsePictureWithHeader(ParserContext & context, const UByteArray & header, const UByteArray & data,
                               const UINT32 localOffset, const UModelIndex & parent)
{
    Picture picture;
    if (!readPicture(ByteReader(data), 0, picture))
        return U_INVALID_PARAMETER;
    if (picture.subtype == Subtypes::PngPicture)
        picture.checksumsValid = pngChecksumsValid(data);
    const UModelIndex index = context.model->addItem(
        localOffset, Types::Picture, picture.subtype, pictureName(picture), dimensions(picture),
        pictureInfo(picture).toString(), header, data, UByteArray(), parent);
    const bool checksumInvalid = picture.subtype == Subtypes::PngPicture && !picture.checksumsValid;
    if (checksumInvalid)
        context.msgError(PictureMessages::PngChecksumInvalid,
                         UString("PNG picture has a chunk with an invalid checksum"), index);
    return U_SUCCESS;
}

USTATUS parseSectionPicture(ParserContext & context, const UModelIndex & index)
{
    Picture picture;
    const UByteArray body = context.model->body(index);
    if (!readWholePicture(ByteReader(body), picture))
        return U_INVALID_PARAMETER;
    return parsePicture(context, body, context.model->headerSize(index), index);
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
