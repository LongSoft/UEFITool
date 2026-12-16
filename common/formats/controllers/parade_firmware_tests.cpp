/* parade_firmware_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Tests of the parser of the firmware of Parade's USB4 retimers.
 */

#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffsparser.h"
#include "../../parserinvariants.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "parade_firmware.h"

namespace {

TEST_SUITE_BEGIN("parade_firmware");

TEST_CASE("Parade retimer firmware is found by the texts behind its code")
{
    for (int i = 0; i < 3; i++) {
        CAPTURE(i);
        std::string firmware(0xE000, '\xFF');
        firmware.replace(0, 8, "\x78\xFF\xE4\xF6\xD8\xFD\x90\x08");
        firmware.replace(0x7000, 8,
                         std::string("\x55\xAA\x01\x1F"
                                     "AMD\0",
                                     8));
        firmware.replace(0x701F, 22, std::string("With Bootloader 1.0.1\0", 22));
        firmware.replace(0x703D, 44, std::string("PS8830 retimer only generic project 20211025\0", 44));
        firmware[0x703D + 44] = '\0';
        if (i == 1)
            firmware[0] = '\x79'; // Other code
        else if (i == 2)
            firmware[0x703D] = 'X'; // Another chip
        TreeModel model;
        FfsParser parser(&model);
        const UModelIndex item = parseOneController(model, parser, firmware, Types::UsbcControllerFirmware);
        REQUIRE(item.isValid() == (i == 0));
        if (i != 0)
            continue;
        CHECK(model.subtype(item) == Subtypes::ParadeControllerFirmware);
        CHECK(str(model.name(item)) == "Parade USB4 retimer firmware");
        CHECK(str(model.text(item)) == "PS8830");
        CHECK(model.bodySize(item) == 0xE000);
        CHECK(str(model.info(item))
                  .find("Chip: PS8830\nCustomer: AMD\nLoader: With Bootloader 1.0.1\n"
                        "Project: PS8830 retimer only generic project 20211025")
              != std::string::npos);
    }
}

TEST_SUITE_END();

}
