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

#include <string>

#include "../../tests/unit/unit_tests.h"
#include "../ubytearray.h"
#include "lz4.h"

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

TEST_SUITE_END();

}
