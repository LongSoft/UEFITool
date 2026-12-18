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

#include <string>

#include "../bytereader.h"

#define LZ4_LENGTH_MASK 0x0F // Of the token: the upper half is the length of the text, the lower one of the match
#define LZ4_LENGTH_GOES_ON 0x0F
#define LZ4_BYTE_GOES_ON   0xFF
#define LZ4_MIN_MATCH      4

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
static bool unpackBlock(const UByteArray & frame, UINT64 offset, const UINT64 end, const UINT32 maxSize,
                        std::string & output)
{
    const ByteReader reader(frame);
    while (offset < end) {
        UINT8 token = 0;
        if (!reader.read(offset, token))
            return false;
        offset++;
        UINT64 textSize = token >> 4;
        if (!readLength(reader, end, offset, textSize))
            return false;
        if (textSize > end - offset || textSize > maxSize - output.size())
            return false;
        output.append(frame.constData() + offset, (size_t)textSize);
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
        if (distance == 0 || distance > output.size() || matchSize > maxSize - output.size())
            return false;
        // The match can reach into what it adds itself
        for (UINT64 i = 0; i < matchSize; i++)
            output += output[output.size() - distance];
    }
    return false;
}

bool lz4Decompress(const UByteArray & frame, const UINT32 maxSize, UByteArray & unpacked)
{
    const ByteReader reader(frame);
    LZ4_FRAME_HEADER header;
    if (maxSize > INT32_MAX || !reader.read(0, header) || header.Signature != LZ4_FRAME_SIGNATURE)
        return false;
    if (header.Flags != LZ4_FRAME_FLAGS && header.Flags != LZ4_FRAME_FLAGS_INDEPENDENT_BLOCKS)
        return false;

    std::string output;
    UINT64 offset = sizeof(header);
    UINT32 sizeField = 0;
    while (reader.read(offset, sizeField)) {
        offset += sizeof(sizeField);
        if (sizeField == 0) {
            unpacked = UByteArray(output.data(), (int)output.size());
            return true;
        }
        const UINT32 size = sizeField & ~LZ4_BLOCK_STORED;
        if (!reader.fits(offset, size))
            return false;
        const bool stored = (sizeField & LZ4_BLOCK_STORED) != 0;
        if (stored && size > maxSize - output.size())
            return false;
        if (stored)
            output.append(frame.constData() + offset, size);
        else if (!unpackBlock(frame, offset, offset + size, maxSize, output))
            return false;
        offset += size;
    }
    return false;
}
