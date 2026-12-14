/* sony_picture_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the parser of Sony's picture data.
 */

#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffsparser.h"
#include "../../parserinvariants.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "sony_picture.h"

TEST_SUITE_BEGIN("sony_picture");

TEST_CASE("Sony's picture data at the end of a volume has a checksum")
{
    for (int i = 0; i < 2; i++) {
        CAPTURE(i);
        std::string block = std::string("$AI0\x40\0\0\0\x1A\0\x01\0\0\0\0\0", 16)
            + std::string("\x28\0\0\0\xD8\x5C\x9B\0", 8)
            + std::string(0x28, '\x77');
        UINT8 sum = 0;
        for (size_t k = 0; k < block.size(); k++)
            sum = (UINT8)(sum + (UINT8)block[k]);
        block[15] = (char)(0U - sum - (UINT8)i);
        const UByteArray image = volumeEndingWith(block, 0x100);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK_FALSE(unknownVolumeData(parser));
        CHECK(ParserInvariants(&model).verify(image).empty());
        REQUIRE(countItems(model, Types::VendorData) == 1);
        const UModelIndex index = firstItem(model, Types::VendorData);
        CHECK(model.subtype(index) == Subtypes::SonyVendorData);
        CHECK(model.name(index) == UString("Sony picture data"));
        CHECK(model.fullSize(index) == 0x40);
        const std::string info = str(model.info(index));
        CHECK(info.find("Uncompressed size: 9B5CD8h (10181848)\n") != std::string::npos);
        CHECK((info.find(", valid\n") != std::string::npos) == (i == 0));
        CHECK(hasMessage(parser, "Sony picture data checksum is invalid") == (i == 1));
    }
}

TEST_SUITE_END();
