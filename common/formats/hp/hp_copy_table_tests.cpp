/* hp_copy_table_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the parser of HP's copy difference tables.
 */

#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffsparser.h"
#include "../../parsercontext.h"
#include "../../parserinvariants.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "hp_copy_table.h"

namespace {

TEST_SUITE_BEGIN("hp_copy_table");

// HP's table of the places where the second copy of 12000h bytes differs from the first: the one at 8 by one byte,
// 248 more by two bytes, each 8 bytes on, and the one that ends the copy
static std::string hpDifferenceTable(const int steps = 248, const std::string & bytes = "\x35",
                                     const std::string & moreCodes = "", const UINT32 last = 0x11FFD)
{
    std::string table("\0\x01\0\0\0", 5);
    table[1] = (char)bytes.size();
    table += bytes + std::string("\x01\0\0\0\x30\x01", 6) + "\x08" + moreCodes + std::string(steps, '\x18');
    std::string rest("\x70\0\0\0\0", 5);
    put(rest, 1, last - 8 * (steps + 1), 4);
    return table + rest + "\xFF";
}

TEST_CASE("HP's table of the differences between the two BIOS copies is an item that compares them")
{
    std::string first;
    for (UINT32 i = 0; i < 0x12000; i++)
        first += (char)(i * 7 + i / 0x100);
    std::string second = first;
    second[8] = (char)(second[8] + 0x35);
    for (size_t place = 0x10; place <= 0x11FFD; place = place == 0x7C8 ? 0x11FFD : place + 8) {
        const UINT32 value = (UINT8)first[place] + (UINT8)first[place + 1] * 0x100 + 0x130;
        put(second, place, value & 0xFFFF, 2);
    }
    std::string changed = second;
    changed[0x1234] = (char)~changed[0x1234];
    std::string changedMore = changed;
    changedMore[0x1235] = (char)~changedMore[0x1235];
    const std::string table = hpDifferenceTable();
    // The place at 8 twice more, with the differences 1 and 2, the second of which takes back the first
    const std::string more = hpDifferenceTable(248, "\x35\x01\xFF", std::string("\x21\0\x22\0", 4));
    std::string unused = table;
    unused[12] = '\x18'; // No place has the one-byte difference

    const struct {
        std::string table;
        std::string second;
        const char* result; // NULL when there is no item
    } cases[] = {
        { table, second, "Copies match: yes" },
        { more, second, "Copies match: yes" },
        { table, changed, "Copies match: no, 1 byte differs, first at 1234h" },
        { table, changedMore, "Copies match: no, 2 bytes differ, first at 1234h" },
        { table, std::string(0x12000, 'x'), "Copies: not compared, the two copies weren't found" },
        { hpDifferenceTable(248, "\x35\x01"), second, NULL }, // The second one has no place
        { unused, second, NULL },
        { hpDifferenceTable(190), second, NULL },                     // Too few places
        { hpDifferenceTable(248, "\x35", "", 0xEFFD), second, NULL }, // Too small a copy for a BIOS
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        // The copies start at pages, but the table can be anywhere
        const UByteArray image = toBytes(first
                                         + std::string(0x10, '\xFF')
                                         + cases[i].table
                                         + std::string(0xFF0 - cases[i].table.size(), '\xFF')
                                         + cases[i].second
                                         + ffsVolume(std::vector<std::string>(), 0x1000));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        const int items = cases[i].result ? 1 : 0;
        REQUIRE(countItems(model, Types::HpCopyTable) == items);
        if (!cases[i].result)
            continue;
        const UModelIndex index = firstItem(model, Types::HpCopyTable);
        CHECK(model.name(index) == UString("HP copy difference table"));
        CHECK(model.base(index) == 0x12010);
        CHECK(model.fullSize(index) == cases[i].table.size());
        const std::string info = str(model.info(index)) + "\n";
        const char* tableInfo;
        if (cases[i].table == more)
            tableInfo = "Copy size: 12000h (73728)\n"
                        "Place count: 252\n"
                        "One-byte differences: 35h, 01h, FFh\n"
                        "Two-byte differences: 0130h\n";
        else
            tableInfo = "Copy size: 12000h (73728)\n"
                        "Place count: 250\n"
                        "One-byte differences: 35h\n"
                        "Two-byte differences: 0130h\n";
        CHECK(info.find(tableInfo) != std::string::npos);
        CHECK(info.find(std::string(cases[i].result) + "\n") != std::string::npos);
        const bool isFound = info.find("Copies match: ") != std::string::npos;
        const std::string reason = isFound ? "there is too much to compare" : "the two copies weren't found";
        CHECK(infoWithoutHashing(model, image, ItemLists::HpCopyTables, index, verifyHpCopies)
              == "\nCopies: not compared, " + reason + "\n");
    }
}

TEST_CASE("The size of HP's copies comes from the place that reaches furthest, which needn't be the last one")
{
    // The last page ends in the middle of the place before the last one, which has the same offset and one byte
    std::string table = hpDifferenceTable(248, "\x35", "", 0x11FFF);
    table.insert(table.size() - 1, 1, '\0');
    std::string first;
    for (UINT32 i = 0; i < 0x13000; i++)
        first += (char)(i * 7 + i / 0x100);
    first.replace(0x12010, table.size(), table);
    std::string second = first;
    second[8] = (char)(second[8] + 0x35);
    for (size_t place = 0x10; place <= 0x7C8; place += 8) {
        const UINT32 value = (UINT8)first[place] + (UINT8)first[place + 1] * 0x100 + 0x130;
        put(second, place, value & 0xFFFF, 2);
    }
    const UByteArray image = toBytes(first + second + ffsVolume(std::vector<std::string>(), 0x1000));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(image).empty());
    const std::string info = str(model.info(firstItem(model, Types::HpCopyTable)));
    CHECK(info.find("Copy size: 13000h (77824)\nPlace count: 251\n") != std::string::npos);
    // The two bytes of the place that reaches into the last page weren't changed in the second copy
    CHECK(info.find("Copies match: no, 2 bytes differ, first at 11FFFh") != std::string::npos);
}

TEST_SUITE_END();

}
