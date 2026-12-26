/* lz4_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Tests of the unpacking of LZ4 frames.
 */

#include <algorithm>
#include <string>

#include "../../tests/unit/unit_tests.h"
#include "../ubytearray.h"
#include "lz4.h"
#include "lz4_pack.h"

namespace {

TEST_SUITE_BEGIN("lz4");

static std::string size32(const UINT32 value)
{
    std::string bytes;
    for (int shift = 0; shift < 32; shift += 8)
        bytes += (char)(value >> shift & 0xFF);
    return bytes;
}

static std::string block(const std::string & data)
{
    return size32((UINT32)data.size()) + data;
}

static std::string storedBlock(const std::string & data)
{
    return size32((UINT32)data.size() | 0x80000000U) + data;
}

static UByteArray frameOf(const std::string & blocks, const char flags = '\x60')
{
    const std::string frame = std::string("\x04\x22\x4D\x18", 4) + flags + "\x40\xC0" + blocks;
    return UByteArray(frame.data(), (int)frame.size());
}

static std::string unpackedOf(const UByteArray & frame, const UINT32 maxSize = 0x1000)
{
    UByteArray unpacked;
    if (!lz4Decompress(frame, maxSize, unpacked))
        return "failed";
    return std::string(unpacked.constData(), (size_t)unpacked.size());
}

static const std::string end = std::string(4, '\0');
// Four bytes of text, a match of eight at a distance of four, and a last text
static const std::string words = std::string("\x44"
                                             "abcd"
                                             "\x04\0"
                                             "\x30"
                                             "end",
                                             11);

static UByteArray packed(const std::string & data)
{
    return lz4Compress(UByteArray(data.data(), (int)data.size()));
}

TEST_CASE("LZ4 blocks unpack to their text and the matches in it")
{
    CHECK(unpackedOf(frameOf(block(words) + end)) == "abcdabcdabcdend");
    // A match that reaches into itself, with lengths that go on: 4 + 15 + 255 + 1 bytes
    CHECK(unpackedOf(frameOf(block(std::string("\x1F"
                                               "a"
                                               "\x01\0"
                                               "\xFF\x01"
                                               "\x10"
                                               "b",
                                               8))
                             + end))
          == std::string(276, 'a') + "b");
    CHECK(unpackedOf(frameOf(block(std::string("\xF0\x01", 2) + "sixteen letters.") + end)) == "sixteen letters.");
    CHECK(unpackedOf(frameOf(end)) == "");
}

TEST_CASE("An LZ4 frame can have several blocks, and some of them stored")
{
    CHECK(unpackedOf(frameOf(storedBlock("stored ") + block(words) + end)) == "stored abcdabcdabcdend");
    // The match is in the block in front
    const std::string match = std::string("\x00"
                                          "\x04\0"
                                          "\x10"
                                          "!",
                                          5);
    CHECK(unpackedOf(frameOf(storedBlock("abcd") + block(match) + end, '\x40')) == "abcdabcd!");
}

TEST_CASE("The checksum of an LZ4 frame's header is over its flags and the size of a block")
{
    const struct {
        UINT8 flags;
        UINT8 maxBlockSize;
        UINT8 checksum;
    } headers[] = {
        { 0x40, 0x40, 0xC0 }, { 0x40, 0x70, 0xDF }, { 0x60, 0x40, 0x82 }, { 0x60, 0x50, 0xFB },
        { 0x60, 0x60, 0x51 }, { 0x60, 0x70, 0x73 }, { 0x64, 0x40, 0xA7 },
    };
    for (size_t i = 0; i < sizeof(headers) / sizeof(headers[0]); i++) {
        CAPTURE(i);
        LZ4_FRAME_HEADER header = { };
        header.Flags = headers[i].flags;
        header.MaxBlockSize = headers[i].maxBlockSize;
        CHECK(lz4HeaderChecksum(header) == headers[i].checksum);
        header.Signature = LZ4_FRAME_SIGNATURE;
        header.Checksum = 0xFF;
        CHECK(lz4HeaderChecksum(header) == headers[i].checksum);
    }
}

TEST_CASE("An LZ4 frame with a wrong checksum in its header is unpacked nevertheless")
{
    static const int CHECKSUM_OFFSET = 6;
    UByteArray frame = frameOf(block(words) + end);
    const std::string unpacked = unpackedOf(frame);
    CHECK(unpacked == "abcdabcdabcdend");
    frame[CHECKSUM_OFFSET] = (char)(frame.at(CHECKSUM_OFFSET) ^ 1);
    CHECK(unpackedOf(frame) == unpacked);
}

TEST_CASE("A damaged LZ4 frame isn't unpacked")
{
    const std::string blocks = block(words) + end;
    const UByteArray whole = frameOf(blocks);
    for (int size = 0; size < whole.size(); size++) {
        CAPTURE(size);
        CHECK(unpackedOf(whole.left(size)) == "failed");
    }
    CHECK(unpackedOf(frameOf(blocks, '\x64')) == "failed"); // A checksum behind the blocks
    CHECK(unpackedOf(UByteArray("\x05", 1) + whole.mid(1)) == "failed");
    const std::string damaged[] = {
        std::string("\x44"
                    "abcd"
                    "\x05\0"
                    "\x30"
                    "end",
                    11), // A distance in front of the text
        std::string("\x44"
                    "abcd"
                    "\0\0"
                    "\x30"
                    "end",
                    11), // No distance
        std::string("\x44"
                    "abcd"
                    "\x04\0",
                    7), // No text behind the last match
        std::string("\x44"
                    "abcd"
                    "\x04",
                    6), // Half a distance
        std::string("\x40"
                    "abc",
                    4), // Less text than its length says
        std::string("\xF0\x64"
                    "abc",
                    5),
        std::string("\xF0\xFF", 2), // A length without an end
        std::string("\x4F"
                    "abcd"
                    "\x04\0"
                    "\xFF",
                    8),
    };
    for (size_t i = 0; i < sizeof(damaged) / sizeof(damaged[0]); i++) {
        CAPTURE(i);
        CHECK(unpackedOf(frameOf(block(damaged[i]) + end)) == "failed");
        CHECK(unpackedOf(frameOf(block(damaged[i]))) == "failed"); // Nothing behind the block either
    }
}

TEST_CASE("An LZ4 frame that unpacks to more than it may isn't unpacked")
{
    const std::string expected = "abcdabcdabcdend";
    CHECK(unpackedOf(frameOf(end), 0x80000000) == "failed"); // More than a byte array holds
    const UByteArray frames[] = { frameOf(block(words) + end), frameOf(storedBlock(expected) + end) };
    for (size_t i = 0; i < sizeof(frames) / sizeof(frames[0]); i++) {
        CAPTURE(i);
        CHECK(unpackedOf(frames[i], (UINT32)expected.size()) == expected);
        for (UINT32 size = 0; size < expected.size(); size++)
            CHECK(unpackedOf(frames[i], size) == "failed");
    }
}

// Unpacks a block at one place of the memory to another one as firmware does, 8 bytes at a time. Gives up when the
// next bytes it writes could reach those it reads next
static bool unpackInMemory(std::string & memory, size_t from, const size_t end, size_t & to)
{
    static const size_t STEP = 8;
    while (from < end) {
        if (to + STEP > from)
            return false;
        const UINT8 token = (UINT8)memory[from];
        from++;
        size_t lengths[] = { (size_t)(token >> 4), (size_t)(token & 15) };
        size_t distance = 0;
        for (int i = 0; i < 2; i++) {
            UINT8 more = lengths[i] == 15 ? 0xFF : 0;
            while (more == 0xFF) {
                if (from >= end)
                    return false;
                more = (UINT8)memory[from];
                from++;
                lengths[i] += more;
            }
            if (i == 1)
                break;
            if (from + lengths[0] > end)
                return false;
            const bool isLast = from + lengths[0] == end;
            const size_t step = isLast ? lengths[0] + 1 : STEP; // The last text is copied as a whole
            size_t at = 0;
            do {
                const std::string piece = memory.substr(from + at, std::min(step, end - from - at));
                memory.replace(to + at, piece.size(), piece);
                at += step;
            } while (at < lengths[0]);
            from += lengths[0];
            to += lengths[0];
            if (isLast)
                return true;
            if (from + 2 > end)
                return false;
            distance = (UINT8)memory[from] | (size_t)(UINT8)memory[from + 1] << 8;
            from += 2;
        }
        // One step always comes before the loop, and one in it
        const size_t length = lengths[1] + 4;
        const size_t written = std::max(2 * STEP, (length + STEP - 1) / STEP * STEP);
        if (distance > to || to + written > memory.size())
            return false;
        for (size_t at = 0; at < written; at++)
            memory[to + at] = memory[to + at - distance];
        to += length;
    }
    return false;
}

// Whether the data come out right when the frame lies at the end of so much memory
static bool unpacksOverItself(const UByteArray & frame, const std::string & data, const size_t memorySize)
{
    static const size_t SPARE = 16; // For the steps at the end, which firmware makes smaller
    static const size_t HEADER = 7;
    if (memorySize < (size_t)frame.size())
        return false;
    const std::string bytes(frame.constData(), (size_t)frame.size());
    std::string memory = std::string(memorySize - bytes.size(), '?') + bytes + std::string(SPARE, '?');
    size_t from = memorySize - bytes.size() + HEADER;
    size_t to = 0;
    while (to <= from) {
        UINT32 field = 0;
        for (int i = 3; i >= 0; i--)
            field = field << 8 | (UINT8)memory[from + (size_t)i];
        from += sizeof(field);
        const size_t size = field & 0x7FFFFFFF;
        if (field == 0)
            return memory.substr(0, to) == data;
        if (from + size > memorySize)
            return false;
        if (size != field) {
            memory.replace(to, size, memory.substr(from, size));
            to += size;
        }
        else if (!unpackInMemory(memory, from, from + size, to))
            return false;
        from += size;
    }
    return false;
}

// The least memory in which the data come out right, which has to be enough for all larger ones too
static size_t leastMemory(const UByteArray & frame, const std::string & data)
{
    static const size_t SPARE = 40;
    size_t least = 0;
    for (size_t size = 0; size < data.size() + SPARE; size++) {
        if (!unpacksOverItself(frame, data, size))
            least = size + 1;
    }
    return least;
}

TEST_CASE("An LZ4 frame says how much memory it needs to be unpacked over itself")
{
    std::string noise;
    for (UINT32 i = 1; i <= 300; i++)
        noise += (char)(i * i * 0x9E3779B1U >> 24);
    const std::string zeros(500, '\0');
    const std::string text = "abcdabcdabcdend";
    const struct {
        UByteArray frame;
        std::string data;
    } frames[] = {
        { frameOf(end), "" },
        { frameOf(block(words) + end), text },
        { frameOf(storedBlock(noise) + end), noise },
        { frameOf(storedBlock(noise) + block(words) + end), noise + text },
        { frameOf(block(words) + storedBlock(noise) + end), text + noise },
        { frameOf(block(words) + storedBlock(noise) + block(words) + block(words) + end),
          text + noise + text + text },
        { packed(noise + zeros), noise + zeros },
        { packed(zeros + noise), zeros + noise },
        { packed(zeros + noise + zeros + noise), zeros + noise + zeros + noise },
    };
    for (size_t i = 0; i < sizeof(frames) / sizeof(frames[0]); i++) {
        CAPTURE(i);
        const size_t least = leastMemory(frames[i].frame, frames[i].data);
        CHECK(lz4MemoryInPlace(frames[i].frame) == least);
        // The end mark has to outlast the data
        CHECK(least >= frames[i].data.size() + sizeof(UINT32));
    }
}

TEST_CASE("The memory for an LZ4 frame allows for the sixteen bytes that are written for a short match")
{
    static const std::string text = "0123456789abcdef";
    static const std::string lastText = "the last";
    // A long match first, so that the end of the data comes near to the end of the frame
    static const size_t RUN = 501;
    static const std::string longMatch("\x1F"
                                       "r"
                                       "\x01\0\xFF\xE2",
                                       6);
    for (size_t length = 4; length < 14; length++) {
        CAPTURE(length);
        // Text, a match that is stated without its first four bytes, and the last text
        std::string data = longMatch + std::string(1, (char)(0xF0 + length - 4)) + std::string(1, '\1') + text;
        data += std::string("\x10\0", 2) + std::string(1, (char)(lastText.size() << 4)) + lastText;
        const std::string unpacked = std::string(RUN, 'r') + text + text.substr(0, length);
        const UByteArray frame = frameOf(block(data) + end);
        REQUIRE(unpackedOf(frame) == unpacked + lastText);
        const size_t needed = lz4MemoryInPlace(frame);
        CHECK(needed == leastMemory(frame, unpacked + lastText));
        // Eight bytes behind the match, or sixteen behind its start, and what follows it in the frame
        const size_t written = std::max((size_t)8, 16 - length);
        CHECK(needed == unpacked.size() + written + 1 + lastText.size() + end.size());
    }
}

TEST_CASE("Packed data with many short matches unpack over themselves in the memory that is stated")
{
    static const UINT32 ROUNDS = 40;
    UINT32 state = 1;
    const auto next = [&state](const UINT32 count) {
        state = state * 0x41C64E6DU + 0x3039;
        return (state >> 16) % count;
    };
    size_t most = 0;
    UINT32 exact = 0;
    for (UINT32 round = 0; round < ROUNDS; round++) {
        CAPTURE(round);
        std::string data;
        for (UINT32 i = 0; i < 60; i++)
            data += (char)next(0x100);
        while (data.size() < 400) {
            const UINT32 from = next((UINT32)data.size() - 8);
            const UINT32 length = 4 + next(4);
            data += data.substr(from, length);
            for (UINT32 i = next(3); i > 0; i--)
                data += (char)next(0x100);
        }
        const UByteArray frame = packed(data);
        const size_t least = leastMemory(frame, data);
        CHECK(lz4MemoryInPlace(frame) >= least);
        if (lz4MemoryInPlace(frame) == least)
            exact++;
        most = std::max(most, least - data.size());
    }
    CHECK(exact > ROUNDS / 2); // Not in all, as a byte that is overwritten can get the value it had
    CHECK(most > 13);          // As much as any stream needs
}

TEST_CASE("A damaged LZ4 frame needs no memory")
{
    const UByteArray whole = frameOf(block(words) + end);
    REQUIRE(lz4MemoryInPlace(whole) > 0);
    for (int size = 0; size < whole.size(); size++) {
        CAPTURE(size);
        CHECK(lz4MemoryInPlace(whole.left(size)) == 0);
    }
}

TEST_SUITE_END();

}
