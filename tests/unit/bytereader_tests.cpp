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

#include <cstring>
#include <vector>

#include "unit_tests.h"
#include "../../common/bytereader.h"
#include "../../common/utility.h"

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

TEST_CASE("ByteReader reads nothing from an empty array but an empty run at its start")
{
    const UByteArray data;
    const ByteReader reader(data);
    UINT8 byte = 0;
    std::vector<UINT16> values(1);
    CHECK_FALSE(reader.read(0, byte));
    CHECK_FALSE(reader.readArray(0, 1, values));
    CHECK(reader.readArray(0, 0, values));
    CHECK(values.empty());
    CHECK(reader.fits(0, 0));
    CHECK_FALSE(reader.fits(1, 0));
}

TEST_CASE("Integers are put together from little-endian bytes and back, whatever the host")
{
    const UINT8 bytes[] = { 0xFE, 0xFF, 0xFF, 0xFF, 0x05, 0x06, 0x07, 0x88, 0x09 };
    CHECK(littleEndianValue<INT16>(bytes) == -2);
    CHECK(littleEndianValue<INT32>(bytes) == -2);
    CHECK(littleEndianValue<UINT64>(bytes + 1) == 0x0988070605FFFFFFULL);
    // A pointer that isn't aligned for the type
    CHECK(readUnaligned(reinterpret_cast<const UINT32*>(bytes + 3)) == 0x070605FFU);

    UINT8 written[8] = { };
    littleEndianBytes<INT16>(-2, written);
    CHECK(written[0] == 0xFE);
    CHECK(written[1] == 0xFF);
    littleEndianBytes<UINT64>(0x0988070605FFFFFFULL, written);
    CHECK(memcmp(written, bytes + 1, sizeof(written)) == 0);
}
}
