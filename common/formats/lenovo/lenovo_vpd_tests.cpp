/* lenovo_vpd_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the parser of Lenovo's vital product data.
 */

#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffsparser.h"
#include "../../parserinvariants.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "lenovo_vpd.h"

TEST_SUITE_BEGIN("lenovo_vpd");

TEST_CASE("Lenovo's vital product data shows the IDs of the BIOS and of the controller firmware")
{
    for (int i = 0; i < 3; i++) {
        CAPTURE(i);
        std::string block(0x200, '\xFF');
        block.replace(0, 22, std::string("\xAA\x55VPD\0RESERVEN24ET59W ", 22));
        // Some blocks have two numbers in place of the ID
        const std::string id = i == 0 ? std::string("\x01\0\0\0\x01\0\0\0", 8) : std::string("N1AHT10W");
        block.replace(0x1A, 8, id);
        if (i == 2)
            block[6] = 'x';
        const UByteArray image = imageWithControllerFirmware("data" + block + "data");
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        const int items = i == 2 ? 0 : 1;
        REQUIRE(countItems(model, Types::VendorData) == items);
        if (i == 2)
            continue;
        const UModelIndex index = firstItem(model, Types::VendorData);
        CHECK(model.subtype(index) == Subtypes::LenovoVendorData);
        CHECK(model.name(index) == UString("Lenovo vital product data"));
        CHECK(model.text(index) == UString("N24ET59W"));
        CHECK(model.fullSize(index) == 0x200);
        CHECK(str(model.info(index)).find("BIOS ID: N24ET59W\n") != std::string::npos);
        CHECK((str(model.info(index)).find("Controller firmware ID: N1AHT10W\n") != std::string::npos)
              == (i == 1));
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("Lenovo's vital product data at the end of its data is shorter")
{
    std::string block(0x30, '\xFF');
    block.replace(0, 22, std::string("\xAA\x55VPD\0RESERVEHJET74WW\x01", 22));
    TreeModel model;
    FfsParser parser(&model);
    const UByteArray image = toBytes(ffsVolume(std::vector<std::string>(), 0x1000) + "data" + block);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    REQUIRE(countItems(model, Types::VendorData) == 1);
    CHECK(model.fullSize(firstItem(model, Types::VendorData)) == 0x30);
    CHECK(model.text(firstItem(model, Types::VendorData)) == UString("HJET74WW"));
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_SUITE_END();
