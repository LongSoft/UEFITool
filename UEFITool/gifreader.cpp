/* gifreader.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The reader of GIF pictures.
 */

#include "gifreader.h"

#include "../common/bytereader.h"
#include "../common/formats/misc/pictures.h"

static const UINT8 MIN_VALUE_BITS = 2;
static const UINT8 MAX_VALUE_BITS = 8;
static const UINT32 MAX_CODE_BITS = 12;
static const int NO_COLOR = -1;
static const size_t OPACITY_BYTE = 3;

// A string of values that a code stands for. Each is one that came before, so it is kept as its place there
struct CodeString {
    size_t start;
    size_t size;
};

// Codes of a changing number of bits, from the lowest one of each byte
class CodeReader {
public:
    explicit CodeReader(const std::vector<UINT8> & codes) : codes(codes), position(0) { }

    bool read(const UINT32 bits, UINT32 & code)
    {
        code = 0;
        for (UINT32 i = 0; i < bits; i++) {
            const size_t byte = (size_t)(position / 8);
            if (byte >= codes.size())
                return false;
            code |= (codes[byte] >> position % 8 & 1U) << i;
            position++;
        }
        return true;
    }

private:
    const std::vector<UINT8> & codes;
    UINT64 position; // In bits
};

// Every code but the first one also makes a new string: the one before it and its own first value
static bool unpackCodes(const std::vector<UINT8> & packed, const UINT32 valueBits, const size_t count,
                        std::vector<UINT8> & values)
{
    const UINT32 clearCode = 1U << valueBits;
    const UINT32 endCode = clearCode + 1;
    const UINT32 firstString = endCode + 1;
    CodeReader reader(packed);
    std::vector<CodeString> strings;
    CodeString last = { 0, 0 };
    UINT32 codeBits = valueBits + 1;
    while (values.size() < count) {
        UINT32 code = 0;
        if (!reader.read(codeBits, code) || code == endCode)
            return false;
        if (code == clearCode) {
            strings.clear();
            last.size = 0;
            codeBits = valueBits + 1;
            continue;
        }
        if (last.size != 0 && firstString + strings.size() < 1U << MAX_CODE_BITS)
            strings.push_back({ last.start, last.size + 1 });
        last.start = values.size();
        if (code < clearCode)
            values.push_back((UINT8)code);
        else if (code - firstString < strings.size()) {
            // The newest string can end with the first value of this one
            const CodeString string = strings[code - firstString];
            for (size_t i = 0; i < string.size; i++) {
                const UINT8 value = values[string.start + i];
                values.push_back(value);
            }
        }
        else
            return false;
        last.size = values.size() - last.start;
        if (firstString + strings.size() == 1U << codeBits && codeBits < MAX_CODE_BITS)
            codeBits++;
    }
    values.resize(count);
    return true;
}

// Data are cut into blocks with a byte for the size in front of each. One without data is the last
static bool readBlocks(const ByteReader & reader, UINT64 & offset, std::vector<UINT8> & values)
{
    std::vector<UINT8> block;
    UINT8 size = 0;
    do {
        if (!reader.read(offset, size) || !reader.readArray(offset + sizeof(size), size, block))
            return false;
        offset += sizeof(size) + block.size();
        values.insert(values.end(), block.begin(), block.end());
    } while (size != 0);
    return true;
}

// Goes over the extensions in front of the first picture. One of them names the color that is transparent
static bool passExtensions(const ByteReader & reader, UINT64 & offset, int & transparentColor)
{
    UINT8 kind = 0;
    while (reader.read(offset, kind) && kind == GIF_EXTENSION) {
        UINT8 label = 0;
        GIF_GRAPHIC_CONTROL control = { };
        std::vector<UINT8> values;
        offset += sizeof(kind);
        if (!reader.read(offset, label))
            return false;
        offset += sizeof(label);
        const bool isControl = label == GIF_GRAPHIC_CONTROL_LABEL && reader.read(offset, control);
        if (isControl && (control.Flags & GIF_HAS_TRANSPARENT_COLOR) != 0)
            transparentColor = control.TransparentColor;
        if (!readBlocks(reader, offset, values))
            return false;
    }
    offset += sizeof(kind);
    return kind == GIF_PICTURE_START;
}

