/* smsc_keyboard_firmware_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Tests of the parser of SMSC's firmware of keyboard controllers.
 */

#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffsparser.h"
#include "../../parserinvariants.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "smsc_keyboard_firmware.h"

namespace {

TEST_SUITE_BEGIN("smsc_keyboard_firmware");

// SMSC keyboard controller firmware: the size of the code and the sum of its bytes in front of the code
static std::string smscKeyboardFirmware(const std::string & start, const size_t size)
{
    const std::string code = start + std::string(size - start.size(), '\x9B');
    std::string firmware(4, '\0');
    put(firmware, 0, size, 2);
    put(firmware, 2, sumOfBytes(code, 0, size) & 0xFFFF, 2);
    return firmware + code;
}

static std::string smscKeyboardMainFirmware()
{
    std::string start = bytesOfHex("02005E020BA2000000000002");
    start += bytesOfHex("0BE80000000000020CA300000000000208270000000000020828000000000002");
    start += std::string(0x40, '\x22') + "09/02/09 patek    Copyright 2003 - 2008 by Hewlett-Packard Company";
    return smscKeyboardFirmware(start, 0xFB5C);
}

static const char smscKeyboardLoaderStart[] = "02FF1000000000000000000000000000";

static const char smscKeyboardSamsungStart[] = "75816F12F819E4F8907F1DE030E20280";

TEST_CASE("The two blocks of SMSC keyboard controller firmware in HP laptops are items")
{
    const std::string loader = smscKeyboardFirmware(bytesOfHex(smscKeyboardLoaderStart), 0x7FC);
    const UByteArray image =
        imageWithControllerFirmware(std::string(0x100, '\x11') + loader + "data" + smscKeyboardMainFirmware());
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    REQUIRE(countItems(model, Types::KeyboardControllerFirmware) == 2);
    const UModelIndex first = firstItem(model, Types::KeyboardControllerFirmware);
    CHECK(model.subtype(first) == Subtypes::SmscControllerFirmware);
    CHECK(model.name(first) == UString("SMSC keyboard controller firmware"));
    CHECK(model.text(first).isEmpty());
    CHECK(model.base(first) == 0x100);
    CHECK(model.headerSize(first) == 4);
    CHECK(model.bodySize(first) == 0x7FC);
    CHECK(str(model.info(first)).find("Code size: 7FCh (2044)\nCode checksum: ") != std::string::npos);
    const UModelIndex second = model.index(first.row() + 2, 0, first.parent());
    CHECK(model.name(second) == UString("SMSC keyboard controller firmware"));
    CHECK(model.text(second) == UString("patek"));
    CHECK(model.bodySize(second) == 0xFB5C);
    CHECK(str(model.info(second))
              .find("Project: patek\nBuild date: 02.09.2009\nCode size: FB5Ch (64348)\nCode checksum: ")
          != std::string::npos);
    CHECK(str(model.info(second)).find("h, valid") != std::string::npos);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("SMSC keyboard controller firmware in Samsung laptops takes 64 KB")
{
    std::string firmware = smscKeyboardFirmware(bytesOfHex(smscKeyboardSamsungStart), 0x5DC);
    firmware += std::string(0x1000 - firmware.size(), '\xFF') + "SMCMEC5004Sx" + std::string(0xF000 - 12, '\x3A');
    const UByteArray image = imageWithControllerFirmware(firmware + "data");
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    REQUIRE(countItems(model, Types::KeyboardControllerFirmware) == 1);
    const UModelIndex item = firstItem(model, Types::KeyboardControllerFirmware);
    CHECK(model.subtype(item) == Subtypes::SmscControllerFirmware);
    CHECK(model.name(item) == UString("SMSC keyboard controller firmware"));
    CHECK(model.text(item) == UString("MEC5004"));
    CHECK(model.headerSize(item) == 4);
    CHECK(model.bodySize(item) == 0xFFFC);
    CHECK(str(model.info(item)).find("Chip: SMSC MEC5004\nStart code size: 5DCh (1500)\nStart code checksum: ")
          != std::string::npos);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("SMSC keyboard controller firmware stays padding when its sum or the rest is wrong")
{
    std::string cases[5];
    cases[0] = smscKeyboardFirmware(bytesOfHex(smscKeyboardLoaderStart), 0x7FC);
    cases[0][0x400] ^= 1;
    cases[1] = smscKeyboardFirmware(bytesOfHex(smscKeyboardLoaderStart), 0x7FB);
    cases[2] = smscKeyboardFirmware(bytesOfHex(smscKeyboardSamsungStart), 0x5DC); // Less than 64 KB behind it
    cases[3] = smscKeyboardMainFirmware();
    cases[3][4 + 0x13] ^= 1; // No interrupt vector
    cases[4] = smscKeyboardMainFirmware();
    cases[4][0x1000] ^= 1;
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
