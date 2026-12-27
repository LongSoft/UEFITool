/* insyde_keyboard_firmware_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Tests of the parser of the firmware of keyboard controllers.
 */

#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffsparser.h"
#include "../../parserinvariants.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "insyde_keyboard_firmware.h"

namespace {

TEST_SUITE_BEGIN("insyde_keyboard_firmware");

// Keyboard controller firmware: a header with the size of the code in words and byte sums of the header and the
// code, and the code from 100h on
static std::string keyboardFirmware(const UINT32 id, const std::string & texts, const std::string & code)
{
    std::string firmware(0x100, '\0');
    put(firmware, 0, id, 4);
    put(firmware, 4, 0x4E, 4);
    put(firmware, 0x14, 0x20100, 4);
    put(firmware, 0x18, code.size() / 2, 4);
    put(firmware, 0x40, sumOfBytes(firmware, 0, 0x40), 4);
    put(firmware, 0x44, sumOfBytes(code, 0, code.size()), 4);
    firmware.replace(0x50, texts.size(), texts);
    return firmware + code;
}

// The second block of Insyde's firmware: the byte at 12h makes its bytes from 8h on sum to zero up to the stated
// size, and some tables stand behind it
static std::string insydeKeyboardFirmware(const size_t size, const size_t tables)
{
    std::string firmware(size, '\x21');
    firmware.replace(0, 4, std::string("IN\0\0", 4));
    put(firmware, 8, 0, 2);
    put(firmware, 10, size, 4);
    put(firmware, 0x10, 1, 2);
    put(firmware, 0x14, 4, 2);
    firmware.replace(0x48, 21, "Insyde Software Corp.");
    put(firmware, 0x12, 0, 2);
    firmware[0x12] = (char)(0x100 - (UINT8)sumOfBytes(firmware, 8, size - 8));
    return firmware + std::string(tables, '\x42');
}

TEST_CASE("Keyboard controller firmware is an item with the size its header states")
{
    const std::string texts = std::string("$ML0W.02.ML$\0\0\0\0", 16) + "0W.02ML.01.05 ";
    const std::string code = std::string(0x1000, '\x35') + "Insyde Software Corp." + std::string(11, '\x35');
    for (int i = 0; i < 4; i++) {
        CAPTURE(i);
        const bool insyde = i % 2 == 0;
        const UINT32 ids[] = { 0x1678, 0x8761, 0xF1008761, 0x8761 };
        const std::string firmwareTexts = insyde ? texts : "";
        const std::string firmwareCode = insyde ? code : std::string(0x1000, '\x35');
        std::string firmware = keyboardFirmware(ids[i], firmwareTexts, firmwareCode);
        if (i == 3)
            firmware[0x200] = '\x36';
        const UByteArray image = imageWithControllerFirmware(std::string(0x40, '\x11') + firmware + "data");
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        REQUIRE(countItems(model, Types::KeyboardControllerFirmware) == 1);
        const UModelIndex item = firstItem(model, Types::KeyboardControllerFirmware);
        const UINT8 vendor = insyde ? Subtypes::InsydeControllerFirmware : Subtypes::UnknownControllerFirmware;
        CHECK(model.subtype(item) == vendor);
        CHECK(model.name(item) == UString("Keyboard controller firmware"));
        const char* versionText = insyde ? "0W.02ML.01.05" : "";
        CHECK(model.text(item) == UString(versionText));
        CHECK(model.base(item) == 0x40);
        CHECK(model.headerSize(item) == 0x100);
        CHECK(model.bodySize(item) == firmware.size() - 0x100);
        const std::string info = str(model.info(item));
        CHECK((info.find("Vendor: Insyde\nProject: ML0W.02.ML\nVersion: 0W.02ML.01.05\n") != std::string::npos)
              == insyde);
        CHECK(info.find(str(usprintf("Header ID: %Xh\nFlags: 4Eh\n", ids[i]))) != std::string::npos);
        const char* checksumText = i == 3 ? ", invalid, should be 35001h" : ", valid";
        CHECK(info.find(checksumText) != std::string::npos);
        CHECK(hasMessage(parser, "Keyboard controller firmware code checksum is invalid") == (i == 3));
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("The second block of Insyde's keyboard controller firmware is an item with the tables behind it")
{
    const std::string first = keyboardFirmware(0x1678, "", std::string(0x1000, '\x35'));
    for (int i = 0; i < 4; i++) {
        CAPTURE(i);
        // Without blank bytes behind them, nothing tells where the tables end
        const int tablesSize = i == 1 ? 0 : 0x321;
        std::string second = insydeKeyboardFirmware(0x1234, tablesSize);
        if (i == 2)
            second[0x1000] = '\x22';
        const std::string rest = i == 3 ? std::string(0x3000, '\x42') : std::string(0x1000, '\xFF');
        const UByteArray image = imageWithControllerFirmware(first + second + rest);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        REQUIRE(countItems(model, Types::KeyboardControllerFirmware) == 2);
        const UModelIndex before = firstItem(model, Types::KeyboardControllerFirmware);
        const UModelIndex item = model.index(before.row() + 1, 0, before.parent());
        CHECK(model.subtype(item) == Subtypes::InsydeControllerFirmware);
        CHECK(model.name(item) == UString("Keyboard controller firmware"));
        CHECK(model.text(item).isEmpty());
        CHECK(str(model.info(item)).find("Vendor: Insyde\n") != std::string::npos);
        CHECK(model.base(item) == first.size());
        const size_t bodySize = i == 3 ? 0x1234 : second.size();
        CHECK(model.bodySize(item) == bodySize);
        const char* checksumResult = i == 2 ? "91h, invalid, should be 90h" : "91h, valid";
        CHECK(str(model.info(item))
                  .find(std::string("Vendor: Insyde\nChecked size: 1234h (4660)\nChecksum: ") + checksumResult)
              != std::string::npos);
        CHECK(hasMessage(parser, "Keyboard controller firmware checksum is invalid") == (i == 2));
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("The ID of keyboard controller firmware alone makes no item")
{
    std::string cases[5];
    for (int i = 0; i < 5; i++)
        cases[i] = keyboardFirmware(0x1678, "", std::string(0x1000, '\x35'));
    cases[0][0x41] = '\x7F';              // The header's sum is wrong
    cases[1] = cases[1].substr(0, 0x900); // The code doesn't fit
    cases[2] = keyboardFirmware(0x8761, "", "");
    cases[3] = insydeKeyboardFirmware(0x1234, 0);
    cases[3][0x10] = '\x02'; // Another field than in the real ones
    cases[4] = insydeKeyboardFirmware(0x1234, 0).substr(0, 0x900);
    for (int i = 0; i < 5; i++) {
        CAPTURE(i);
        const UByteArray image = toBytes(ffsVolume(std::vector<std::string>(), 0x1000) + cases[i]);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(countItems(model, Types::KeyboardControllerFirmware) == 0);
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_SUITE_END();

}
