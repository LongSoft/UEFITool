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

// Firmware copies so many bytes at a time, and so may write a few behind those it wants. It gives up when there
// are less between what it has written and the next token
static const UINT64 COPY_STEP = 8;
// It never copies less for a match, however short that is, and overwrites a token that lies there unnoticed
static const UINT64 MIN_COPIED_FOR_MATCH = 2 * COPY_STEP;

namespace {

// The unpacked data, and the memory that they and the frame at its end need when it is unpacked over itself
struct Output {
    std::string bytes;
    UINT32 maxSize;
    UINT64 frameSize;
    UINT64 memorySize;

    bool hasRoomFor(const UINT64 size) const { return size <= maxSize - bytes.size(); }
    // Nothing that is written up to here may reach this place in the frame, which is read next. Only matches bring
    // the two nearer to each other, and a text follows each, so it is enough to look at the start of each text,
    // and at the match in front of it, which can write more than its own bytes
    void keepApart(const UINT64 written, const UINT64 offset)
    {
        memorySize = std::max(memorySize, written + frameSize - offset);
    }
};

} // namespace

static UINT32 rotatedLeft(const UINT32 value, const UINT32 bits)
{
    return value << bits | value >> (32 - bits);
}

// The second byte of the xxHash32 with a seed of 0. For two bytes that hash has only its last steps: each byte is
// mixed in by itself, and then the bits of the sum among each other
UINT8 lz4HeaderChecksum(const LZ4_FRAME_HEADER & header)
{
    static const UINT32 PRIME_1 = 0x9E3779B1;
    static const UINT32 PRIME_2 = 0x85EBCA77;
    static const UINT32 PRIME_3 = 0xC2B2AE3D;
    static const UINT32 PRIME_5 = 0x165667B1;
    static const UINT32 BYTE_ROTATION = 11;
    static const UINT32 FIRST_SHIFT = 15;
    static const UINT32 SECOND_SHIFT = 13;
    static const UINT32 LAST_SHIFT = 16;
    const UINT8 bytes[] = { header.Flags, header.MaxBlockSize };
    UINT32 hash = PRIME_5 + (UINT32)sizeof(bytes);
    for (size_t i = 0; i < sizeof(bytes); i++)
        hash = rotatedLeft(hash + bytes[i] * PRIME_5, BYTE_ROTATION) * PRIME_1;
    hash = (hash ^ hash >> FIRST_SHIFT) * PRIME_2;
    hash = (hash ^ hash >> SECOND_SHIFT) * PRIME_3;
    hash ^= hash >> LAST_SHIFT;
    return (UINT8)(hash >> 8);
}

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
        if (!reader.read(offset, token))
            return false;
        output.keepApart(bytes.size() + COPY_STEP, offset);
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
        output.keepApart(bytes.size() + MIN_COPIED_FOR_MATCH, offset);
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
    const UINT64 frameSize = (UINT64)frame.size();
    Output output = { std::string(), maxSize, frameSize, frameSize };
    if (!unpackFrame(frame, output))
        return false;
    unpacked = UByteArray(output.bytes.data(), (int)output.bytes.size());
    return true;
}

UINT32 lz4MemoryInPlace(const UByteArray & frame)
{
    const UINT64 frameSize = (UINT64)frame.size();
    Output output = { std::string(), INT32_MAX, frameSize, frameSize };
    return unpackFrame(frame, output) ? (UINT32)output.memorySize : 0;
}
