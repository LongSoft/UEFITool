/* cbfs_images.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parts of made-up file systems of coreboot, for the tests.
 */

#ifndef CBFS_IMAGES_H
#define CBFS_IMAGES_H

#include <string>
#include <vector>

#include "../../common/basetypes.h"
#include "../../common/formats/coreboot/coreboot_cbfs.h"

// The parts of made-up file systems of coreboot. All their numbers have the highest byte first
std::string number(const UINT32 value);

std::string attribute(const UINT32 tag, const std::string & data);

std::string sha256Of(const std::string & data);

// With the hash of the data
std::string hashAttribute(const std::string & data);

// The name is padded with zeros to 16 bytes, and has none behind it when it fills them
std::string cbfsFile(const UINT32 type, const std::string & name, const std::string & data,
                     const std::string & attributes = std::string());

// Up to the boundary where the next file starts
std::string aligned(std::string data, const char fill = '\xFF');

const size_t HEADERS_HASH_SIZE = sizeof(CBFS_HEADERS_HASH) + 32;

// What a program that starts first holds to check these headers, one behind the other
std::string headersHash(const std::string & headers, const UINT32 algorithm = CBFS_HASH_SHA256);

// The header, name and attributes of a file with so much data
std::string headerOf(const std::string & file, const size_t dataSize);

// An LZMA stream as coreboot has them: literals with a context of so many bits, and a window as large as the data
std::string lzmaStream(const std::string & data, const int literalBits = 1, const bool hasEndMark = false);

// An LZ4 frame with one block that is stored
std::string storedLz4Frame(const std::string & data, const char flags = '\x60');
#define LZ4_FRAME_CHECKSUM_OFFSET 6
// A Zstandard frame
std::string zstdStream(const std::string & data, const bool hasChecksum = false);

// The data of a stage of the old kind, with its header
std::string oldStage(const UINT32 compression, const std::string & data, const UINT32 memorySize);

// An entry in the list that the data of a payload starts with
std::string segment(const UINT32 type, const UINT32 compression, const UINT32 offset, const UINT32 size,
                    const UINT32 memorySize);

struct FlashArea {
    UINT32 offset;
    UINT32 size;
    const char* name;
};

// A flash map with these areas, one of which has to be called FMAP and begin where the map goes
std::string flashMapOf(const std::vector<FlashArea> & areas, const UINT32 flashSize);

#endif // CBFS_IMAGES_H
