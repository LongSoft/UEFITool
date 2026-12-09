/* utility_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Decompression stops at maxDecompressedSize, so a small malformed input can't make the parser allocate and
 scan hundreds of megabytes, while data below the limit still decompresses, whatever its ratio.
 */

#include <cstring>
#include <vector>

#include "unit_tests.h"
#include "../../common/utility.h"
#include "../../common/zlib/zlib.h"

// A zlib stream of this many zero bytes, compressed 1 MB at a time so the input is never in memory
static UByteArray zlibZeroes(const UINT32 megabytes)
{
    z_stream stream;
    memset(&stream, 0, sizeof(stream));
    REQUIRE(deflateInit(&stream, 9) == Z_OK);
    std::vector<Bytef> zeroes(1 << 20, 0), out(1 << 16);
    UByteArray result;
    for (UINT32 i = 0; i < megabytes; i++) {
        stream.next_in = zeroes.data();
        stream.avail_in = (uInt)zeroes.size();
        const int flush = i + 1 == megabytes ? Z_FINISH : Z_NO_FLUSH;
        do {
            stream.next_out = out.data();
            stream.avail_out = (uInt)out.size();
            deflate(&stream, flush);
            result += UByteArray(reinterpret_cast<const char*>(out.data()), (int)(out.size() - stream.avail_out));
        } while (stream.avail_out == 0);
    }
    deflateEnd(&stream);
    return result;
}

TEST_CASE("the decompressed size limit is 128 MB or 256 times the compressed size")
{
    CHECK(maxDecompressedSize(0) == 128ULL << 20);
    CHECK(maxDecompressedSize(1 << 19) == 128ULL << 20);
    CHECK(maxDecompressedSize(1 << 20) == 256ULL << 20);
    CHECK(maxDecompressedSize(0xFFFFFFFFULL) == 0xFFFFFFFFULL * 256);
}

TEST_CASE("zlib data within the limit decompresses, data beyond it does not")
{
    // 1 MB of zeroes compresses to about 1 KB, a ratio far above 256 but under 128 MB
    UByteArray output;
    CHECK(zlibDecompress(zlibZeroes(1), output) == U_SUCCESS);
    CHECK(output == UByteArray(1 << 20, '\0'));

    // 256 MB of zeroes compresses to about 256 KB, so it may decompress to 128 MB only
    const UByteArray bomb = zlibZeroes(256);
    REQUIRE(maxDecompressedSize((UINT64)bomb.size()) < (256ULL << 20));
    CHECK(zlibDecompress(bomb, output) == U_ZLIB_DECOMPRESSION_FAILED);
    CHECK(output.isEmpty());
}
