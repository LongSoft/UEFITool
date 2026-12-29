/* cbfs_images.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parts of made-up file systems of coreboot, for the tests.
 */

#include "cbfs_images.h"

#include <algorithm>
#include <cstddef>
#include <cstdlib>
#include <vector>

#include "../../common/compression/lz4.h"
#include "../../common/compression/zstandard_pack.h"
#include "../../common/crypto/sha2.h"
#include "../../common/formats/coreboot/coreboot_flash_map.h"
#include "../../common/third-party/LZMA/SDK/C/LzmaEnc.h"
#include "image_helpers.h"
#include "unit_tests.h"

std::string number(const UINT32 value)
{
    std::string bytes(sizeof(value), '\0');
    put(bytes, 0, value, sizeof(value));
    std::reverse(bytes.begin(), bytes.end());
    return bytes;
}

std::string attribute(const UINT32 tag, const std::string & data)
{
    return number(tag) + number((UINT32)(sizeof(CBFS_ATTRIBUTE) + data.size())) + data;
}

std::string sha256Of(const std::string & data)
{
    std::string hash(32, '\0');
    sha256(data.data(), (unsigned long)data.size(), &hash[0]);
    return hash;
}

std::string hashAttribute(const std::string & data)
{
    return attribute(CBFS_ATTRIBUTE_HASH, number(CBFS_HASH_SHA256) + sha256Of(data));
}

std::string cbfsFile(const UINT32 type, const std::string & name, const std::string & data,
                     const std::string & attributes)
{
    std::string paddedName = name;
    paddedName.resize(16, '\0');
    const UINT32 nameEnd = (UINT32)(sizeof(CBFS_FILE_HEADER) + paddedName.size());
    const UINT32 attributesOffset = attributes.empty() ? 0 : nameEnd;
    return "LARCHIVE"
        + number((UINT32)data.size())
        + number(type)
        + number(attributesOffset)
        + number(nameEnd + (UINT32)attributes.size())
        + paddedName
        + attributes
        + data;
}

std::string aligned(std::string data, const char fill)
{
    data.resize((data.size() + CBFS_FILE_ALIGNMENT - 1) / CBFS_FILE_ALIGNMENT * CBFS_FILE_ALIGNMENT, fill);
    return data;
}

std::string headersHash(const std::string & headers, const UINT32 algorithm)
{
    return std::string(CBFS_HEADERS_HASH_SIGNATURE) + number(algorithm) + sha256Of(headers);
}

std::string headerOf(const std::string & file, const size_t dataSize)
{
    return file.substr(0, file.size() - dataSize);
}

static void* allocate(ISzAllocPtr, size_t size)
{
    return malloc(size);
}

static void release(ISzAllocPtr, void* bytes)
{
    free(bytes);
}

std::string lzmaStream(const std::string & data, const int literalBits, const bool hasEndMark)
{
    static const size_t SETTINGS_SIZE = 5;
    static const size_t HEADER_SIZE = SETTINGS_SIZE + sizeof(UINT64);
    static const int MOST_FAST_BYTES = 273;
    CLzmaEncProps settings;
    LzmaEncProps_Init(&settings);
    settings.dictSize = (UInt32)data.size();
    settings.lc = literalBits;
    settings.lp = 0;
    settings.pb = 0;
    settings.fb = MOST_FAST_BYTES;
    const ISzAlloc allocator = { &allocate, &release };
    std::vector<Byte> stream(HEADER_SIZE + 2 * data.size() + 0x100);
    SizeT size = stream.size() - HEADER_SIZE;
    SizeT settingsSize = SETTINGS_SIZE;
    const int writeEndMark = hasEndMark ? 1 : 0;
    REQUIRE(LzmaEncode(&stream[HEADER_SIZE], &size, reinterpret_cast<const Byte*>(data.data()), data.size(),
                       &settings, &stream[0], &settingsSize, writeEndMark, NULL, &allocator, &allocator)
            == SZ_OK);
    std::string bytes(stream.begin(), stream.begin() + (std::ptrdiff_t)(HEADER_SIZE + size));
    put(bytes, SETTINGS_SIZE, data.size(), sizeof(UINT64));
    return bytes;
}

std::string zstdStream(const std::string & data, const bool hasChecksum)
{
    const UByteArray stream = zstdCompress(toBytes(data), hasChecksum);
    return std::string(stream.constData(), (size_t)stream.size());
}

std::string storedLz4Frame(const std::string & data, const char flags)
{
    static const std::string signature("\x04\x22\x4D\x18", 4);
    static const char DEPENDENT_BLOCKS = '\x40';
    std::string sizeAndChecksum("\x40\x82", 2);
    if (flags == DEPENDENT_BLOCKS)
        sizeAndChecksum[1] = '\xC0';
    std::string blockSize(sizeof(UINT32), '\0');
    put(blockSize, 0, data.size() | LZ4_BLOCK_STORED, sizeof(UINT32));
    return signature + flags + sizeAndChecksum + blockSize + data + std::string(sizeof(UINT32), '\0');
}

std::string oldStage(const UINT32 compression, const std::string & data, const UINT32 memorySize)
{
    std::string header(sizeof(CBFS_OLD_STAGE_HEADER), '\0');
    put(header, offsetof(CBFS_OLD_STAGE_HEADER, Compression), compression, sizeof(UINT32));
    put(header, offsetof(CBFS_OLD_STAGE_HEADER, DataSize), data.size(), sizeof(UINT32));
    put(header, offsetof(CBFS_OLD_STAGE_HEADER, MemorySize), memorySize, sizeof(UINT32));
    return header + data;
}

std::string segment(const UINT32 type, const UINT32 compression, const UINT32 offset, const UINT32 size,
                    const UINT32 memorySize)
{
    return number(type)
        + number(compression)
        + number(offset)
        + number(0) // The load address
        + number(0x100000)
        + number(size)
        + number(memorySize);
}

std::string flashMapOf(const std::vector<FlashArea> & areas, const UINT32 flashSize)
{
    const std::string flashName = "FLASH";
    std::string map(sizeof(COREBOOT_FLASH_MAP_HEADER), '\0');
    map.replace(0, 8, "__FMAP__");
    map[offsetof(COREBOOT_FLASH_MAP_HEADER, MajorVersion)] = COREBOOT_FLASH_MAP_VERSION;
    put(map, offsetof(COREBOOT_FLASH_MAP_HEADER, FlashSize), flashSize, sizeof(UINT32));
    map.replace(offsetof(COREBOOT_FLASH_MAP_HEADER, Name), flashName.size(), flashName);
    put(map, offsetof(COREBOOT_FLASH_MAP_HEADER, AreaCount), areas.size(), sizeof(UINT16));
    for (size_t i = 0; i < areas.size(); i++) {
        const std::string name = areas[i].name;
        std::string area(sizeof(COREBOOT_FLASH_MAP_AREA), '\0');
        put(area, offsetof(COREBOOT_FLASH_MAP_AREA, Offset), areas[i].offset, sizeof(UINT32));
        put(area, offsetof(COREBOOT_FLASH_MAP_AREA, Size), areas[i].size, sizeof(UINT32));
        area.replace(offsetof(COREBOOT_FLASH_MAP_AREA, Name), name.size(), name);
        map += area;
    }
    return map;
}
