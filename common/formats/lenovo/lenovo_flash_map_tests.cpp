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

#include <cstddef>
#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffsparser.h"
#include "../../parserinvariants.h"
#include "../../records.h"
#include "../../resolver.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "lenovo_flash_map.h"

namespace {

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
        REQUIRE(countItems(model, Types::LenovoFlashMap) == items);
        if (i != 0)
            continue;
        const UModelIndex index = firstItem(model, Types::LenovoFlashMap);
        CHECK(model.name(index) == UString("Lenovo flash map"));
        CHECK(model.fullSize(index) == 0x1000);
        CHECK(str(model.info(index)).find("Entry count: 2") != std::string::npos);
        REQUIRE(model.rowCount(index) == 3);
        const UModelIndex first = model.index(0, 0, index);
        CHECK(model.type(first) == Types::LenovoFlashMapEntry);
        CHECK(model.name(first) == UString("Flash range"));
        CHECK(str(model.info(first)).find("Range offset: 1000h\nRange size: 2000h (8192)") != std::string::npos);
        CHECK(str(model.info(model.index(1, 0, index))).find("Range offset: 3000h\nRange size: 0h (0)")
              != std::string::npos);
        CHECK(model.type(model.index(2, 0, index)) == Types::Padding);

        // Outside an AMD image the opened image needn't start where the flash does
        CHECK(referencesOf(model, first).empty());
    }
}

TEST_CASE("In an AMD image, the ranges of Lenovo's flash map are references to the flash")
{
    // A 256 KB AMD image with its PSP directory at 21000h, and a map at 30000h whose first range starts there
    std::string bytes(0x40000, '\xFF');
    placeAmdDirectories(bytes, std::vector<std::string>());
    std::string map(0x1000, '\xFF');
    map.replace(0, 8, std::string("LADDR\0\0\0", 8));
    put(map, 8, 0x21000, 4);
    put(map, 12, 0x1000, 4);
    bytes.replace(0x30000, map.size(), map);
    const UByteArray image = toBytes(bytes);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(image).empty());
    const UModelIndex index = firstItem(model, Types::LenovoFlashMap);
    REQUIRE(index.isValid());
    const UModelIndex entry = model.index(0, 0, index);
    const std::vector<REFERENCE_RECORD> references = referencesOf(model, entry);
    REQUIRE(references.size() == 1);
    CHECK(references[0].field == offsetof(LENOVO_FLASH_RANGE, Offset));
    CHECK(references[0].width == 4);
    CHECK(references[0].encoding == ReferenceEncodings::AmdPhysicalAddress);
    CHECK(references[0].value == 0x21000);
    CHECK(references[0].notFound == 0);
    ReferenceTarget target;
    REQUIRE(resolveReference(&model, entry, references[0], target));
    CHECK(model.base(target.item) + target.offset == 0x21000);
    CHECK(model.type(target.item) == Types::DirectoryTable);
}

TEST_SUITE_END();

}
