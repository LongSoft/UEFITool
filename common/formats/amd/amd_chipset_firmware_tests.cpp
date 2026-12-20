/* amd_chipset_firmware_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Tests of the parsers of the firmware of AMD's chipsets and of the controllers in them.
 */

#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffsparser.h"
#include "../../parserinvariants.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "amd_chipset_firmware.h"

namespace {

TEST_SUITE_BEGIN("amd_chipset_firmware");

// Firmware of AMD's desktop chipsets. In the larger form 40h bytes behind the code are not in the checksum
static std::string promontoryFirmware(const bool large)
{
    const size_t codeSize = large ? 0x20000 : 0x1C000;
    const int tailSize = large ? 0x40 : 0;
    std::string firmware(12 + codeSize + tailSize, '\x5A');
    firmware.replace(0, 4, "_PT_");
    put(firmware, 4, firmware.size(), 4);
    firmware.replace(0x8C, 3, "\x21\x04\x28");
    const char* firmwareName = large ? "3328A_FW" : "3306B_FW";
    firmware.replace(0x93, 8, firmwareName);
    put(firmware, 8, sumOfBytes(firmware, 12, codeSize), 4);
    return firmware;
}

// AMD xHCI firmware whose second signature stands at the offset the first one is followed by
static std::string xhciFirmware(const UINT16 signatureOffset, const UINT16 codeSize)
{
    std::string firmware(0x10 + signatureOffset + codeSize, '\x5A');
    firmware.replace(0, 2, "\xAA\x55");
    put(firmware, 2, signatureOffset, 2);
    put(firmware, 8, codeSize, 2);
    firmware.replace(signatureOffset, 6, "\x69\x04\x6E\xC3\x6F\xC9");
    return firmware;
}

TEST_CASE("AMD IMC firmware is found by the marker in it")
{
    for (int i = 0; i < 4; i++) {
        CAPTURE(i);
        std::string firmware(0x10000, '\x5A');
        const std::string marker = std::string("_AMD_IMC_C\0\0KABINI 2013-02-01  Revision: 1.0.3 \0", 48);
        firmware.replace(0x2000, marker.size(), marker);
        firmware[0x200A] = (char)(0x100 - (UINT8)sumOfBytes(firmware, 0, firmware.size()));
        if (i == 1)
            firmware[0x9000] ^= 1;
        else if (i == 2)
            firmware[0x2007] = 'X'; // In the marker
        else if (i == 3)
            firmware.erase(0, 0x10); // The marker stands too close to the start of the area
        UByteArray image;
        if (i == 3)
            image = imageWithControllerFirmware(firmware);
        else
            image = imageWithControllerFirmware(std::string(0x41, '\x11') + firmware + std::string(0x20, '\x22'));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        const int items = i < 2 ? 1 : 0;
        REQUIRE(countItems(model, Types::EmbeddedControllerFirmware) == items);
        CHECK(hasMessage(parser, "AMD IMC firmware checksum is invalid") == (i == 1));
        if (i >= 2)
            continue;
        const UModelIndex item = firstItem(model, Types::EmbeddedControllerFirmware);
        CHECK(model.subtype(item) == Subtypes::AmdControllerFirmware);
        CHECK(str(model.name(item)) == "AMD IMC firmware");
        CHECK(str(model.text(item)) == "KABINI 1.0.3");
        CHECK(model.base(item) == 0x41);
        CHECK(model.bodySize(item) == 0x10000);
        const char* checksumResult = i == 0 ? "valid" : "invalid";
        CHECK(
            str(model.info(item))
                .find(std::string("Chip: KABINI\nDate: 2013-02-01\nRevision: 1.0.3\nChecksum: ") + checksumResult)
            != std::string::npos);
    }
}

TEST_CASE("AMD Promontory firmware is checked by its size, chip and checksum")
{
    for (int i = 0; i < 5; i++) {
        CAPTURE(i);
        std::string firmware = promontoryFirmware(i == 1);
        if (i == 2)
            firmware[0x9000] ^= 1;
        else if (i == 3)
            firmware[0x93] = '\0'; // In the name of the chip
        else if (i == 4)
            firmware[4] ^= 1; // In the size
        const UByteArray image =
            imageWithControllerFirmware(std::string(0x41, '\x11') + firmware + std::string(0x20, '\x22'));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        const int items = i < 3 ? 1 : 0;
        REQUIRE(countItems(model, Types::ChipsetFirmware) == items);
        CHECK(hasMessage(parser, "AMD Promontory firmware checksum is invalid") == (i == 2));
        if (i >= 3)
            continue;
        const UModelIndex item = firstItem(model, Types::ChipsetFirmware);
        CHECK(model.subtype(item) == Subtypes::AmdControllerFirmware);
        CHECK(str(model.name(item)) == "AMD Promontory firmware");
        const char* chipName = i == 1 ? "3328A" : "3306B";
        CHECK(str(model.text(item)) == chipName);
        CHECK(model.bodySize(item) == firmware.size());
        const std::string info = str(model.info(item));
        const char* chipInfo;
        if (i == 1)
            chipInfo = "Chip: 3328A\nDate: 28.04.2021\nChecksum: ";
        else
            chipInfo = "Chip: 3306B\nDate: 28.04.2021\nChecksum: ";
        CHECK(info.find(chipInfo) != std::string::npos);
        const char* checksumText = i == 2 ? "h, invalid" : "h, valid";
        CHECK((info.find(checksumText) != std::string::npos));
    }
}

TEST_CASE("AMD xHCI firmware is one part, or 8000h bytes of another part and that one")
{
    std::string first(0x8000, '\x33');
    put(first, 0, 0x00F80780, 4);
    std::string other = first;
    other[0] = '\x81';
    std::string broken = xhciFirmware(0x0E, 0x300);
    broken[0x12] ^= 1; // In the second signature
    const struct {
        std::string data;
        size_t size; // 0 for no item
        const char* info;
    } cases[] = {
        { xhciFirmware(0x0E, 0x300), 0x31E, "Number of parts: 1\nCode size: 300h (768)" },
        { xhciFirmware(0x18, 0x400), 0x428, "Number of parts: 1\nCode size: 400h (1024)" },
        { first + xhciFirmware(0x18, 0x400), 0x8428, "Number of parts: 2\nCode size: 400h (1024)" },
        { first + xhciFirmware(0x0E, 0x300), 0x831E, "Number of parts: 2\nCode size: 300h (768)" },
        { other + xhciFirmware(0x0E, 0x300), 0x31E, "Number of parts: 1\nCode size: 300h (768)" },
        { broken, 0, "" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const UByteArray image =
            imageWithControllerFirmware(std::string(0x41, '\x11') + cases[i].data + std::string(0x20, '\x22'));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        const int items = cases[i].size != 0 ? 1 : 0;
        REQUIRE(countItems(model, Types::UsbControllerFirmware) == items);
        if (cases[i].size == 0)
            continue;
        const UModelIndex item = firstItem(model, Types::UsbControllerFirmware);
        CHECK(model.subtype(item) == Subtypes::AmdControllerFirmware);
        CHECK(str(model.name(item)) == "AMD xHCI firmware");
        CHECK(model.bodySize(item) == cases[i].size);
        CHECK(model.base(item) == 0x41 + cases[i].data.size() - cases[i].size);
        CHECK(str(model.info(item)).find(cases[i].info) != std::string::npos);
    }
}

TEST_SUITE_END();

}
