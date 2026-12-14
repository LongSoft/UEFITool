/* ami_rom_layout_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the parser of AMI's ROM layout.
 */

#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffsparser.h"
#include "../../parserinvariants.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "ami_rom_layout.h"

TEST_SUITE_BEGIN("ami_rom_layout");

TEST_CASE("AMI's ROM layout is a table with an item for every area of the image")
{
    const std::string guid("\xC1\xDC\xF7\xB5\x8C\x56\xF8\x50\xA4\xDD\xE3\x9D\x1F\x93\xFD\xA1", 16);
    for (int i = 0; i < 4; i++) {
        CAPTURE(i);
        std::string table("ROML\x01\0\0\0\x28\0\0\0\x02\0\0\0", 16);
        table += guid + std::string("\0\0\xE0\xFF\0\0\0\0\0\x10\0\0\0\0\x02\0\0\0\0\0\x0A\x02\0\0", 24);
        table += std::string(16, '\0') + std::string("\0\0\0\0\0\0\0\0\0\x30\0\0\0\x10\0\0\x01\0\0\0\0\0\0\0", 24);
        if (i == 1) // More entries than there are
            table[12] = '\x7F';
        if (i == 2) // Another version
            table[4] = '\x02';
        if (i == 3) // Another entry size
            table[8] = '\x30';
        const UByteArray image = toBytes(ffsVolume(std::vector<std::string>(), 0x1000) + table);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        const int items = i == 0 ? 1 : 0;
        REQUIRE(countItems(model, Types::DirectoryTable) == items);
        if (i != 0)
            continue;
        const UModelIndex index = firstItem(model, Types::DirectoryTable);
        CHECK(model.subtype(index) == Subtypes::AmiRomLayout);
        CHECK(model.name(index) == UString("AMI ROM layout"));
        CHECK(model.header(index).size() == 0x10);
        CHECK(str(model.info(index)).find("Version: 1\nEntry size: 28h (40)\nEntry count: 2")
              != std::string::npos);
        REQUIRE(model.rowCount(index) == 2);
        const UModelIndex first = model.index(0, 0, index);
        CHECK(model.type(first) == Types::DirectoryTableEntry);
        CHECK(model.name(first) == UString("B5F7DCC1-568C-50F8-A4DD-E39D1F93FDA1"));
        CHECK(str(model.info(first))
                  .find("GUID: B5F7DCC1-568C-50F8-A4DD-E39D1F93FDA1\nAddress: FFE00000h\n"
                        "Area offset: 1000h\nArea size: 20000h (131072)\nType: 0h (volume)\n"
                        "Attributes: 0000020Ah")
              != std::string::npos);
        const UModelIndex second = model.index(1, 0, index);
        CHECK(model.name(second) == UString("Unnamed area"));
        CHECK(str(model.info(second)).find("Type: 1h (data)\n") != std::string::npos);
    }
}

TEST_SUITE_END();
