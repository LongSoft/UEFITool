/* infineon_firmware_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Tests of the parser of the firmware of Infineon's USB-C controllers.
 */

#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffsparser.h"
#include "../../parserinvariants.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "infineon_firmware.h"

namespace {

TEST_SUITE_BEGIN("infineon_firmware");

// The footer of Infineon USB-C controller firmware
static std::string infineonFooter(const UINT32 start, const UINT32 size, const UINT32 index)
{
    std::string footer(0x5C, '\0');
    put(footer, 0, start + 0x500, 4);
    put(footer, 4, size - 0x500, 4);
    put(footer, 8, (start << 8) - 1, 4);
    put(footer, 12, start, 4);
    put(footer, 16, size, 4);
    put(footer, 20, index, 4);
    footer.replace(0x56, 6, "FI\x12\x34\x56\x78");
    return footer;
}

// Infineon USB-C controller firmware without the address in front and the footer behind it
static std::string infineonFirmware(const char* vendor, const size_t size)
{
    std::string firmware(size, '\x47');
    firmware.replace(0, 0x50, std::string(0x50, '\0'));
    firmware.replace(0, 8, std::string("FI\x03\0\0\x06\0\x05", 8));
    firmware.replace(0x28, 4, "CSDP");
    firmware.replace(0x34, std::string(vendor).size(), vendor);
    return firmware;
}

TEST_CASE("Infineon USB-C controller firmware ends with its footer")
{
    const std::string start = bytesOfHex("00180000");
    const std::string firmware = infineonFirmware("Infineon", 0x1000 - 4);
    for (int i = 0; i < 3; i++) {
        CAPTURE(i);
        std::string file = start + firmware + std::string(0x324, '\x21');
        // The footer of other firmware doesn't count
        const int footerStart = i == 1 ? 0x1900 : 0x1800;
        file += infineonFooter(footerStart, 0x1000, 0);
        const std::string before = i == 2 ? start + firmware : std::string();
        const UByteArray image = imageWithControllerFirmware(before + file);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        const int items = i == 1 ? 0 : 1;
        REQUIRE(countItems(model, Types::UsbcControllerFirmware) == items);
        CHECK(ParserInvariants(&model).verify(image).empty());
        if (i == 1)
            continue;
        const UModelIndex item = firstItem(model, Types::UsbcControllerFirmware);
        CHECK(model.subtype(item) == Subtypes::InfineonControllerFirmware);
        CHECK(model.name(item) == UString("Infineon USB-C controller firmware"));
        CHECK(model.text(item).isEmpty());
        CHECK(model.base(item) == before.size());
        CHECK(model.bodySize(item) == 0x1324);
        CHECK(model.tailSize(item) == 0x5C);
        CHECK(str(model.info(item))
                  .find("Vendor: Infineon\nStart address: 1800h\nCode size: B00h (2816)\n"
                        "Firmware size: 1000h (4096)\nFirmware index: 0")
              != std::string::npos);
    }
}

TEST_CASE("A flash image of an Infineon USB-C controller shows its two firmwares and ends with their footers")
{
    std::string block(0x20000, '\0');
    block.replace(0, 0x100, std::string(0x100, '\x20'));
    const std::string first = infineonFirmware("Infineon", 0x6338);
    const std::string second = infineonFirmware("Framework", 0x13A34);
    block.replace(0x200, first.size(), first);
    block.replace(0x6700, second.size(), second);
    block.replace(0x20000 - 0x180, 0x5C, infineonFooter(0x6700, 0x13A34, 1));
    block.replace(0x20000 - 0x80, 0x5C, infineonFooter(0x200, 0x6338, 0));
    const UByteArray image = imageWithControllerFirmware(std::string(0x1000, '\x11') + block);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex item = firstItem(model, Types::UsbcControllerFirmware);
    REQUIRE(item.isValid());
    CHECK(model.name(item) == UString("Infineon USB-C controller flash"));
    CHECK(model.text(item).isEmpty());
    CHECK(str(model.info(item)).find("Vendor: Framework") != std::string::npos);
    CHECK(model.base(item) == 0x1000);
    CHECK(model.bodySize(item) == 0x20000 - 0x180);
    CHECK(model.tailSize(item) == 0x180);
    const char* const names[] = { "Boot code", "Infineon USB-C controller firmware", "Padding",
                                  "Infineon USB-C controller firmware", "Padding" };
    REQUIRE(model.rowCount(item) == 5);
    for (int i = 0; i < 5; i++)
        CHECK(model.name(model.index(i, 0, item)) == UString(names[i]));
    CHECK(model.bodySize(model.index(0, 0, item)) == 0x200);
    CHECK(model.bodySize(model.index(3, 0, item)) == 0x13A34);
    CHECK(model.text(model.index(3, 0, item)).isEmpty());
    // Each firmware has the fields of its own footer
    CHECK(str(model.info(model.index(1, 0, item)))
              .find("Vendor: Infineon\nStart address: 200h\nCode size: 5E38h (24120)\n"
                    "Firmware size: 6338h (25400)\nFirmware index: 0")
          != std::string::npos);
    CHECK(str(model.info(model.index(3, 0, item)))
              .find("Vendor: Framework\nStart address: 6700h\nCode size: 13534h (79156)\n"
                    "Firmware size: 13A34h (80436)\nFirmware index: 1")
          != std::string::npos);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_SUITE_END();

}
