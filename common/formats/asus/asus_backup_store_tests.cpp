/* asus_backup_store_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the parser of ASUS's backup store.
 */

#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffsparser.h"
#include "../../parserinvariants.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "asus_backup_store.h"

TEST_SUITE_BEGIN("asus_backup_store");

TEST_CASE("Nothing from ASUS's backup store, which holds serial numbers, gets into the texts")
{
    std::string block(0x1000, '\xFF');
    block.replace(0, 24, "ASUSBKP$SIFSSERIALNUMBER");
    const UByteArray image = imageWithControllerFirmware("data" + block + "data");
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    REQUIRE(countItems(model, Types::VendorData) == 1);
    const UModelIndex index = firstItem(model, Types::VendorData);
    CHECK(model.subtype(index) == Subtypes::AsusVendorData);
    CHECK(model.name(index) == UString("ASUS backup store"));
    CHECK(model.text(index).isEmpty());
    CHECK(model.fullSize(index) == 0x1000);
    CHECK(str(model.info(index)).find("SERIAL") == std::string::npos);
    CHECK(str(parser.getSecurityInfo()).find("SERIAL") == std::string::npos);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_SUITE_END();
