/* dell_record_table_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the parser of Dell's record tables.
 */

#include <string>
#include <utility>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffsparser.h"
#include "../../parserinvariants.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "dell_record_table.h"

TEST_SUITE_BEGIN("dell_record_table");

TEST_CASE("Dell's record table is an item of the volume whose GUID it holds")
{
    // The table stands right behind the header of the volume
    std::string table(0x7E, '\0');
    put(table, 0x0C, 1, 4);
    table.replace(0x3E, 16, "\x96\x82\x21\x41\x80\xCE\xFC\x41\xBD\xF3\x00\x1C\xBD\x03\x95\xC7", 16);
    put(table, 0x5E, 0xA000F6, 4);
    put(table, 0x62, 0x60, 4);
    put(table, 0x6E, 1, 2);
    put(table, 0x72, 2, 2);
    table += std::string(0x60, '\x11');
    std::string wrongCount = table;
    put(wrongCount, 0x72, 3, 2);

    const struct {
        std::string block;
        const char* info; // NULL when there is no item
    } cases[] = {
        { table, "Volume GUID: 41218296-CE80-41FC-BDF3-001CBD0395C7\nRecord offset: A000F6h\nRecord count: 2\n" },
        { wrongCount, NULL },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const std::vector<std::pair<UINT32, std::string>> blocks(1, std::make_pair(0x48, cases[i].block));
        const UByteArray image = toBytes(dellVolume(blocks));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        const bool found = cases[i].info != NULL;
        CHECK(unknownVolumeData(parser) == !found);
        const UModelIndex index = firstItem(model, Types::VendorData);
        REQUIRE(index.isValid() == found);
        if (!found)
            continue;
        CHECK_FALSE(hasMessage(parser, "File header parsing failed"));
        CHECK(model.subtype(index) == Subtypes::DellVendorData);
        CHECK(model.name(index) == UString("Dell record table"));
        CHECK(model.base(index) == 0x48);
        CHECK(model.fullSize(index) == cases[i].block.size());
        CHECK(str(model.info(index)).find(cases[i].info) != std::string::npos);
    }
}

TEST_SUITE_END();
