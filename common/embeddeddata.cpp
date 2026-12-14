/* embeddeddata.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Finds the ends of option ROMs and pictures, and tells what their items show.
 */

#include "embeddeddata.h"

#include <algorithm>

#include "types.h"
#include "utility.h"

static bool readPciDataStructure(const ByteReader & reader, const UINT32 offset, UINT16 & pcirOffset,
                                 PCI_DATA_STRUCTURE & pcir)
{
    return reader.read((UINT64)offset + PCI_EXPANSION_ROM_PCIR_OFFSET, pcirOffset)
        && reader.read((UINT64)offset + pcirOffset, pcir)
        && pcir.Signature == PCI_DATA_STRUCTURE_SIGNATURE;
}

UString optionRomDeviceInfo(const ByteReader & reader, const UINT32 offset)
{
    UINT16 pcirOffset = 0;
    PCI_DATA_STRUCTURE pcir;
    if (!readPciDataStructure(reader, offset, pcirOffset, pcir))
        return UString();
    return usprintf("PCI data structure offset: %Xh\nVendor ID: %04Xh\nDevice ID: %04Xh\n"
                    "Class code: %02X%02X%02Xh",
                    pcirOffset, pcir.VendorId, pcir.DeviceId, pcir.ClassCode[2], pcir.ClassCode[1],
                    pcir.ClassCode[0]);
}

// The size stands in the ROM twice, and all its bytes sum up to 0
static UINT32 optionRomSize(const UByteArray & data, const UINT32 offset, UINT32 & coveredSize,
                            EMBEDDED_DATA_INFO & item)
{
    const ByteReader reader(data);
    UINT8 blocks = 0;
    UINT16 pcirOffset = 0;
    PCI_DATA_STRUCTURE pcir;
    if (!reader.read((UINT64)offset + sizeof(UINT16), blocks)
        || blocks == 0
        || !readPciDataStructure(reader, offset, pcirOffset, pcir)
        || pcir.ImageLength != blocks)
        return 0;
    const UINT32 size = (UINT32)blocks * PCI_EXPANSION_ROM_BLOCK_SIZE;
    if (!reader.fits(offset, size))
        return 0;
    const UINT8* bytes = reinterpret_cast<const UINT8*>(data.constData()) + offset;
    UINT8 sum = 0;
    for (UINT32 i = 0; i < size; i++)
        sum = (UINT8)(sum + bytes[i]);
    coveredSize = size;
    if (sum != 0)
        return 0;

    item.type = Types::OptionRom;
    item.name = UString(pcir.ClassCode[2] == PCI_BASE_CLASS_DISPLAY ? "Video BIOS" : "Option ROM");
    item.text = usprintf("%04X:%04X", pcir.VendorId, pcir.DeviceId);
    item.info = optionRomDeviceInfo(reader, offset) + UString("\n");
    return size;
}

static void describePicture(const UINT8 subtype, const char* name, const UINT32 width, const UINT32 height,
                            EMBEDDED_DATA_INFO & item)
{
    item.type = Types::Picture;
    item.subtype = subtype;
    item.name = UString(name);
    item.text = usprintf("%u x %u", width, height);
    item.info = UString("Dimensions: ") + item.text + UString("\n");
}

static UINT32 jpegSize(const UByteArray & data, const UINT32 offset, UINT32 & coveredSize,
                       EMBEDDED_DATA_INFO & item)
{
    const UINT8* bytes = reinterpret_cast<const UINT8*>(data.constData()) + offset;
    const UINT32 limit = std::min((UINT32)data.size() - offset, (UINT32)JPEG_MAX_SIZE);
    UINT32 width = 0;
    UINT32 height = 0;
    bool hasScan = false;
    UINT32 at = 2;
    while (at < limit - 1 && bytes[at] == JPEG_MARKER_PREFIX) {
        const UINT8 marker = bytes[at + 1];
        if (marker == JPEG_END) {
            coveredSize = at + 2;
            if (width == 0 || height == 0 || !hasScan)
                return 0;
            describePicture(Subtypes::JpegPicture, "JPEG picture", width, height, item);
            return coveredSize;
        }
        // The other markers have a segment. A start can't come again, and a frame's segment holds its dimensions
        if (marker < JPEG_FIRST_MARKER
            || (marker >= JPEG_FIRST_RESTART && marker <= JPEG_START)
            || marker == JPEG_MARKER_PREFIX
            || limit - at < 4)
            break;
        const UINT32 segmentSize = ((UINT32)bytes[at + 2] << 8) + bytes[at + 3];
        if (segmentSize < (marker <= JPEG_FRAME_MAX ? 7u : 2u) || segmentSize > limit - at - 2)
            break;
        if (marker <= JPEG_FRAME_MAX) {
            height = ((UINT32)bytes[at + 5] << 8) + bytes[at + 6];
            width = ((UINT32)bytes[at + 7] << 8) + bytes[at + 8];
        }
        at += 2 + segmentSize;
        if (marker != JPEG_SCAN)
            continue;
        hasScan = true;
        while (at < limit - 1
               && (bytes[at] != JPEG_MARKER_PREFIX
                   || bytes[at + 1] == 0
                   || (bytes[at + 1] >= JPEG_FIRST_RESTART && bytes[at + 1] <= JPEG_LAST_RESTART)))
            at++;
    }
    coveredSize = std::min(at, limit);
    return 0;
}

// The size stands in the header, and is that of the pixels: every row takes a multiple of 4 bytes
static UINT32 bmpSize(const UByteArray & data, const UINT32 offset, EMBEDDED_DATA_INFO & item)
{
    const ByteReader reader(data);
    BMP_HEADER header;
    if (!reader.read(offset, header)
        || header.Reserved != 0
        || header.InfoSize != 0x28
        || header.Planes != 1
        || header.Compression != 0
        || header.Width <= 0
        || header.Height == 0
        || header.DataOffset < sizeof(header))
        return 0;
    const UINT32 height = header.Height < 0 ? 0U - (UINT32)header.Height : (UINT32)header.Height;
    const UINT64 rowSize = ((UINT64)header.Width * header.BitsPerPixel + 31) / 32 * 4;
    const UINT64 size = header.DataOffset + rowSize * height;
    // Some files have a few bytes more at their end
    if (rowSize == 0
        || size > header.FileSize
        || header.FileSize - size > 3
        || !reader.fits(offset, header.FileSize))
        return 0;
    describePicture(Subtypes::BmpPicture, "BMP picture", (UINT32)header.Width, height, item);
    item.info += usprintf("Bits per pixel: %u\n", header.BitsPerPixel);
    return header.FileSize;
}

UINT32 embeddedDataSize(const UByteArray & data, const UINT32 offset, UINT32 & coveredSize,
                        EMBEDDED_DATA_INFO & item)
{
    coveredSize = 0;
    UINT32 value = 0;
    if (!ByteReader(data).read(offset, value))
        return 0;
    if ((value & 0xFFFF) == PCI_EXPANSION_ROM_SIGNATURE)
        return optionRomSize(data, offset, coveredSize, item);
    if ((value & 0xFFFFFF) == JPEG_SIGNATURE)
        return jpegSize(data, offset, coveredSize, item);
    return (value & 0xFFFF) == BMP_SIGNATURE ? bmpSize(data, offset, item) : 0;
}
