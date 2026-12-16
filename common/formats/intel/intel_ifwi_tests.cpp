/* intel_ifwi_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the layouts of ME regions.
 */

#include <cstddef>
#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/me_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffsparser.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "../../utility.h"
#include "intel_ifwi.h"

namespace {

TEST_SUITE_BEGIN("intel_ifwi");

TEST_CASE("An ME region of no known layout is reported as one, though its IFWI offsets point past it")
{
    // The ME region at 1000h is 5Ah up to its last byte, so it isn't empty, and both IFWI layouts would find their
    // data partition far past it
    std::string bytes = intelImage(false);
    bytes[0x1FFF] = '\0';
    const UByteArray image = toBytes(bytes);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK_FALSE(hasMessage(parser, "ME region is empty"));
    CHECK(hasMessage(parser, "Unknown ME region format"));
    CHECK_FALSE(hasMessage(parser, "too small to fit IFWI"));
}

TEST_CASE("An ME region or update file is parsed as an ME region")
{
    // Update images keep their partition table after 16 FFh bytes or zeros, with any checksum, and region
    // extracts and update images after ROM bypass code, with a header checksum that holds
    CHECK(rootSubtype(meRegionFile(std::string(0x10, '\xFF'), 0x20)) == Subtypes::MeRegion);
    CHECK(rootSubtype(meRegionFile(std::string(0x10, '\0'), 0x20)) == Subtypes::MeRegion);
    std::string unsummed = meRegionFile(std::string(0x10, '\xFF'), 0x20);
    unsummed[0x1B]++;
    CHECK(rootSubtype(unsummed) == Subtypes::MeRegion);
    const std::string code("\x20\x20\x80\x0F\x40\x00\x00\x10\x00\x00\x00\x00\x00\x00\x00\x00", 0x10);
    CHECK(rootSubtype(meRegionFile(code, 0x30)) == Subtypes::MeRegion);
    CHECK(rootSubtype(meRegionFile(std::string("\xE9\xEB\x0F\x02", 4) + std::string(0xC, '\0'), 0x20))
          == Subtypes::MeRegion);

    // Other bytes before the table are no ROM bypass vector the file is known to have
    std::string uncovered = meRegionFile(code, 0x30);
    uncovered[0x1B]++;
    CHECK(rootSubtype(uncovered) == Subtypes::UefiImage);
    std::string unsummedHeader = meRegionFile(code, 0x20);
    unsummedHeader[0x1B]++;
    CHECK(rootSubtype(unsummedHeader) == Subtypes::UefiImage);
    CHECK(rootSubtype(meRegionFile(std::string(0x10, '\xFF'), 0x20).substr(0x10)) == Subtypes::UefiImage);
}

// The info of the IFWI 1.7 header of an image
static std::string ifwi17HeaderInfo(const std::string & image)
{
    TreeModel model;
    FfsParser parser(&model);
    (void)parser.parse(toBytes(image));
    const UModelIndex header = firstItem(model, Types::IfwiHeader);
    REQUIRE(header.isValid());
    return str(model.info(header));
}

TEST_CASE("The checksum of an IFWI 1.7 header is a CRC32 of HeaderSize bytes behind the ROM bypass vector")
{
    const size_t region = 0x1000;
    const size_t checksum = region + offsetof(IFWI_17_LAYOUT_HEADER, Checksum);
    const size_t covered = sizeof(IFWI_17_LAYOUT_HEADER) - 0x10;
    std::string image = ifwi17Image(0, false);
    const UINT32 crc = (UINT32)crc32(0, reinterpret_cast<const UINT8*>(image.data() + region + 0x10), covered);
    put(image, checksum, crc, 4);
    CHECK(ifwi17HeaderInfo(image).find(str(usprintf("\nChecksum: %08Xh, valid", crc))) != std::string::npos);
    put(image, checksum, crc ^ 1, 4);
    CHECK(ifwi17HeaderInfo(image).find(", invalid, should be ") != std::string::npos);

    // A header size that runs past the region leaves the checksum unverified
    put(image, region + offsetof(IFWI_17_LAYOUT_HEADER, HeaderSize), 0xFFFF, 2);
    CHECK(ifwi17HeaderInfo(image).find(", not verified, header size is invalid") != std::string::npos);
}

TEST_SUITE_END();

}
