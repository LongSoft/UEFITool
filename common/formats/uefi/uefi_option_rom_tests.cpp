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

#include <cstddef>
#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffsparser.h"
#include "../../parsercontext.h"
#include "../../parserinvariants.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "../formats.h"
#include "uefi_option_rom.h"

namespace {

TEST_SUITE_BEGIN("uefi_option_rom");

TEST_CASE("A legacy option ROM in a raw area is an item named by its device")
{
    for (int i = 0; i < 5; i++) {
        CAPTURE(i);
        const int baseClass = i == 1 ? 2 : 3;
        std::string rom = optionRom(baseClass);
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
        const int items = i < 2 ? 1 : 0;
        REQUIRE(countItems(model, Types::OptionRom) == items);
        if (i >= 2)
            continue;
        const UModelIndex index = firstItem(model, Types::OptionRom);
        const char* romName = i == 0 ? "Video BIOS" : "Option ROM";
        CHECK(model.name(index) == UString(romName));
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

TEST_CASE("The info of an option ROM shows the code type of its image and whether it is the last one")
{
    const size_t pcir = 0x40;
    std::string first = optionRom(2);
    first[pcir + offsetof(PCI_DATA_STRUCTURE, CodeType)] = PCI_CODE_TYPE_EFI;
    first[pcir + offsetof(PCI_DATA_STRUCTURE, Indicator)] = 0;
    putChecksum8(first, first.size() - 1);
    std::string second = optionRom(2);
    second[pcir + offsetof(PCI_DATA_STRUCTURE, CodeType)] = 0x42;
    putChecksum8(second, second.size() - 1);
    const UByteArray image = imageWithControllerFirmware(first + second);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(image).empty());
    const UModelIndex index = firstItem(model, Types::OptionRom);
    REQUIRE(index.isValid());
    CHECK(str(model.info(index)).find("\nCode type: 03h (EFI)\nLast image: No") != std::string::npos);
    const UModelIndex next = model.index(index.row() + 1, 0, index.parent());
    REQUIRE(model.type(next) == Types::OptionRom);
    CHECK(str(model.info(next)).find("\nCode type: 42h\nLast image: Yes") != std::string::npos);
}

TEST_CASE("An EFI image behind another image of an option ROM needs no sum of its bytes")
{
    const size_t pcir = 0x40;
    std::string first = optionRom(2);
    first[pcir + offsetof(PCI_DATA_STRUCTURE, Indicator)] = 0;
    putChecksum8(first, first.size() - 1);
    std::string last = optionRom(2);
    putChecksum8(last, last.size() - 1);
    std::string efi(0x400, 'e');
    efi.replace(0, 0x60, optionRom(2).substr(0, 0x60));
    put(efi, offsetof(PCI_EFI_IMAGE_HEADER, ImageLength), 2, 2);
    put(efi, offsetof(PCI_EFI_IMAGE_HEADER, EfiSignature), PCI_EFI_IMAGE_SIGNATURE, 4);
    efi[pcir + offsetof(PCI_DATA_STRUCTURE, CodeType)] = PCI_CODE_TYPE_EFI;
    std::string otherSignature = efi;
    otherSignature[offsetof(PCI_EFI_IMAGE_HEADER, EfiSignature)] ^= 1;
    std::string otherSize = efi;
    otherSize[offsetof(PCI_EFI_IMAGE_HEADER, ImageLength)] ^= 1;
    const struct {
        const char* name;
        std::string roms;
        int items;
    } cases[] = {
        { "behind an image that isn't the last one", first + efi, 2 },
        { "behind the last image", last + efi, 1 },
        { "not right behind the image", first + "x" + efi, 1 },
        { "alone", efi, 0 },
        { "without its signature", first + otherSignature, 1 },
        { "with another size", first + otherSize, 1 },
        { "longer than the data", first + efi.substr(0, 0x3FF), 1 },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(cases[i].name);
        const UByteArray image = toBytes(ffsVolume(std::vector<std::string>()) + "front" + cases[i].roms);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        CHECK(countItems(model, Types::OptionRom) == cases[i].items);
    }
}

TEST_CASE("The bytes of an option ROM with a wrong sum aren't summed up again for another one that starts in them")
{
    const std::string rom = optionRom(2);
    const UINT32 size = (UINT32)rom.size();
    // The first header says that its ROM is as large as the right one, which starts in the middle of it
    const UINT32 inner = size / 2;
    const UByteArray data = toBytes(rom.substr(0, inner) + rom + rom);
    TreeModel model;
    ParserContext context(&model);
    // On its own the inner one is found
    RawAreaSearch other(context, data);
    CHECK(optionRomSize(other, inner) == size);
    CHECK_FALSE(other.isCovered(CoveringFormats::OptionRom, inner));

    RawAreaSearch search(context, data);
    CHECK(optionRomSize(search, 0) == 0);
    CHECK(search.isCovered(CoveringFormats::OptionRom, size - 1));
    CHECK_FALSE(search.isCovered(CoveringFormats::OptionRom, size));
    CHECK(optionRomSize(search, inner) == 0);
    CHECK(optionRomSize(search, inner + size) == size);
}

TEST_SUITE_END();

}
