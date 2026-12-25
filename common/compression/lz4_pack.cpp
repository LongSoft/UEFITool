/* lz4_pack.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The packing of data into LZ4 frames.
 */

#include "lz4_pack.h"

#include <algorithm>
#include <string>
#include <vector>

#include "lz4.h"
#include "match_search.h"

static const UINT32 LARGEST_BLOCK = 0x400000;
static const UINT32 TOKEN_SIZE = 1;
static const UINT32 TEXT_SHIFT = 4; // Of its length in the token
// Unpackers copy 8 bytes at a time and rely on both: so many bytes at the end of a block are text, and no match
// begins in so many of them
static const size_t LAST_TEXT = 5;
static const size_t LAST_MATCH = 12;

static const MatchSearchSettings searchSettings = {
    1024,   // Longer matches are followed up to their end
    0xFFFF, // As a distance has two bytes
    LZ4_MIN_MATCH,
    512,
};

// How much shorter than the longest one the matches are that are tried at each place. A match that is shorter by
// this step has a byte less in its length, so even shorter ones gain next to nothing. Those without any more bytes
// for their length are tried, too
static const UINT32 SHORTER_MATCHES = 300;
static const UINT32 SHORT_MATCH = LZ4_MIN_MATCH + LZ4_LENGTH_GOES_ON - 1;

// How many bytes a length needs outside of the token
static UINT32 moreBytes(const UINT32 length)
{
    return length < LZ4_LENGTH_GOES_ON ? 0 : 1 + (length - LZ4_LENGTH_GOES_ON) / LZ4_BYTE_GOES_ON;
}

static void addMoreBytes(std::string & packed, const UINT32 length)
{
    if (length < LZ4_LENGTH_GOES_ON)
        return;
    const UINT32 rest = length - LZ4_LENGTH_GOES_ON;
    packed.append(rest / LZ4_BYTE_GOES_ON, (char)LZ4_BYTE_GOES_ON);
    packed += (char)(rest % LZ4_BYTE_GOES_ON);
}

namespace {

// Finds the cheapest way through a block, from its end to its start
class BlockPacker {
public:
    explicit BlockPacker(const UByteArray & block);
    // Without enough memory for the search there is nothing
    bool pack(std::string & packed);

private:
    // What begins at a place of the block
    struct Place {
        UINT32 longestMatch;
        UINT16 distance;
        UINT32 match;     // The length of the cheapest one, 0 if there is none
        UINT32 matchCost; // In bytes, with all behind it, but without the token in front of it
        UINT32 textCost;  // The same for a text, with its token
        UINT32 textEnd;   // Where the next match begins, or the end of the block
    };

    const UByteArray & data;
    const UINT32 size;
    std::vector<Place> places; // With one for the end

    bool findMatches();
    void followLongMatches();
    void chooseMatch(const UINT32 start);
    void tryMatch(const UINT32 start, const UINT32 length);
    void chooseText(const UINT32 start);
    void tryText(const UINT32 start, const UINT32 end);
};

} // namespace

BlockPacker::BlockPacker(const UByteArray & block) : data(block), size((UINT32)block.size()), places(size + 1) { }

bool BlockPacker::findMatches()
{
    MatchSearch search(data, searchSettings);
    if (!search.isReady())
        return false;
    for (UINT32 i = 0; i < size; i++) {
        const UInt32* end = NULL;
        const UInt32* const pairs = search.next(end);
        if (pairs == end)
            continue;
        places[i].longestMatch = end[-2];
        places[i].distance = (UINT16)(end[-1] + 1);
    }
    return true;
}

void BlockPacker::followLongMatches()
{
    const char* const bytes = data.constData();
    for (UINT32 i = size; i > 0; i--) {
        const UINT32 start = i - 1;
        Place & place = places[start];
        if (place.longestMatch < searchSettings.longestMatch)
            continue;
        const Place & next = places[i];
        if (next.longestMatch >= searchSettings.longestMatch && next.distance == place.distance) {
            place.longestMatch = next.longestMatch + 1;
            continue;
        }
        UINT32 end = start + place.longestMatch;
        while (end < size && bytes[end] == bytes[end - place.distance])
            end++;
        place.longestMatch = end - start;
    }
}

void BlockPacker::tryMatch(const UINT32 start, const UINT32 length)
{
    Place & place = places[start];
    const UINT32 cost =
        (UINT32)sizeof(place.distance) + moreBytes(length - LZ4_MIN_MATCH) + places[start + length].textCost;
    if (place.match != 0 && cost >= place.matchCost)
        return;
    place.match = length;
    place.matchCost = cost;
}

