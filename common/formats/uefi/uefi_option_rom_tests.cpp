/* uefi_option_rom_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the parser of option ROMs.
 */

#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffsparser.h"
#include "../../parserinvariants.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "uefi_option_rom.h"

TEST_SUITE_BEGIN("uefi_option_rom");

TEST_CASE("A legacy option ROM in a raw area is an item named by its device")
{
    for (int i = 0; i < 5; i++) {
        CAPTURE(i);
        std::string rom = optionRom(i == 1 ? 2 : 3);
        if (i == 2) // A wrong sum
            rom[0x200] = '\x12';
        if (i == 3) // The two sizes differ
            put(rom, 0x50, 3, 2);
        if (i == 4) // No PCI data structure
            rom[0x40] = 'x';
        const UByteArray image = imageWithControllerFirmware(std::string(0x13, '\x22') + rom + "data");
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        REQUIRE(countItems(model, Types::OptionRom) == (i < 2 ? 1 : 0));
        if (i >= 2)
            continue;
        const UModelIndex index = firstItem(model, Types::OptionRom);
        CHECK(model.name(index) == UString(i == 0 ? "Video BIOS" : "Option ROM"));
        CHECK(model.text(index) == UString("8086:0102"));
        CHECK(model.base(index) == 0x13);
        CHECK(model.fullSize(index) == 0x400);
        CHECK(str(model.info(index)).find("PCI data structure offset: 40h\nVendor ID: 8086h\nDevice ID: 0102h\n")
              != std::string::npos);
    }
}

TEST_CASE("The info of a video BIOS tells where its table is")
{
    const std::string table = videoBiosTable();
    for (int i = 0; i < 2; i++) {
        CAPTURE(i);
        std::string rom = optionRom(3);
        rom.replace(0x100, table.size(), table);
        if (i == 1) // Data that only starts like a table isn't one
            rom[0x130] = 'b';
        putChecksum8(rom, rom.size() - 1);
        const UByteArray image = imageWithControllerFirmware(rom);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        const UModelIndex index = firstItem(model, Types::OptionRom);
        REQUIRE(index.isValid());
        CHECK(model.rowCount(index) == 0);
        CHECK(countItems(model, Types::VideoBiosTable) == 0);
        CHECK((str(model.info(index)).find("\nVideo BIOS table: CANTIGA, at offset 100h\n") != std::string::npos)
              == (i == 0));
    }
}

TEST_SUITE_END();
