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
#include "../uefi/uefi_file.h"
#include "../uefi/uefi_section.h"
#include "ami_rom_layout.h"

namespace {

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
        REQUIRE(countItems(model, Types::AmiRomLayout) == items);
        if (i != 0)
            continue;
        const UModelIndex index = firstItem(model, Types::AmiRomLayout);
        CHECK(model.name(index) == UString("AMI ROM layout"));
        CHECK(model.header(index).size() == 0x10);
        CHECK(str(model.info(index)).find("Version: 1\nEntry size: 28h (40)\nEntry count: 2")
              != std::string::npos);
        REQUIRE(model.rowCount(index) == 2);
        const UModelIndex first = model.index(0, 0, index);
        CHECK(model.type(first) == Types::AmiRomLayoutEntry);
        CHECK(model.name(first) == UString("B5F7DCC1-568C-50F8-A4DD-E39D1F93FDA1"));
        CHECK(str(model.info(first))
                  .find("GUID: B5F7DCC1-568C-50F8-A4DD-E39D1F93FDA1\nAddress: FFE00000h\n"
                        "Area offset: 1000h\nArea size: 20000h (131072)\nType: 0h (volume)\n"
                        "Attributes: 0000020Ah (early PEI, DXE IPL, signed)")
              != std::string::npos);
        const UModelIndex second = model.index(1, 0, index);
        CHECK(model.name(second) == UString("Unnamed area"));
        CHECK(str(model.info(second)).find("Type: 1h (data)\n") != std::string::npos);
        CHECK(model.subtype(first) == Subtypes::VolumeAmiRomArea);
        CHECK(model.subtype(second) == Subtypes::DataAmiRomArea);
    }
}

static std::string olderArea(const UINT32 address, const UINT32 offset, const UINT32 size, const UINT32 type)
{
    std::string bytes(sizeof(AMI_ROM_AREA), '\0');
    put(bytes, offsetof(AMI_ROM_AREA, Address), address, 8);
    put(bytes, offsetof(AMI_ROM_AREA, Offset), offset, 4);
    put(bytes, offsetof(AMI_ROM_AREA, Size), size, 4);
    put(bytes, offsetof(AMI_ROM_AREA, Type), type, 4);
    put(bytes, offsetof(AMI_ROM_AREA, Attributes), 0x660A, 4);
    return bytes;
}

static std::string olderLayout()
{
    return olderArea(0xFFF00000, 0xF00000, 0x100000, AMI_ROM_AREA_VOLUME)
        + olderArea(0xFFE00000, 0xE00000, 0x20000, AMI_ROM_AREA_DATA)
        + std::string(sizeof(AMI_ROM_AREA), '\0');
}

// A volume with a section of the GUID that holds the data
static UByteArray sectionImage(const UByteArray & guid, const std::string & data)
{
    const std::string subtype(guid.constData(), sizeof(EFI_GUID));
    const std::string section = ffsSection(EFI_SECTION_FREEFORM_SUBTYPE_GUID, subtype + data);
    return toBytes(ffsVolume({ ffsFile(0x31, EFI_FV_FILETYPE_FREEFORM, section) }, 0x1000));
}

TEST_CASE("The older ROM layout has areas without GUIDs, and ends with an empty one")
{
    const std::string layout = olderLayout();
    const std::string rests[] = { std::string(), "more" };
    for (size_t i = 0; i < sizeof(rests) / sizeof(rests[0]); i++) {
        CAPTURE(i);
        const UByteArray image = sectionImage(AMI_ROM_LAYOUT_SECTION_GUID, layout + rests[i]);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(parser.getMessages().empty());
        CHECK(ParserInvariants(&model).verify(image).empty());
        const UModelIndex index = firstItem(model, Types::AmiRomLayout);
        REQUIRE(index.isValid());
        CHECK(str(model.name(index)) == "AMI ROM layout");
        CHECK(str(model.info(index)).find("\nEntry count: 2") != std::string::npos);
        CHECK((model.body(index) == toBytes(layout.substr(0, 2 * sizeof(AMI_ROM_AREA)))));
        CHECK((model.tail(index) == UByteArray(sizeof(AMI_ROM_AREA), '\0')));
        CHECK(model.rowCount(model.parent(index)) == (int)i + 1);

        REQUIRE(model.rowCount(index) == 2);
        const UModelIndex first = model.index(0, 0, index);
        CHECK(model.type(first) == Types::AmiRomLayoutEntry);
        CHECK(model.subtype(first) == Subtypes::VolumeAmiRomArea);
        CHECK(str(model.name(first)) == "Unnamed area");
        CHECK(str(model.info(first))
                  .find("\nAddress: FFF00000h\nArea offset: F00000h\nArea size: 100000h (1048576)"
                        "\nType: 0h (volume)\nAttributes: 0000660Ah\n  early PEI\n  DXE IPL\n  signed\n  vital"
                        "\n  updated at boot time\n  updated at run time")
              != std::string::npos);
        CHECK(str(model.info(first)).find("GUID") == std::string::npos);
        CHECK(model.subtype(model.index(1, 0, index)) == Subtypes::DataAmiRomArea);
    }
}

TEST_CASE("Only a whole ROM layout in a section of its GUID is shown as one")
{
    const std::string layout = olderLayout();
    const size_t typeOffset = offsetof(AMI_ROM_AREA, Type);
    std::string unknownType = layout;
    put(unknownType, typeOffset, 2, 4);
    const struct {
        UByteArray guid;
        std::string data;
        int layouts;
    } cases[] = {
        { AMI_ROM_LAYOUT_SECTION_GUID, layout, 1 },
        { UByteArray(sizeof(EFI_GUID), '\x33'), layout, 0 },
        { AMI_ROM_LAYOUT_SECTION_GUID, layout.substr(0, layout.size() - 1), 0 },
        { AMI_ROM_LAYOUT_SECTION_GUID, layout.substr(2 * sizeof(AMI_ROM_AREA)), 0 },
        { AMI_ROM_LAYOUT_SECTION_GUID, unknownType, 0 },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const UByteArray image = sectionImage(cases[i].guid, cases[i].data);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(countItems(model, Types::AmiRomLayout) == cases[i].layouts);
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("No more areas of AMI's ROM layouts become items than an image may have")
{
    const UINT32 count = 60;
    std::string areas;
    std::string table("ROML\x01\0\0\0\x28\0\0\0\x3C\0\0\0", 16);
    for (UINT32 i = 0; i < count; i++) {
        const std::string area = olderArea(0xFFF00000, 0xF00000, 0x100000, AMI_ROM_AREA_VOLUME);
        areas += area;
        table += std::string(sizeof(EFI_GUID), 'g') + area;
    }
    const UByteArray older =
        sectionImage(AMI_ROM_LAYOUT_SECTION_GUID, areas + std::string(sizeof(AMI_ROM_AREA), '\0'));
    const std::string images[] = { ffsVolume(std::vector<std::string>(), 0x1000) + table,
                                   std::string(older.constData(), (size_t)older.size()) };
    for (size_t i = 0; i < 2; i++) {
        CAPTURE(i);
        CHECK(itemsWithLimit(images[i], 20) <= 26);
        CHECK(itemsWithLimit(images[i], 1000) > 60);
    }
}

TEST_SUITE_END();

}