void BlockPacker::chooseMatch(const UINT32 start)
{
    if (size - start < LAST_MATCH)
        return;
    const UINT32 longest = std::min(places[start].longestMatch, size - start - (UINT32)LAST_TEXT);
    const UINT32 shortest = longest > SHORTER_MATCHES ? longest - SHORTER_MATCHES : 0;
    for (UINT32 length = longest; length > shortest && length >= LZ4_MIN_MATCH; length--)
        tryMatch(start, length);
    for (UINT32 length = std::min(shortest, SHORT_MATCH); length >= LZ4_MIN_MATCH; length--)
        tryMatch(start, length);
}

void BlockPacker::tryText(const UINT32 start, const UINT32 end)
{
    Place & place = places[start];
    const UINT32 length = end - start;
    UINT32 cost = TOKEN_SIZE + moreBytes(length) + length;
    if (end < size)
        cost += places[end].matchCost;
    if (cost > place.textCost)
        return;
    place.textCost = cost;
    place.textEnd = end;
}

void BlockPacker::chooseText(const UINT32 start)
{
    places[start].textCost = UINT32_MAX;
    tryText(start, size);
    if (start < size)
        tryText(start, places[start + 1].textEnd);
    if (places[start].match != 0)
        tryText(start, start);
}

bool BlockPacker::pack(std::string & packed)
{
    if (!findMatches())
        return false;
    followLongMatches();
    for (UINT32 i = size + 1; i > 0; i--) {
        chooseMatch(i - 1);
        chooseText(i - 1);
    }

    packed.clear();
    packed.reserve(places[0].textCost);
    UINT32 start = 0;
    for (;;) {
        const UINT32 end = places[start].textEnd;
        const UINT32 text = end - start;
        const Place & place = places[end];
        const UINT32 match = end < size ? place.match - LZ4_MIN_MATCH : 0;
        const UINT32 textInToken = std::min(text, (UINT32)LZ4_LENGTH_GOES_ON);
        const UINT32 matchInToken = std::min(match, (UINT32)LZ4_LENGTH_GOES_ON);
        packed += (char)(textInToken << TEXT_SHIFT | matchInToken);
        addMoreBytes(packed, text);
        packed.append(data.constData() + start, text);
        if (end == size)
            return true;
        const LE_UINT16 distance(place.distance);
        packed.append(reinterpret_cast<const char*>(&distance), sizeof(distance));
        addMoreBytes(packed, match);
        start = end + place.match;
    }
}

static LZ4_FRAME_HEADER headerFor(const UINT32 dataSize)
{
    static const struct {
        UINT32 size;
        UINT8 code;
        UINT8 checksum; // With our flags
    } blockSizes[] = {
        { 0x10000, 0x40, 0x82 },
        { 0x40000, 0x50, 0xFB },
        { 0x100000, 0x60, 0x51 },
        { LARGEST_BLOCK, 0x70, 0x73 },
    };
    size_t i = 0;
    while (blockSizes[i].size < std::min(dataSize, LARGEST_BLOCK))
        i++;
    LZ4_FRAME_HEADER header;
    header.Signature = LZ4_FRAME_SIGNATURE;
    header.Flags = LZ4_FRAME_FLAGS_INDEPENDENT_BLOCKS;
    header.MaxBlockSize = blockSizes[i].code;
    header.Checksum = blockSizes[i].checksum;
    return header;
}

static void addBlock(std::string & frame, const UINT32 sizeField, const char* const bytes, const size_t size)
{
    const LE_UINT32 field(sizeField);
    frame.append(reinterpret_cast<const char*>(&field), sizeof(field));
    frame.append(bytes, size);
}

UByteArray lz4Compress(const UByteArray & data)
{
    if (data.isEmpty())
        return UByteArray();
    const LZ4_FRAME_HEADER header = headerFor((UINT32)data.size());
    std::string frame(reinterpret_cast<const char*>(&header), sizeof(header));
    for (int offset = 0; offset < data.size(); offset += (int)LARGEST_BLOCK) {
        const UByteArray block = data.mid(offset, (int)LARGEST_BLOCK);
        std::string packed;
        if (!BlockPacker(block).pack(packed))
            return UByteArray();
        if (packed.size() < (size_t)block.size())
            addBlock(frame, (UINT32)packed.size(), packed.data(), packed.size());
        else
            addBlock(frame, (UINT32)block.size() | LZ4_BLOCK_STORED, block.constData(), (size_t)block.size());
    }
    addBlock(frame, 0, "", 0);
    return UByteArray(frame.data(), (int)frame.size());
}
