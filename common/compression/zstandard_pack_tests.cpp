/* zstandard_pack_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Tests of the packing of data into Zstandard frames.
 */

#include <random>
#include <string>
#include <vector>

#include "../../tests/unit/unit_tests.h"
#include "../third-party/zstd/zstd.h"
#include "../ubytearray.h"
#include "zstandard.h"
#include "zstandard_pack.h"

namespace {

TEST_SUITE_BEGIN("zstandard_pack");

// Short repetitions between random bytes, as in code
static UByteArray codeLike(const size_t size)
{
    std::mt19937 random(1);
    std::string data = "start of the data";
    while (data.size() < size) {
        const size_t length = 2 + random() % 14;
        const size_t from = random() % data.size();
        if (random() % 3 != 0)
            data += data.substr(from, length);
        else
            data += (char)(random() % 64);
    }
    return UByteArray(data.data(), (int)size);
}

TEST_CASE("What is packed with Zstandard unpacks to the same data, with a checksum when asked for")
{
    static const size_t sizes[] = { 1, 7, 0x100, 0x1FFFF, 0x20001, 0x123456 };
    for (size_t i = 0; i < 2 * sizeof(sizes) / sizeof(sizes[0]); i++) {
        const UByteArray data = codeLike(sizes[i / 2]);
        const bool hasChecksum = i % 2 != 0;
        CAPTURE(i);
        const UByteArray stream = zstdCompress(data, hasChecksum);
        CHECK(zstdHasChecksum(stream) == hasChecksum);
        CHECK(zstdSizeLimit(stream) == (UINT64)data.size());
        UByteArray unpacked;
        CHECK(zstdDecompress(stream, (UINT32)data.size(), unpacked));
        CHECK(unpacked == data);
    }
    CHECK(zstdCompress(UByteArray(), false).isEmpty());
}

TEST_CASE("Zstandard packs to the bytes that coreboot's own tool gets")
{
    static const size_t sizes[] = { 0x100, 0x8000, 0x123456 };
    for (size_t i = 0; i < sizeof(sizes) / sizeof(sizes[0]); i++) {
        CAPTURE(i);
        const UByteArray data = codeLike(sizes[i]);
        std::vector<char> codes(ZSTD_compressBound(sizes[i]));
        // The call that cbfstool makes
        const size_t size =
            ZSTD_compress(codes.data(), codes.size(), data.constData(), sizes[i], ZSTD_maxCLevel());
        REQUIRE_FALSE(ZSTD_isError(size));
        CHECK(zstdCompress(data, false) == UByteArray(codes.data(), (int)size));
    }
}

TEST_SUITE_END();

}
