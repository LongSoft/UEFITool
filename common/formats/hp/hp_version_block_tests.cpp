/* hp_version_block_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the parser of HP's version block.
 */

#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffsparser.h"
#include "../../parserinvariants.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "hp_version_block.h"

TEST_SUITE_BEGIN("hp_version_block");

TEST_CASE("HP's block at the end of a volume shows the board and the version")
{
    for (int i = 0; i < 2; i++) {
        CAPTURE(i);
        const std::string block = std::string("$SIG0F.0A68PVI") + std::string(14, '\0') + std::string(4, '\xFF');
        // Some volumes have a signature in front of it
        const size_t signatureSize = i == 0 ? 0 : 0x100;
        const UByteArray image = volumeEndingWith(std::string(signatureSize, '\xA5') + block, 0);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK_FALSE(unknownVolumeData(parser));
        CHECK(ParserInvariants(&model).verify(image).empty());
        CHECK(countItems(model, Types::Padding) == i);
        REQUIRE(countItems(model, Types::VendorData) == 1);
        const UModelIndex index = firstItem(model, Types::VendorData);
        CHECK(model.type(model.parent(index)) == Types::Volume);
        CHECK(model.subtype(index) == Subtypes::HpVendorData);
        CHECK(model.name(index) == UString("HP version block"));
        CHECK(model.text(index) == UString("0F.0A"));
        CHECK(model.fullSize(index) == 0x20);
        CHECK(str(model.info(index)).find("Version: 0F.0A\nBoard ID: 68PVI\n") != std::string::npos);
    }
}

TEST_SUITE_END();
