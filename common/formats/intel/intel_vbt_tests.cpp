/* intel_vbt_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the parser of Intel's video BIOS tables.
 */

#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffsparser.h"
#include "../../parserinvariants.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "intel_vbt.h"

namespace {

TEST_SUITE_BEGIN("intel_vbt");

TEST_CASE("A video BIOS table in a raw area is an item named by its platform")
{
    for (int i = 0; i < 7; i++) {
        CAPTURE(i);
        std::string table = videoBiosTable();
        if (i == 1) // The sum is only shown, as the firmware doesn't need it to be right
            table[0xF0] = '\x12';
        if (i == 2) // No build in the data
            table.replace(table.find("Build Number"), 5, "BUILD");
        if (i == 3) // The data doesn't start with its signature
            table[0x30] = 'b';
        if (i == 4) // The data ends behind the table
            put(table, 0x44, 0x101, 2);
        if (i == 5) // The table ends behind the image
            put(table, 0x18, 0x3000, 2);
        if (i == 6) // The name doesn't start with text
            table[5] = '\x01';
        const UByteArray image = imageWithControllerFirmware(std::string(0x13, '\x22') + table + "data");
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        CHECK(messageCount(parser, "") == 0);
        const int tableItems = i < 3 ? 1 : 0;
        REQUIRE(countItems(model, Types::VideoBiosTable) == tableItems);
        if (i >= 3)
            continue;
        const UModelIndex index = firstItem(model, Types::VideoBiosTable);
        CHECK(str(model.name(index)) == "Video BIOS table");
        CHECK(str(model.text(index)) == "CANTIGA");
        CHECK(model.base(index) == 0x13);
        CHECK(model.headerSize(index) == 0x30);
        CHECK(model.bodySize(index) == 0x100);
        const std::string info = str(model.info(index));
        CHECK(info.find("Platform: CANTIGA\nVersion: 1.00\nData version: 142\n") != std::string::npos);
        CHECK((info.find("\nBuild: 1654 PC 14.34  06/12/2008\n") != std::string::npos) == (i != 2));
        CHECK((info.find("h, valid") != std::string::npos) == (i != 1 && i != 2));
    }
}

TEST_CASE("A video BIOS table behind a header with its name is an item of the whole block")
{
    // The block is 1000h bytes long, and the checksum of the table makes all of it add up to 0
    for (int i = 0; i < 4; i++) {
        CAPTURE(i);
        std::string block = std::string("\xF0\xF6\x50\x97\xF1\x00\x03\xFF\x03\x02\0\0\0\0\0\0VBT", 19)
            + std::string(13, '\0')
            + videoBiosTable();
        block.resize(0x1000, '\0');
        block[0x800] = '\x12';
        putChecksum8(block, 0x3A);
        if (i == 1) // The sum is only shown here too
            block[0x801] = '\x12';
        if (i == 2) // The header is of something else
            block[0x10] = 'W';
        if (i == 3) // The table ends behind the block
            put(block, 0x38, 0xFE1, 2);
        const UByteArray image = imageWithControllerFirmware(std::string(0x13, '\x22') + block + "data");
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        REQUIRE(countItems(model, Types::VideoBiosTable) == 1);
        const UModelIndex index = firstItem(model, Types::VideoBiosTable);
        CHECK(str(model.text(index)) == "CANTIGA");
        const int tableBase = i < 2 ? 0x13 : 0x33;
        CHECK(model.base(index) == tableBase);
        const int tableHeaderSize = i < 2 ? 0x50 : 0x30;
        CHECK(model.headerSize(index) == tableHeaderSize);
        int tableSize;
        if (i < 2)
            tableSize = 0x1000;
        else if (i == 2)
            tableSize = 0x130;
        else
            tableSize = 0xFE1;
        CHECK(model.fullSize(index) == tableSize);
        CHECK((str(model.info(index)).find("h, valid") != std::string::npos) == (i == 0));
    }
}

TEST_SUITE_END();

}
