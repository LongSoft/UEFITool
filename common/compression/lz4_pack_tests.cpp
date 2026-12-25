/* lz4_pack_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Tests of the packing of data into LZ4 frames.
 */

#include <algorithm>
#include <random>
#include <string>
#include <vector>

#include "../../tests/unit/unit_tests.h"
#include "../bytereader.h"
#include "../ubytearray.h"
#include "lz4.h"
#include "lz4_pack.h"

namespace {

TEST_SUITE_BEGIN("lz4_pack");

static const size_t KB = 0x400;
static const size_t LARGEST_BLOCK = 4 * KB * KB;
static const size_t BLOCK_SIZE_FIELD = 4;
static const size_t LAST_TEXT = 5;   // What unpackers rely on at the end of a block
static const size_t LAST_MATCH = 12; // The last place for the start of a match, counted from the end

static UByteArray bytesOf(const std::string & data)
{
    return UByteArray(data.data(), (int)data.size());
}

static std::string noiseOf(const size_t size, const UINT32 seed = 7)
{
    std::mt19937 random(seed);
    std::string data;
    for (size_t i = 0; i < size; i++)
        data += (char)(random() & 0xFF);
    return data;
}

// Short repetitions between bytes of which a few are much more frequent than the others, as in code
static std::string codeLike(const size_t size)
{
    std::mt19937 random(1);
    std::string data = noiseOf(64);
    while (data.size() < size) {
        const size_t from = random() % (data.size() - 16);
        if (random() % 3 != 0)
            data += data.substr(from, 2 + random() % 14);
        else
            data += (char)(random() % 16);
    }
    return data.substr(0, size);
}

// A text, and the match behind it. The last text of a block has none
struct Sequence {
    size_t text;
    size_t distance;
    size_t match;
};

struct Block {
    bool isStored;
    std::string packed;
    std::vector<Sequence> sequences;
    size_t dataSize;
};

// A length whose first part says that it goes on, and the bytes that it goes on in
static size_t lengthFrom(const std::string & packed, const size_t firstPart, size_t & offset)
{
    size_t length = firstPart;
    UINT8 more = firstPart == 15 ? 0xFF : 0;
    while (more == 0xFF) {
        REQUIRE(offset < packed.size());
        more = (UINT8)packed[offset];
        offset++;
        length += more;
    }
    return length;
}

// Reads a block by the rules of the format alone, to see how it was made
static Block blockOf(const std::string & packed, const bool isStored)
{
    Block block = { isStored, packed, std::vector<Sequence>(), 0 };
    if (isStored) {
        block.dataSize = packed.size();
        return block;
    }
    size_t offset = 0;
    while (offset < packed.size()) {
        const UINT8 token = (UINT8)packed[offset];
        offset++;
        Sequence sequence = { lengthFrom(packed, token >> 4, offset), 0, 0 };
        offset += sequence.text;
        REQUIRE(offset <= packed.size());
        if (offset < packed.size()) {
            sequence.distance = (UINT8)packed[offset];
            offset++;
            REQUIRE(offset < packed.size());
            sequence.distance += (size_t)(UINT8)packed[offset] << 8;
            offset++;
            sequence.match = lengthFrom(packed, token & 15, offset) + 4;
        }
        block.sequences.push_back(sequence);
        block.dataSize += sequence.text + sequence.match;
    }
    return block;
}

static std::vector<Block> blocksOf(const UByteArray & frame)
{
    std::vector<Block> blocks;
    const ByteReader reader(frame);
    UINT64 offset = sizeof(LZ4_FRAME_HEADER);
    LE_UINT32 field = { };
    REQUIRE(reader.read(offset, field));
    while (field != 0) {
        const UINT32 size = field & ~LZ4_BLOCK_STORED;
        offset += BLOCK_SIZE_FIELD;
        REQUIRE(reader.fits(offset, size));
        const std::string packed(frame.constData() + offset, size);
        blocks.push_back(blockOf(packed, (field & LZ4_BLOCK_STORED) != 0));
        offset += size;
        REQUIRE(reader.read(offset, field));
    }
    CHECK(offset + BLOCK_SIZE_FIELD == (UINT64)frame.size());
    return blocks;
}

// The frame of the data, after a check that it gives them back and keeps the rules for the end of a block
static UByteArray checkedFrame(const std::string & data)
{
    const UByteArray original = bytesOf(data);
    const UByteArray frame = lz4Compress(original);
    UByteArray unpacked;
    REQUIRE(lz4Decompress(frame, (UINT32)data.size(), unpacked));
    CHECK(unpacked == original);
    const std::vector<Block> blocks = blocksOf(frame);
    CHECK(blocks.size() == (data.size() + LARGEST_BLOCK - 1) / LARGEST_BLOCK);
    for (size_t i = 0; i < blocks.size(); i++) {
        const std::vector<Sequence> & sequences = blocks[i].sequences;
        CHECK(blocks[i].packed.size() <= blocks[i].dataSize);
        if (sequences.size() < 2)
            continue;
        const Sequence & last = sequences.back();
        CHECK(last.text >= LAST_TEXT);
        CHECK(last.match == 0);
        CHECK(last.text + sequences[sequences.size() - 2].match >= LAST_MATCH);
    }
    return frame;
}

// The only block of short data
static Block checkedBlock(const std::string & data)
{
    const std::vector<Block> blocks = blocksOf(checkedFrame(data));
    REQUIRE(blocks.size() == 1);
    return blocks[0];
}

TEST_CASE("Data packed with LZ4 unpack to the same")
{
    static const size_t SHORT_SIZES = 40;
    for (size_t size = 1; size <= SHORT_SIZES; size++) {
        CAPTURE(size);
        checkedFrame(std::string(size, 'a'));
        checkedFrame(noiseOf(size));
        checkedFrame(noiseOf(size) + noiseOf(size));
        checkedFrame("abcd" + std::string(size, 'e') + "abcdabcd");
    }
    checkedFrame(codeLike(100 * KB));
    checkedFrame(noiseOf(10 * KB) + codeLike(20 * KB) + std::string(10 * KB, '\0') + noiseOf(10 * KB));
}

TEST_CASE("Data that don't get shorter are stored in an LZ4 frame")
{
    static const size_t sizes[] = { 1, 12, 13, 1000, 70 * KB };
    for (size_t i = 0; i < sizeof(sizes) / sizeof(sizes[0]); i++) {
        CAPTURE(sizes[i]);
        const std::string noise = noiseOf(sizes[i]);
        const Block block = checkedBlock(noise);
        CHECK(block.isStored);
        CHECK(block.packed == noise);
    }
    CHECK_FALSE(checkedBlock(std::string(sizes[2], 'a')).isStored);
}

TEST_CASE("There is no LZ4 frame of no data")
{
    CHECK(lz4Compress(UByteArray()).isEmpty());
}

TEST_CASE("The header of an LZ4 frame states the smallest size that holds its blocks")
{
    static const struct {
        size_t size;
        const char* fields; // The flags, the code of the size and the checksum
    } expected[] = {
        { 1, "\x60\x40\x82" },           { 64 * KB, "\x60\x40\x82" },      { 64 * KB + 1, "\x60\x50\xFB" },
        { 256 * KB, "\x60\x50\xFB" },    { 256 * KB + 1, "\x60\x60\x51" }, { KB * KB, "\x60\x60\x51" },
        { KB * KB + 1, "\x60\x70\x73" },
    };
    for (size_t i = 0; i < sizeof(expected) / sizeof(expected[0]); i++) {
        CAPTURE(expected[i].size);
        const UByteArray frame = lz4Compress(bytesOf(noiseOf(expected[i].size)));
        CHECK(frame.left(4) == UByteArray("\x04\x22\x4D\x18", 4));
        CHECK(frame.mid(4, 3) == UByteArray(expected[i].fields, 3));
    }
}

TEST_CASE("Large data get several blocks in an LZ4 frame, which don't look into each other")
{
    // The second block has nothing but bytes that the first one ends with
    const std::string repeated = noiseOf(100, 1);
    const UByteArray frame = checkedFrame(noiseOf(LARGEST_BLOCK - repeated.size()) + repeated + repeated);
    CHECK(frame.mid(4, 3) == UByteArray("\x60\x70\x73", 3));
    const std::vector<Block> blocks = blocksOf(frame);
    REQUIRE(blocks.size() == 2);
    CHECK(blocks[0].dataSize == LARGEST_BLOCK);
    CHECK(blocks[1].isStored);
    CHECK(blocks[1].packed == repeated);
}

TEST_CASE("The length of a text in an LZ4 block goes on where it has to")
{
    static const struct {
        size_t length;
        size_t moreBytes;
    } texts[] = { { 14, 0 }, { 15, 1 }, { 269, 1 }, { 270, 2 }, { 524, 2 }, { 525, 3 } };
    static const size_t MATCH = 8;
    for (size_t i = 0; i < sizeof(texts) / sizeof(texts[0]); i++) {
        CAPTURE(texts[i].length);
        const std::string text = noiseOf(texts[i].length);
        const Block block = checkedBlock(text + text.substr(0, MATCH) + noiseOf(LAST_MATCH, 2));
        REQUIRE(block.sequences.size() == 2);
        CHECK(block.sequences[0].text == text.size());
        CHECK(block.sequences[0].match == MATCH);
        // A token for each text, and two bytes for the distance
        CHECK(block.packed.size() == 1 + texts[i].moreBytes + text.size() + 2 + 1 + LAST_MATCH);
    }
}

// Bytes that save so much that a block with little else to save isn't stored: one of text and a match
static const std::string run(1000, 'r');

TEST_CASE("The length of a match in an LZ4 block goes on where it has to")
{
    // A token, a byte of text, the distance and four more bytes for the length
    static const size_t PACKED_RUN = 8;
    static const struct {
        size_t length;
        size_t moreBytes;
    } matches[] = { { 4, 0 }, { 18, 0 }, { 19, 1 }, { 273, 1 }, { 274, 2 }, { 528, 2 }, { 529, 3 } };
    const std::string text = noiseOf(600);
    static const size_t MORE_BYTES_OF_TEXT = 3;
    for (size_t i = 0; i < sizeof(matches) / sizeof(matches[0]); i++) {
        CAPTURE(matches[i].length);
        const Block block = checkedBlock(run + text + text.substr(0, matches[i].length) + noiseOf(LAST_MATCH, 2));
        REQUIRE(block.sequences.size() == 3);
        CHECK(block.sequences[1].match == matches[i].length);
        CHECK(block.sequences[1].distance == text.size());
        CHECK(block.packed.size() - PACKED_RUN
              == 1 + MORE_BYTES_OF_TEXT + text.size() + 2 + matches[i].moreBytes + 1 + LAST_MATCH);
    }
}

TEST_CASE("A long repetition is one match in an LZ4 block")
{
    static const size_t SIZE = 100000;
    const Block bytes = checkedBlock(std::string(SIZE, 'a'));
    REQUIRE(bytes.sequences.size() == 2);
    CHECK(bytes.sequences[0].text == 1);
    CHECK(bytes.sequences[0].distance == 1);
    CHECK(bytes.sequences[0].match == SIZE - 1 - LAST_TEXT);

    const std::string part = noiseOf(30 * KB);
    const Block parts = checkedBlock(part + part + part);
    REQUIRE(parts.sequences.size() == 2);
    CHECK(parts.sequences[0].distance == part.size());
    CHECK(parts.sequences[0].match == 2 * part.size() - LAST_TEXT);
}

TEST_CASE("A match in an LZ4 block begins as far back as its distance can say, and no farther")
{
    static const size_t FARTHEST = 0xFFFF;
    static const UINT32 SEED = 1; // Its noise has no four bytes twice
    const std::string near = noiseOf(FARTHEST, SEED);
    const Block block = checkedBlock(run + near + near.substr(0, 100) + noiseOf(LAST_MATCH, 2));
    REQUIRE(block.sequences.size() == 3);
    CHECK(block.sequences[1].distance == FARTHEST);
    CHECK(block.sequences[1].match == 100);

    const std::string far = noiseOf(FARTHEST + 1, SEED);
    CHECK(checkedBlock(run + far + far.substr(0, 4) + noiseOf(LAST_MATCH, 2)).sequences.size() == 2);
}

TEST_CASE("The packer for LZ4 leaves out a match when a longer one begins right behind it")
{
    const std::string rest = noiseOf(30);
    const std::string between = noiseOf(5, 3);
    // "wxyz" is there, and so is "xyz" with what follows it
    const Block block =
        checkedBlock("wxyz" + between + "xyz" + rest + between + "wxyz" + rest + noiseOf(LAST_MATCH, 2));
    REQUIRE(block.sequences.size() >= 2);
    const Sequence & last = block.sequences[block.sequences.size() - 2];
    CHECK(last.match == 3 + rest.size());
}

TEST_CASE("The packer for LZ4 takes a shorter match when it saves the byte of a longer length")
{
    // 19 bytes need one more byte for their length, but the next match can have the last of them just as well
    const std::string first = noiseOf(19, 1);
    const std::string second = first.substr(18) + noiseOf(17, 2);
    const std::string end = noiseOf(LAST_MATCH, 3);
    const Block block = checkedBlock(first + "-" + second + "+" + first + second.substr(1) + end);
    REQUIRE(block.sequences.size() == 3);
    CHECK(block.sequences[0].match == 18);
    CHECK(block.sequences[1].text == 0);
    CHECK(block.sequences[1].match == 18);
}

static size_t moreBytes(const size_t length)
{
    return length < 15 ? 0 : 1 + (length - 15) / 255;
}

// The size of the shortest block of all, found by trying each text and each match at each place
static size_t shortestBlock(const std::string & data)
{
    const size_t size = data.size();
    std::vector<size_t> costs(size + 1);
    std::vector<size_t> matchCosts(size + 1, SIZE_MAX);
    for (size_t i = size + 1; i-- > 0;) {
        for (size_t from = 0; from < i && size - i >= LAST_MATCH; from++) {
            size_t length = 0;
            while (i + length < size - LAST_TEXT && data[from + length] == data[i + length]) {
                length++;
                if (length >= 4)
                    matchCosts[i] = std::min(matchCosts[i], 2 + moreBytes(length - 4) + costs[i + length]);
            }
        }
        costs[i] = 1 + moreBytes(size - i) + size - i;
        for (size_t end = i; end < size; end++) {
            if (matchCosts[end] != SIZE_MAX)
                costs[i] = std::min(costs[i], 1 + moreBytes(end - i) + end - i + matchCosts[end]);
        }
    }
    return costs[0];
}

TEST_CASE("The packer for LZ4 finds the shortest block of all")
{
    static const UINT32 ROUNDS = 200;
    static const size_t SIZE = 400;
    for (UINT32 seed = 0; seed < ROUNDS; seed++) {
        CAPTURE(seed);
        // Pieces of a few words between noise, for texts and matches of all lengths
        std::mt19937 random(seed);
        const std::string words = noiseOf(60, seed);
        std::string data;
        while (data.size() < SIZE) {
            const size_t size = 1 + random() % 25;
            data += random() % 2 == 0 ? noiseOf(size, random()) : words.substr(random() % 30, size);
        }
        const Block block = checkedBlock(data);
        REQUIRE_FALSE(block.isStored);
        CHECK(block.packed.size() == shortestBlock(data));
    }
}

TEST_SUITE_END();

}
