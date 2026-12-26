/* tgareader.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The reader of TGA pictures.
 */

#include "tgareader.h"

#include "../common/bytereader.h"
#include "../common/formats/misc/pictures.h"

static const UINT32 BYTES_WITH_OPACITY = 4; // Blue, green, red and the opacity
static const UINT32 OPACITY_BYTE = 3;

// A byte in front of the pixels of a packet says how many they are, and whether they are all the same
static const UINT8 RUN = 0x80;
static const UINT8 PACKET_LENGTH = 0x7F;

static bool unpackPackets(const ByteReader & reader, UINT64 offset, const UINT32 bytesPerPixel, const size_t size,
                          std::vector<UINT8> & values)
{
    std::vector<UINT8> stored;
    while (values.size() < size) {
        UINT8 packet = 0;
        if (!reader.read(offset, packet))
            return false;
        offset += sizeof(packet);
        const UINT32 count = (packet & PACKET_LENGTH) + 1U;
        const UINT32 storedCount = (packet & RUN) != 0 ? 1 : count;
        if (!reader.readArray(offset, (UINT64)storedCount * bytesPerPixel, stored))
            return false;
        offset += stored.size();
        for (UINT32 i = 0; i < count; i += storedCount)
            values.insert(values.end(), stored.begin(), stored.end());
    }
    values.resize(size); // The last packet can be longer
    return true;
}

// Some pictures have an opacity that their header doesn't tell of, and others tell of one that is 0 everywhere
static bool hasOpacity(const std::vector<UINT8> & values, const UINT32 bytesPerPixel)
{
    if (bytesPerPixel != BYTES_WITH_OPACITY)
        return false;
    for (size_t i = OPACITY_BYTE; i < values.size(); i += bytesPerPixel) {
        if (values[i] != 0)
            return true;
    }
    return false;
}

// One of the three colors in 16 bits, of which each has 5
static UINT8 colorOf(const UINT32 value, const UINT32 shift)
{
    static const UINT32 BRIGHTEST = 0x1F;
    return (UINT8)((value >> shift & BRIGHTEST) * PICTURE_OPAQUE / BRIGHTEST);
}

static void addPixel(const UINT8* const value, const UINT32 bytesPerPixel, const bool isOpaque,
                     PicturePixels & pixels)
{
    static const UINT32 GREEN_SHIFT = 5;
    static const UINT32 RED_SHIFT = 10;
    if (bytesPerPixel == sizeof(UINT16)) {
        const UINT32 colors = value[0] | (UINT32)value[1] << 8;
        pixels.add(colorOf(colors, RED_SHIFT), colorOf(colors, GREEN_SHIFT), colorOf(colors, 0), PICTURE_OPAQUE);
        return;
    }
    const UINT8 opacity = isOpaque ? PICTURE_OPAQUE : value[OPACITY_BYTE];
    pixels.add(value[2], value[1], value[0], opacity);
}

USTATUS readTgaPixels(const UByteArray & data, PicturePixels & pixels)
{
    const ByteReader reader(data);
    TGA_HEADER header = { };
    pixels = PicturePixels();
    if (!reader.read(0, header))
        return U_INVALID_IMAGE;
    const bool isPacked = header.ImageType == TGA_PACKED_COLORS;
    const UINT32 bytesPerPixel = header.BitsPerPixel / 8U;
    if (!isPacked && header.ImageType != TGA_COLORS)
        return U_NOT_IMPLEMENTED;
    if (header.BitsPerPixel % 8 != 0 || bytesPerPixel < sizeof(UINT16) || bytesPerPixel > BYTES_WITH_OPACITY)
        return U_NOT_IMPLEMENTED;
    if (header.ColorMapType != 0 || (header.Flags & TGA_RIGHT_TO_LEFT) != 0)
        return U_NOT_IMPLEMENTED;
    const UINT32 width = header.Width;
    const UINT32 height = header.Height;
    if (width == 0 || height == 0)
        return U_INVALID_IMAGE;
    if ((UINT64)width * height > PICTURE_MAX_PIXELS)
        return U_OUT_OF_MEMORY;

    std::vector<UINT8> values;
    const UINT64 offset = sizeof(header) + header.IdSize;
    const size_t bytesPerRow = (size_t)width * bytesPerPixel;
    const size_t size = bytesPerRow * height;
    bool isComplete = false;
    if (isPacked)
        isComplete = unpackPackets(reader, offset, bytesPerPixel, size, values);
    else
        isComplete = reader.readArray(offset, size, values);
    if (!isComplete)
        return U_INVALID_IMAGE;
    const bool isOpaque = !hasOpacity(values, bytesPerPixel);
    pixels.width = width;
    pixels.height = height;
    pixels.colors.reserve((size_t)width * height * PICTURE_BYTES_PER_PIXEL);
    for (UINT32 y = 0; y < height; y++) {
        const UINT32 row = (header.Flags & TGA_TOP_TO_BOTTOM) != 0 ? y : height - 1 - y;
        for (UINT32 x = 0; x < width; x++)
            addPixel(&values[row * bytesPerRow + (size_t)x * bytesPerPixel], bytesPerPixel, isOpaque, pixels);
    }
    return U_SUCCESS;
}