static bool readPalette(const ByteReader & reader, UINT64 & offset, const UINT8 flags,
                        std::vector<PICTURE_COLOR> & palette)
{
    if ((flags & GIF_HAS_PALETTE) == 0)
        return true;
    const UINT32 count = 2U << (flags & GIF_PALETTE_SIZE);
    if (!reader.readArray(offset, count, palette))
        return false;
    offset += palette.size() * sizeof(PICTURE_COLOR);
    return true;
}

// The rows by the order in which they are stored. An interlaced picture has every eighth first, then those between
static std::vector<UINT32> orderOfRows(const UINT32 height, const bool isInterlaced)
{
    static const UINT32 STARTS[] = { 0, 4, 2, 1 };
    static const UINT32 STEPS[] = { 8, 8, 4, 2 };
    std::vector<UINT32> rows;
    for (UINT32 row = 0; !isInterlaced && row < height; row++)
        rows.push_back(row);
    for (UINT32 pass = 0; isInterlaced && pass < sizeof(STARTS) / sizeof(STARTS[0]); pass++) {
        for (UINT32 row = STARTS[pass]; row < height; row += STEPS[pass])
            rows.push_back(row);
    }
    return rows;
}

// The place of the picture within the whole, and the colors of its pixels
struct GifPicture {
    GIF_PICTURE place;
    std::vector<PICTURE_COLOR> palette;
    int transparentColor;
    std::vector<UINT8> values;
};

static bool drawPicture(const GifPicture & picture, PicturePixels & pixels)
{
    const UINT32 width = picture.place.Width;
    const std::vector<UINT32> rows =
        orderOfRows(picture.place.Height, (picture.place.Flags & GIF_INTERLACED) != 0);
    pixels.colors.resize((size_t)pixels.width * pixels.height * PICTURE_BYTES_PER_PIXEL);
    for (size_t i = 0; i < picture.values.size(); i++) {
        const UINT8 value = picture.values[i];
        if (value == picture.transparentColor)
            continue;
        if (value >= picture.palette.size())
            return false;
        const size_t y = (size_t)picture.place.Top + rows[i / width];
        const size_t x = picture.place.Left + i % width;
        UINT8* const pixel = &pixels.colors[(y * pixels.width + x) * PICTURE_BYTES_PER_PIXEL];
        const PICTURE_COLOR & color = picture.palette[value];
        pixel[0] = color.Red;
        pixel[1] = color.Green;
        pixel[2] = color.Blue;
        pixel[OPACITY_BYTE] = PICTURE_OPAQUE;
    }
    return true;
}

static bool readFirstPicture(const ByteReader & reader, UINT64 offset, const GIF_HEADER & header,
                             GifPicture & picture)
{
    UINT8 valueBits = 0;
    std::vector<UINT8> packed;
    GIF_PICTURE & place = picture.place;
    if (!readPalette(reader, offset, header.Flags, picture.palette)
        || !passExtensions(reader, offset, picture.transparentColor)
        || !reader.read(offset, place))
        return false;
    offset += sizeof(place);
    if (place.Width == 0 || place.Height == 0)
        return false;
    if ((UINT32)place.Left + place.Width > header.Width || (UINT32)place.Top + place.Height > header.Height)
        return false;
    if (!readPalette(reader, offset, place.Flags, picture.palette) || !reader.read(offset, valueBits))
        return false;
    offset += sizeof(valueBits);
    if (valueBits < MIN_VALUE_BITS || valueBits > MAX_VALUE_BITS)
        return false;
    const size_t count = (size_t)place.Width * place.Height;
    return readBlocks(reader, offset, packed) && unpackCodes(packed, valueBits, count, picture.values);
}

USTATUS readGifPixels(const UByteArray & data, PicturePixels & pixels)
{
    const ByteReader reader(data);
    GIF_HEADER header = { };
    GifPicture picture = { };
    picture.transparentColor = NO_COLOR;
    pixels = PicturePixels();
    if (!reader.read(0, header) || header.Signature != GIF_SIGNATURE)
        return U_INVALID_IMAGE;
    if ((UINT64)header.Width * header.Height > PICTURE_MAX_PIXELS)
        return U_OUT_OF_MEMORY;
    if (!readFirstPicture(reader, sizeof(header), header, picture))
        return U_INVALID_IMAGE;
    pixels.width = header.Width;
    pixels.height = header.Height;
    if (drawPicture(picture, pixels))
        return U_SUCCESS;
    pixels = PicturePixels();
    return U_INVALID_IMAGE;
}
