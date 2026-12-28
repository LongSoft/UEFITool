/* controller_firmware_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Tests of what the parsers of controller firmware share.
 */

#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffsparser.h"
#include "../../parserinvariants.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "controller_firmware.h"

namespace {

TEST_SUITE_BEGIN("controller_firmware");

TEST_CASE("The texts in SMSC controller firmware tell its kind, chip and compile date")
{
    std::string firmware = smscControllerFirmware();
    const std::string code =
        std::string("**EC ") + '\0' + "Jul 14 2026" + '\0' + "\nCompile time: %s" + '\0' + "MEC1322";
    firmware.replace(0x250, code.size(), code);
    const UByteArray image = toBytes(ffsVolume(std::vector<std::string>(), 0x1000) + firmware);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex item = firstItem(model, Types::EmbeddedControllerFirmware);
    REQUIRE(item.isValid());
    CHECK(model.subtype(item) == Subtypes::SmscControllerFirmware);
    CHECK(model.text(item) == UString("MEC1322"));
    CHECK(str(model.info(item))
              .find("Flags: 020300h\nKind: Embedded controller\n"
                    "Chip: Microchip MEC1322\nCompile date: Jul 14 2026\nLoad address")
          != std::string::npos);
}

TEST_CASE("Every kind of controller has an item type of its own, and its vendor is the subtype")
{
    const struct {
        UINT8 type;
        const char* name;
    } kinds[] = {
        { Types::ControllerFirmware, "Controller firmware" },
        { Types::EmbeddedControllerFirmware, "Embedded controller firmware" },
        { Types::SuperIoFirmware, "Super I/O firmware" },
        { Types::KeyboardControllerFirmware, "Keyboard controller firmware" },
        { Types::UsbControllerFirmware, "USB controller firmware" },
        { Types::UsbcControllerFirmware, "USB-C controller firmware" },
        { Types::ThunderboltFirmware, "Thunderbolt controller firmware" },
        { Types::ChipsetFirmware, "Chipset firmware" },
        { Types::PowerUnitFirmware, "Power unit firmware" },
    };
    for (size_t i = 0; i < sizeof(kinds) / sizeof(kinds[0]); i++) {
        CAPTURE(i);
        CHECK(isControllerFirmware(kinds[i].type));
        CHECK(str(itemTypeToUString(kinds[i].type)) == kinds[i].name);
        CHECK(str(itemSubtypeToUString(kinds[i].type, Subtypes::IteControllerFirmware)) == "ITE");
        CHECK(str(itemSubtypeToUString(kinds[i].type, Subtypes::ControllerFirmwareLoader)) == "Loader");
    }
    CHECK(!isControllerFirmware(Types::ControllerDirectory));
    CHECK(!isControllerFirmware(Types::Padding));
}

TEST_SUITE_END();
}
