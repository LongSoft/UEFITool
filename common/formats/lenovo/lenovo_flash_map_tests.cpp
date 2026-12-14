/* lenovo_flash_map_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the parser of Lenovo's flash map.
 */

#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffsparser.h"
#include "../../parserinvariants.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "lenovo_flash_map.h"

TEST_SUITE_BEGIN("lenovo_flash_map");

TEST_CASE("Lenovo's flash map is a table with an item for every range")
{
    for (int i = 0; i < 4; i++) {
        CAPTURE(i);
        std::string map(0x1000, '\xFF');
        map.replace(0, 8, std::string("LADDR\0\0\0", 8));
        put(map, 8, 0x1000, 4);
        put(map, 12, 0x2000, 4);
        put(map, 16, 0x3000, 4);
        put(map, 20, 0, 4);
        if (i == 1) // Data behind the end of the list
            map[0x800] = 'x';
        if (i == 2) // No ranges
            map.replace(8, 16, std::string(16, '\xFF'));
        if (i == 3) // No end
            map.replace(8, 0xFF8, std::string(0xFF8, '\x11'));
        const UByteArray image = imageWithControllerFirmware("data" + map + "data");
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        const int items = i == 0 ? 1 : 0;
        REQUIRE(countItems(model, Types::DirectoryTable) == items);
        if (i != 0)
            continue;
        const UModelIndex index = firstItem(model, Types::DirectoryTable);
        CHECK(model.subtype(index) == Subtypes::LenovoFlashMap);
        CHECK(model.name(index) == UString("Lenovo flash map"));
        CHECK(model.fullSize(index) == 0x1000);
        CHECK(str(model.info(index)).find("Entry count: 2") != std::string::npos);
        REQUIRE(model.rowCount(index) == 3);
        const UModelIndex first = model.index(0, 0, index);
        CHECK(model.type(first) == Types::DirectoryTableEntry);
        CHECK(model.name(first) == UString("Flash range"));
        CHECK(str(model.info(first)).find("Range offset: 1000h\nRange size: 2000h (8192)") != std::string::npos);
        CHECK(str(model.info(model.index(1, 0, index))).find("Range offset: 3000h\nRange size: 0h (0)")
              != std::string::npos);
        CHECK(model.type(model.index(2, 0, index)) == Types::Padding);
    }
}

TEST_SUITE_END();
