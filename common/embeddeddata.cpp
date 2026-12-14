/* embeddeddata.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Finds the ends of option ROMs, video BIOS tables and pictures, and tells what their items show.
 */

#include "embeddeddata.h"

#include <algorithm>
#include <cstring>
#include <string>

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

// The printable text at the start of the data, without spaces around it
static UString textAtStart(const std::string & data)
{
    size_t size = 0;
    while (size < data.size() && data[size] >= ' ' && data[size] <= '~')
        size++;
    const std::string text = data.substr(0, size);
    const size_t first = text.find_first_not_of(' ');
    if (first == std::string::npos)
        return UString();
    return UString(text.substr(first, text.find_last_not_of(' ') - first + 1).c_str());
}

static UINT32 videoBiosTableSize(const UByteArray & data, const UINT32 offset, EMBEDDED_DATA_INFO & item)
{
    const ByteReader reader(data);
    VIDEO_BIOS_TABLE_BLOCK_HEADER blockHeader;
    const bool block = reader.read(offset, blockHeader)
        && blockHeader.Signature == VIDEO_BIOS_TABLE_BLOCK_SIGNATURE
        && strncmp(blockHeader.Name, VIDEO_BIOS_TABLE_BLOCK_NAME, sizeof(blockHeader.Name)) == 0;
    const UINT32 tableOffset = block ? (UINT32)sizeof(blockHeader) : 0;
    const UINT64 start = (UINT64)offset + tableOffset;
    VIDEO_BIOS_TABLE_HEADER header;
    VIDEO_BIOS_TABLE_DATA tableData;
    if (!reader.read(start, header)
        || header.Signature != VIDEO_BIOS_TABLE_SIGNATURE
        || header.DataOffset < sizeof(header)
        || !reader.read(start + header.DataOffset, tableData)
        || memcmp(tableData.Signature, VIDEO_BIOS_TABLE_DATA_SIGNATURE, sizeof(tableData.Signature)) != 0
        || (UINT64)header.DataOffset + tableData.Size > header.TableSize)
        return 0;
    const UINT32 size = block ? VIDEO_BIOS_TABLE_BLOCK_SIZE : header.TableSize;
    if (tableOffset + header.TableSize > size || !reader.fits(offset, size))
        return 0;
    const UString platform = textAtStart(std::string(header.Platform, sizeof(header.Platform)));
    if (platform.isEmpty())
        return 0;

    item.type = Types::VideoBiosTable;
    item.headerSize = tableOffset + header.DataOffset;
    item.name = UString("Video BIOS table");
    item.text = platform;
    item.info = UString("Platform: ")
        + platform
        + usprintf("\nVersion: %u.%02u\nData version: %u\n", header.Version / 100, header.Version % 100,
                   tableData.Version);
    const std::string table(data.constData() + start, header.TableSize);
    const std::string label = VIDEO_BIOS_TABLE_BUILD;
    const size_t build = table.find(label);
    if (build != std::string::npos && build + label.size() < table.size())
        item.info += UString("Build: ") + textAtStart(table.substr(build + label.size() + 1)) + UString("\n");
    const UINT8 sum = calculateSum8(reinterpret_cast<const UINT8*>(data.constData()) + offset, size);
    item.info += usprintf("Checksum: %02Xh", header.Checksum)
        + (sum == 0 ? UString(", valid\n")
                    : usprintf(", invalid, should be %02Xh\n", (UINT8)(header.Checksum - sum)));
    return size;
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

    // The table in a video BIOS is a part of it, so it is no item of its own, and the info shows its place
    const UByteArray rom = data.mid(offset, size);
    const UByteArray signature("$VBT");
    EMBEDDED_DATA_INFO table;
    for (int found = rom.indexOf(signature); found >= 0; found = rom.indexOf(signature, found + 1)) {
        if (videoBiosTableSize(rom, (UINT32)found, table) != 0) {
            item.info += UString("Video BIOS table: ") + table.text + usprintf(", at offset %Xh\n", found);
            break;
        }
    }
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
    if (value == VIDEO_BIOS_TABLE_SIGNATURE || value == VIDEO_BIOS_TABLE_BLOCK_SIGNATURE)
        return videoBiosTableSize(data, offset, item);
    return (value & 0xFFFF) == BMP_SIGNATURE ? bmpSize(data, offset, item) : 0;
}
