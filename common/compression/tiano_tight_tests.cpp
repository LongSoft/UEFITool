/* tiano_tight_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Tests of the packer that makes shorter EFI 1.1 and Tiano streams than EDK2 does.
 */

#include <algorithm>
#include <random>
#include <string>

#include "../../tests/unit/unit_tests.h"
#include "tiano.h"
#include "tiano_tight.h"

namespace {

TEST_SUITE_BEGIN("tiano_tight");

static const UINT8 FORMATS[] = { COMPRESSION_ALGORITHM_EFI11, COMPRESSION_ALGORITHM_TIANO };

static UByteArray bytesOf(const std::string & data)
{
    return UByteArray(data.data(), (int)data.size());
}

// Short repetitions between bytes of which a few are much more frequent than the others, as in code
static std::string codeLike(const size_t size, const UINT32 seed)
{
    std::mt19937 random(seed);
    std::string data;
    while (data.size() < size) {
        if (data.size() > 64 && random() % 3 != 0) {
            const size_t reach = std::min(data.size(), (size_t)0x3000);
            const size_t from = data.size() - 1 - random() % (reach - 1);
            const size_t length = 2 + random() % 14;
            for (size_t i = 0; i < length; i++)
                data += data[from + i];
            continue;
        }
        data += (char)(random() % 16 * (random() % 16));
    }
    return data.substr(0, size);
}

static std::string noiseOf(const size_t size)
{
    std::mt19937 random(7);
    std::string data;
    for (size_t i = 0; i < size; i++)
        data += (char)(random() & 0xFF);
    return data;
}

// The size of the stream, which has to give the data back without any damage
static int checkedSize(const std::string & data, const UINT8 algorithm)
{
    const UByteArray stream = tianoCompressTight(bytesOf(data), algorithm);
    TianoData unpacked;
    REQUIRE(tianoDecompress(stream, unpacked, algorithm));
    CHECK(unpacked.algorithm == algorithm);
    CHECK(unpacked.damage == NULL);
    CHECK(unpacked.data == bytesOf(data));
    return (int)stream.size();
}

TEST_CASE("Tightly packed data unpacks to the same data, and is shorter than from EDK2's packer")
{
    const size_t sizes[] = { 0x1000, 0x8000, 0x23456 };
    for (size_t i = 0; i < 2; i++) {
        for (size_t k = 0; k < 3; k++) {
            const std::string data = codeLike(sizes[k], (UINT32)k + 1);
            CHECK(checkedSize(data, FORMATS[i]) < (int)tianoCompress(bytesOf(data), FORMATS[i]).size());
        }
    }
}

TEST_CASE("Data that is packed in several segments goes on with the matches of the one before")
{
    const std::string part = noiseOf(0x20000);
    // The second and the third half segment repeat the first one, 80000h bytes are two segments
    const std::string data = part + part + part + part;
    CHECK(checkedSize(data, COMPRESSION_ALGORITHM_TIANO) < 0x21000 + 0x1000);
    // The window of EFI 1.1 is too short for that
    CHECK(checkedSize(data, COMPRESSION_ALGORITHM_EFI11) > 0x80000);
}

TEST_CASE("Data without repetitions, and of one value only, survives tight packing")
{
    for (size_t i = 0; i < 2; i++) {
        for (size_t size = 1; size < 12; size++) {
            checkedSize(std::string(size, 'a'), FORMATS[i]);
            checkedSize(std::string("abcdefghijkl").substr(0, size), FORMATS[i]);
        }
        checkedSize(std::string(1, '\0'), FORMATS[i]);
        CHECK(checkedSize(std::string(0x50000, '\xFF'), FORMATS[i]) < 0x1000);
        checkedSize(noiseOf(0x50000), FORMATS[i]);
    }
}

TEST_CASE("A repetition is used at the far end of each window, and not behind it")
{
    const size_t windows[] = { 0x2000, 0x80000 };
    for (size_t i = 0; i < 2; i++) {
        // The bytes between are such that the text is the only repetition of its length
        const std::string text = "A text of forty bytes that is repeated..";
        const std::string between = noiseOf(windows[i] - text.size() - 1);
        const int near = checkedSize(text + between + text, FORMATS[i]);
        const int far = checkedSize(text + between + "xy" + text, FORMATS[i]);
        CHECK(near + 20 < far);
    }
}

TEST_CASE("No data gives no tight stream")
{
    CHECK(tianoCompressTight(UByteArray(), COMPRESSION_ALGORITHM_TIANO).isEmpty());
}

TEST_SUITE_END();

}
