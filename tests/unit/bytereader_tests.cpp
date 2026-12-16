/* bytereader_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The reader checks offsets and counts from an image in 64 bits, so none of them can wrap around to a read that
 looks as if it fits.
 */

#include <vector>

#include "unit_tests.h"
#include "../../common/bytereader.h"

namespace {

TEST_CASE("ByteReader reads values that fit and refuses the others")
{
    const UByteArray data = ba("\x01\x02\x03\x04\x05\x06");
    const ByteReader reader(data);
    UINT32 value = 0;
    CHECK(reader.read(2, value));
    CHECK(value == 0x06050403);
    CHECK_FALSE(reader.read(3, value));
    // Offsets whose end wraps in 64 bits, and in a 32-bit size_t
    CHECK_FALSE(reader.read(0xFFFFFFFFFFFFFFFEULL, value));
    CHECK_FALSE(reader.read(0xFFFFFFFEULL, value));
    CHECK(reader.fits(6, 0));
    CHECK_FALSE(reader.fits(7, 0));
}

TEST_CASE("ByteReader reads an array only when all of it fits")
{
    const UByteArray data = ba("\x01\x7F\x02\x7F\x03\x7F");
    const ByteReader reader(data);
    std::vector<UINT16> values;
    CHECK(reader.readArray(0, 3, values));
    REQUIRE(values.size() == 3);
    CHECK(values[2] == 0x7F03);
    CHECK(reader.readArray(6, 0, values));
    CHECK(values.empty());
    CHECK_FALSE(reader.readArray(2, 3, values));
    // A count whose size in bytes wraps to 2 in 64 bits
    CHECK_FALSE(reader.readArray(0, 0x8000000000000001ULL, values));
}

}
