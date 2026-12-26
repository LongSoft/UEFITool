/* zstandard_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Tests of the unpacking of Zstandard frames.
 */

#include <string>

#include "../../tests/unit/image_helpers.h"
#include "../../tests/unit/unit_tests.h"
#include "../ubytearray.h"
#include "zstandard.h"

namespace {

TEST_SUITE_BEGIN("zstandard");

// The frames were made by another version of the project's own program
static const char* const frame = // Its header has the size of the data
    "28B52FFD60FE0185050016D3220BB0E7186C295784EB318F081E001F001F008F38104EE461F8980BF9F80817E5354E2EE765"
    "3ECA8D3C8C9BF8F0727110E5666EE7221EC8C57C9CCF7805BF73311ECCCF41F01A4EE532BCCA6D380503C1CF83B918BFF30A"
    "3EE3C3C4EDDC4ADC9C868723E1437838A7E1E6273EE4172E5E3EDC847C9497B99C93D7B8281FE1631E861339103EE214DCA4"
    "86830C008678ABFE57EB1C0BEBC6D29CC0CEF8C3BA6570068B75E5E8A65BAF8BDAF54A01";
static const char* const frameWithChecksum =
    "28B52FFD64FE0185050016D3220BB0E7186C295784EB318F081E001F001F008F38104EE461F8980BF9F80817E5354E2EE765"
    "3ECA8D3C8C9BF8F0727110E5666EE7221EC8C57C9CCF7805BF73311ECCCF41F01A4EE532BCCA6D380503C1CF83B918BFF30A"
    "3EE3C3C4EDDC4ADC9C868723E1437838A7E1E6273EE4172E5E3EDC847C9497B99C93D7B8281FE1631E861339103EE214DCA4"
    "86830C008678ABFE57EB1C0BEBC6D29CC0CEF8C3BA6570068B75E5E8A65BAF8BDAF54A0154F2F90D";
static const char* const frameWithoutSize =
    "28B52FFD006885050016D3220BB0E7186C295784EB318F081E001F001F008F38104EE461F8980BF9F80817E5354E2EE7653E"
    "CA8D3C8C9BF8F0727110E5666EE7221EC8C57C9CCF7805BF73311ECCCF41F01A4EE532BCCA6D380503C1CF83B918BFF30A3E"
    "E3C3C4EDDC4ADC9C868723E1437838A7E1E6273EE4172E5E3EDC847C9497B99C93D7B8281FE1631E861339103EE214DCA486"
    "830C008678ABFE57EB1C0BEBC6D29CC0CEF8C3BA6570068B75E5E8A65BAF8BDAF54A01";

static const std::string skippableFrame("\x50\x2A\x4D\x18\x03\0\0\0abc", 11);

// What the frames unpack to
static std::string squares()
{
    std::string data;
    for (int i = 0; i < 200; i++)
        data += std::to_string(i * i % 97) + ", ";
    return data;
}

static std::string unpackedOf(const std::string & stream, const UINT32 maxSize = 0x1000)
{
    UByteArray unpacked;
    if (!zstdDecompress(toBytes(stream), maxSize, unpacked)) {
        CHECK(unpacked.isEmpty());
        return "failed";
    }
    return std::string(unpacked.constData(), (size_t)unpacked.size());
}

TEST_CASE("Zstandard frames unpack with and without the size and the checksum of the data")
{
    const char* const frames[] = { frame, frameWithChecksum, frameWithoutSize };
    const std::string expected = squares();
    for (size_t i = 0; i < sizeof(frames) / sizeof(frames[0]); i++) {
        CAPTURE(i);
        const std::string stream = bytesOfHex(frames[i]);
        CHECK(unpackedOf(stream) == expected);
        CHECK(unpackedOf(stream, (UINT32)expected.size()) == expected);
        CHECK(unpackedOf(stream, (UINT32)expected.size() - 1) == "failed");
        CHECK(zstdHasChecksum(toBytes(stream)) == (frames[i] == frameWithChecksum));
    }
    CHECK_FALSE(zstdHasChecksum(UByteArray()));
}

TEST_CASE("Zstandard frames that follow each other unpack to the data of all of them")
{
    const std::string stream = bytesOfHex(frame);
    CHECK(unpackedOf(stream + bytesOfHex(frameWithChecksum)) == squares() + squares());
    CHECK(unpackedOf(stream + skippableFrame) == squares());
    CHECK(unpackedOf(skippableFrame + stream) == squares());
}

TEST_CASE("A damaged Zstandard stream isn't unpacked")
{
    const std::string stream = bytesOfHex(frameWithChecksum);
    for (size_t size = 0; size < stream.size(); size++) {
        CAPTURE(size);
        CHECK(unpackedOf(stream.substr(0, size)) == "failed");
    }
    std::string wrongChecksum = stream;
    wrongChecksum[stream.size() - 1] ^= 1;
    CHECK(unpackedOf(wrongChecksum) == "failed");
    CHECK(unpackedOf(stream + std::string(4, '\0')) == "failed");
    CHECK(unpackedOf("\x29" + stream.substr(1)) == "failed");
    std::string withDictionary = bytesOfHex(frame);
    withDictionary[4] |= 1; // The number of a dictionary of one byte follows
    withDictionary.insert(5, 1, '\x07');
    CHECK(unpackedOf(withDictionary) == "failed");
    CHECK(unpackedOf(stream, 0) == "failed");
    CHECK(unpackedOf(stream, 0x80000000) == "failed"); // More than a byte array holds
}

TEST_CASE("The headers of a Zstandard stream tell the most it can unpack to")
{
    static const UINT64 LARGEST_BLOCK = 0x20000;
    const std::string stream = bytesOfHex(frame);
    const size_t size = squares().size();
    CHECK(zstdSizeLimit(toBytes(stream)) == size);
    CHECK(zstdSizeLimit(toBytes(stream + stream)) == 2 * size);
    const UINT64 withoutSize = zstdSizeLimit(toBytes(bytesOfHex(frameWithoutSize)));
    CHECK(withoutSize >= size);
    CHECK(withoutSize <= LARGEST_BLOCK);
    CHECK(zstdSizeLimit(toBytes(stream.substr(0, stream.size() - 1))) == 0);
    CHECK(zstdSizeLimit(UByteArray()) == 0);
    // A header that states 2^62 bytes, with one empty block behind it
    const std::string huge("\x28\xB5\x2F\xFD\xE0\0\0\0\0\0\0\0\x40\x01\0\0", 16);
    CHECK(zstdSizeLimit(toBytes(huge)) == 0x8000000);
}

TEST_SUITE_END();

}
