/* pcxreader.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The reader of PCX pictures.
 */

#include "pcxreader.h"

#include "../common/bytereader.h"
#include "../common/formats/misc/pictures.h"

static const UINT8 BITS_PER_COLOR = 8;
static const UINT8 COLOR_PLANES = 3; // Red, green and blue, one after the other in each row

// A byte with the two highest bits set says how often the next one is repeated. Any other stands for itself
static const UINT8 RUN = 0xC0;
static const UINT8 RUN_LENGTH = 0x3F;

static bool unpackRuns(const UByteArray & packed, const size_t size, std::vector<UINT8> & values)
{
    const ByteReader reader(packed);
    UINT64 offset = 0;
    while (values.size() < size) {
        UINT8 value = 0;
        UINT32 count = 1;
        if (!reader.read(offset, value))
            return false;
        offset++;
        if (value >= RUN) {
            count = value & RUN_LENGTH;
            if (!reader.read(offset, value))
                return false;
            offset++;
        }
        values.insert(values.end(), count, value);
    }
    values.resize(size); // The last run can be longer
    return true;
}

// The palette is behind the pixels, at the end of the file
static bool readPalette(const ByteReader & reader, UINT64 & pixelsEnd, PCX_PALETTE & palette)
{
    if (pixelsEnd < sizeof(PCX_HEADER) + sizeof(palette))
        return false;
    pixelsEnd -= sizeof(palette);
    return reader.read(pixelsEnd, palette) && palette.Marker == PCX_PALETTE_MARKER;
}

USTATUS readPcxPixels(const UByteArray & data, PicturePixels & pixels)
{
    const ByteReader reader(data);
    PCX_HEADER header = { };
    PCX_PALETTE palette = { };
    UINT64 pixelsEnd = reader.size();
    pixels = PicturePixels();
    UINT32 signature = 0;
    if (!reader.read(0, header) || !reader.read(0, signature) || (signature & PCX_SIGNATURE_MASK) != PCX_SIGNATURE)
        return U_INVALID_IMAGE;
    const bool hasPalette = header.Planes == 1;
    if (header.BitsPerPixel != BITS_PER_COLOR || (!hasPalette && header.Planes != COLOR_PLANES))
        return U_NOT_IMPLEMENTED;
    if (header.Right < header.Left || header.Bottom < header.Top)
        return U_INVALID_IMAGE;
    const UINT32 width = header.Right - header.Left + 1U;
    const UINT32 height = header.Bottom - header.Top + 1U;
    const size_t bytesPerRow = header.BytesPerRow;
    if (bytesPerRow < width || (hasPalette && !readPalette(reader, pixelsEnd, palette)))
        return U_INVALID_IMAGE;
    if ((UINT64)bytesPerRow * height > PICTURE_MAX_PIXELS)
        return U_OUT_OF_MEMORY;

    std::vector<UINT8> values;
    const UByteArray packed = data.mid(sizeof(header), (int)(pixelsEnd - sizeof(header)));
    if (!unpackRuns(packed, bytesPerRow * header.Planes * height, values))
        return U_INVALID_IMAGE;
    pixels.width = width;
    pixels.height = height;
    pixels.colors.reserve((size_t)width * height * PICTURE_BYTES_PER_PIXEL);
    for (UINT32 y = 0; y < height; y++) {
        const UINT8* const row = &values[y * bytesPerRow * header.Planes];
        for (UINT32 x = 0; x < width; x++) {
            if (hasPalette) {
                const PICTURE_COLOR & color = palette.Colors[row[x]];
                pixels.add(color.Red, color.Green, color.Blue, PICTURE_OPAQUE);
            }
            else
                pixels.add(row[x], row[x + bytesPerRow], row[x + 2 * bytesPerRow], PICTURE_OPAQUE);
        }
    }
    return U_SUCCESS;
}
