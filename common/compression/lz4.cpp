/* lz4.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The unpacking of LZ4 frames.
 */

#include "lz4.h"

#include <algorithm>
#include <string>

#include "../bytereader.h"

// Firmware copies so many bytes at a time, and so may write a few behind those it wants
static const UINT64 COPY_STEP = 8;

namespace {

// The unpacked data, and where the frame would lie in the memory they go to
struct Output {
    std::string bytes;
    UINT32 maxSize;
    UINT64 framePlace;

    bool hasRoomFor(const UINT64 size) const { return size <= maxSize - bytes.size(); }
    // Whether so much of the frame is still to be read that the next copies don't reach it. Only matches bring the
    // two nearer to each other, and a text comes behind each of them, so the start of each text is all to look at
    bool isInFrontOf(const UINT64 offset) const { return bytes.size() + COPY_STEP <= framePlace + offset; }
};

} // namespace

// Far behind all data
static const UINT64 MEMORY_OF_ITS_OWN = UINT32_MAX;

// A length of 15 goes on in the bytes that follow, up to the first one that isn't FFh
static bool readLength(const ByteReader & reader, const UINT64 end, UINT64 & offset, UINT64 & length)
{
    if (length != LZ4_LENGTH_GOES_ON)
        return true;
    UINT8 more = LZ4_BYTE_GOES_ON;
    while (more == LZ4_BYTE_GOES_ON) {
        if (offset >= end || !reader.read(offset, more))
            return false;
        length += more;
        offset++;
    }
    return true;
}

// A block is a row of texts with a match behind each of them, except for the last one
static bool unpackBlock(const UByteArray & frame, UINT64 offset, const UINT64 end, Output & output)
{
    const ByteReader reader(frame);
    std::string & bytes = output.bytes;
    while (offset < end) {
        UINT8 token = 0;
        if (!output.isInFrontOf(offset) || !reader.read(offset, token))
            return false;
        offset++;
        UINT64 textSize = token >> 4;
        if (!readLength(reader, end, offset, textSize))
            return false;
        if (textSize > end - offset || !output.hasRoomFor(textSize))
            return false;
        bytes.append(frame.constData() + offset, (size_t)textSize);
        offset += textSize;
        if (offset == end)
            return true;

        // A match that reaches behind the block has no text behind it, and the loop ends with a failure
        UINT16 distance = 0;
        if (!reader.read(offset, distance))
            return false;
        offset += sizeof(distance);
        UINT64 matchSize = token & LZ4_LENGTH_MASK;
        if (!readLength(reader, end, offset, matchSize))
            return false;
        matchSize += LZ4_MIN_MATCH;
        if (distance == 0 || distance > bytes.size() || !output.hasRoomFor(matchSize))
            return false;
        // The match can reach into what it adds itself
        for (UINT64 i = 0; i < matchSize; i++)
            bytes += bytes[bytes.size() - distance];
    }
    return false;
}

static bool unpackFrame(const UByteArray & frame, Output & output)
{
    const ByteReader reader(frame);
    LZ4_FRAME_HEADER header;
    if (output.maxSize > INT32_MAX || !reader.read(0, header) || header.Signature != LZ4_FRAME_SIGNATURE)
        return false;
    if (header.Flags != LZ4_FRAME_FLAGS && header.Flags != LZ4_FRAME_FLAGS_INDEPENDENT_BLOCKS)
        return false;

    UINT64 offset = sizeof(header);
    UINT32 sizeField = 0;
    while (reader.read(offset, sizeField)) {
        offset += sizeof(sizeField);
        if (sizeField == 0)
            return true;
        const UINT32 size = sizeField & ~LZ4_BLOCK_STORED;
        if (!reader.fits(offset, size))
            return false;
        const bool stored = (sizeField & LZ4_BLOCK_STORED) != 0;
        if (stored && !output.hasRoomFor(size))
            return false;
        if (stored)
            output.bytes.append(frame.constData() + offset, size);
        else if (!unpackBlock(frame, offset, offset + size, output))
            return false;
        offset += size;
    }
    return false;
}

bool lz4Decompress(const UByteArray & frame, const UINT32 maxSize, UByteArray & unpacked)
{
    Output output = { std::string(), maxSize, MEMORY_OF_ITS_OWN };
    if (!unpackFrame(frame, output))
        return false;
    unpacked = UByteArray(output.bytes.data(), (int)output.bytes.size());
    return true;
}

bool lz4UnpacksInPlace(const UByteArray & frame, const UINT32 memorySize)
{
    if ((UINT32)frame.size() > memorySize)
        return false;
    const UINT32 maxSize = std::min(memorySize, (UINT32)INT32_MAX);
    Output output = { std::string(), maxSize, memorySize - (UINT32)frame.size() };
    return unpackFrame(frame, output);
}
