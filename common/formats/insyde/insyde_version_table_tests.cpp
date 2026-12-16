/* insyde_version_table_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the parser of Insyde's version table.
 */

#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffsparser.h"
#include "../../parserinvariants.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "insyde_version_table.h"

namespace {

TEST_SUITE_BEGIN("insyde_version_table");

// Insyde's version table without its later fields
static std::string insydeVersionTable()
{
    std::string table(0x60, '\0');
    table.replace(0, 14, "$BVDT$\x14\x04\x03$\x16\x57\x25$", 14);
    table.replace(0x0E, 4, "F.37");
    table.replace(0x26, 10, "$SharkBay7");
    table.replace(0x40, 14, "$CCB.03.52.31.");
    return table;
}

// The table with the fields newer firmware has behind a blank space, the last two of which can be missing
static std::string insydeLongVersionTable(const bool withEsrt, const bool withEnd)
{
    std::string table = insydeVersionTable();
    table.resize(0x12F, '\xFF');
    table += std::string("$BME$\0\x10\0\0\0\x10\0\0$\0\0\0\0\0\0\0\0$", 23)
        + std::string(9, '\xFF')
        + std::string("$_MSC_VER=\x40\x06", 12);
    if (withEsrt)
        table += std::string("$RDATE\x14\x04\x03$ESRT\x07\x03\0\0", 18)
            + std::string("\xC1\xDC\xF7\xB5\x8C\x56\xF8\x50\xA4\xDD\xE3\x9D\x1F\x93\xFD\xA1", 16);
    if (withEnd) {
        const UINT32 size = (UINT32)table.size() + 14;
        table += std::string(4, '\0') + "$ENDOFBVDT";
        put(table, (UINT32)table.size() - 14, size, 4);
    }
    return table;
}

TEST_CASE("Insyde's version table is an item that ends at the blank bytes which align what follows its fields")
{
    const struct {
        std::string table;
        bool withEsrt;
        char filler; // Follows the fields
        UINT32 size;
    } cases[] = {
        { insydeVersionTable(), false, '\xFF', 0x60 },
        { insydeLongVersionTable(false, false), false, '\xFF', 0x160 },
        { insydeLongVersionTable(false, false) + std::string("$PRODEX184\0", 11), false, '\xFF', 0x170 },
        { insydeLongVersionTable(false, true), false, '\xFF', 0x170 },
        { insydeLongVersionTable(true, true), true, '\xFF', 0x190 },
        { insydeLongVersionTable(true, true), true, 'x', 0x18B },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const UByteArray image = imageWithControllerFirmware(
            std::string(0x123, '\x11') + cases[i].table + std::string(0x80, cases[i].filler));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        REQUIRE(countItems(model, Types::InsydeVersionTable) == 1);
        const UModelIndex index = firstItem(model, Types::InsydeVersionTable);
        CHECK(model.name(index) == UString("Insyde version table"));
        CHECK(model.text(index) == UString("F.37"));
        CHECK(model.base(index) == 0x123);
        CHECK(model.fullSize(index) == cases[i].size);
        const std::string info = str(model.info(index));
        CHECK(info.find("Version: F.37\nProduct: SharkBay7\nCore version: CCB.03.52.31.\n"
                        "Build date: 03.04.2014 16:57:25\n")
              != std::string::npos);
        CHECK((info.find("ESRT GUID: B5F7DCC1-568C-50F8-A4DD-E39D1F93FDA1\nESRT version: 307h (775)\n")
               != std::string::npos)
              == cases[i].withEsrt);
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("Insyde's version table shows its release date, in BCD or in binary, and the areas of its $BME$ field")
{
    const struct {
        std::string date; // Behind $RDATE
        const char* dateLine;
        std::string microcode; // Start and size of the second area of $BME$
        const char* microcodeLine;
    } cases[] = {
        { "\x14\x04\x04", "Release date: 04.04.2014\n", std::string("\0\x20\x2A\0\0\0\x02\0", 8),
          "Microcode area: 002A2000h-002C1FFFh\n" },
        { "\x0D\x0A\x07", "Release date: 07.10.2013\n", std::string(8, '\0'), "Microcode area: none\n" },
        { "\xFF\xFF\xFF", "", std::string(8, '\0'), "Microcode area: none\n" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string table = insydeLongVersionTable(true, true);
        table.replace(0x13D, 8, cases[i].microcode);
        table.replace(0x161, 3, cases[i].date);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(imageWithControllerFirmware(table + std::string(0x80, '\xFF'))) == U_SUCCESS);
        REQUIRE(countItems(model, Types::InsydeVersionTable) == 1);
        const std::string info = str(model.info(firstItem(model, Types::InsydeVersionTable))) + "\n";
        CHECK(info.find("Build date: 03.04.2014 16:57:25\n" + std::string(cases[i].dateLine) + "ESRT GUID")
              != std::string::npos);
        CHECK(info.find(std::string("Table area: 00001000h-00001FFFh\n") + cases[i].microcodeLine)
              != std::string::npos);
    }
}

TEST_CASE("Insyde's version table shows a date only when it has one, and no text in code is such a table")
{
    std::string table = insydeVersionTable();
    table.replace(6, 3, std::string(3, '\0'));
    table.replace(10, 3, std::string(3, '\0'));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(imageWithControllerFirmware(table)) == U_SUCCESS);
    REQUIRE(countItems(model, Types::InsydeVersionTable) == 1);
    CHECK(str(model.info(firstItem(model, Types::InsydeVersionTable))).find("Build date") == std::string::npos);

    const UINT32 separators[] = { 5, 9, 0x0D, 0x26 };
    for (size_t i = 0; i < sizeof(separators) / sizeof(separators[0]); i++) {
        CAPTURE(i);
        std::string text = insydeVersionTable();
        text[separators[i]] = 'x';
        TreeModel other;
        FfsParser otherParser(&other);
        REQUIRE(otherParser.parse(imageWithControllerFirmware(text)) == U_SUCCESS);
        CHECK(countItems(other, Types::InsydeVersionTable) == 0);
    }
}

TEST_SUITE_END();

}
