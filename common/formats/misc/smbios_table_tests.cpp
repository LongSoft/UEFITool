/* smbios_table_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the parser of SMBIOS tables.
 */

#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffs.h"
#include "../../ffsparser.h"
#include "../../parserinvariants.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "smbios_table.h"

namespace {

TEST_SUITE_BEGIN("smbios_table");

// A structure with a formatted area of the given length and the strings behind it
static std::string structure(const UINT8 type, const UINT8 length, const std::vector<std::string> & strings)
{
    std::string bytes(length, '\0');
    put(bytes, offsetof(SMBIOS_STRUCTURE_HEADER, Type), type, 1);
    put(bytes, offsetof(SMBIOS_STRUCTURE_HEADER, Length), length, 1);
    put(bytes, offsetof(SMBIOS_STRUCTURE_HEADER, Handle), type, 2);
    for (size_t i = 0; i < strings.size(); i++)
        bytes += strings[i] + std::string(1, '\0');
    if (strings.empty())
        bytes += std::string(1, '\0');
    return bytes + std::string(1, '\0');
}

static std::string table()
{
    std::vector<std::string> strings;
    strings.push_back("Vendor");
    strings.push_back("1.0");
    return structure(0, 0x18, strings)
        + structure(1, 0x1B, std::vector<std::string>(1, "Product"))
        + structure(200, 6, std::vector<std::string>())
        + structure(SMBIOS_END_OF_TABLE, sizeof(SMBIOS_STRUCTURE_HEADER), std::vector<std::string>());
}

// A volume with AMI's file of the static data, which has the data in a section of its subtype
static UByteArray imageOf(const std::string & data)
{
    const std::string fileGuid("\x89\xBF\xF4\xDA\x71\xCE\x17\x49\xB5\x22\xC8\x9D\x32\xFB\xC5\x9F", 16);
    const std::string sectionGuid(SMBIOS_STATIC_DATA_SECTION_GUID.constData(), 16);
    const std::string section = ffsSection(EFI_SECTION_FREEFORM_SUBTYPE_GUID, sectionGuid + data);
    const std::string file = ffsFileWithGuid(fileGuid, EFI_FV_FILETYPE_FREEFORM, section);
    return toBytes(ffsVolume(std::vector<std::string>(1, file), 0x1000));
}

TEST_CASE("An SMBIOS table shows its structures by type and size, and the free space behind it")
{
    const std::string data = table() + std::string(0x40, '\xFF');
    const UByteArray image = imageOf(data);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(parser.getMessages().empty());
    CHECK(ParserInvariants(&model).verify(image).empty());
    const UModelIndex index = firstItem(model, Types::SmbiosTable);
    REQUIRE(index.isValid());
    CHECK(str(model.name(index)) == "SMBIOS table");
    CHECK(model.fullSize(index) == table().size());
    CHECK(str(model.info(index)).find("\nStructures: 4") != std::string::npos);
    REQUIRE(model.rowCount(index) == 4);
    const struct {
        const char* name;
        const char* info;
        UINT32 formattedSize;
    } expected[] = {
        { "BIOS information", "\nType: 0\nFormatted size: 18h (24)\nStrings: 2", 0x18 },
        { "System information", "\nType: 1\nFormatted size: 1Bh (27)\nStrings: 1", 0x1B },
        { "OEM structure", "\nType: 200\nFormatted size: 6h (6)\nStrings: 0", 6 },
        { "End of table", "\nType: 127\nFormatted size: 4h (4)\nStrings: 0", 4 },
    };
    for (int i = 0; i < model.rowCount(index); i++) {
        CAPTURE(i);
        const UModelIndex child = model.index(i, 0, index);
        CHECK(model.type(child) == Types::SmbiosStructure);
        CHECK(str(model.name(child)) == expected[i].name);
        CHECK(str(model.text(child)) == "");
        CHECK(str(model.info(child)).find(expected[i].info) != std::string::npos);
        CHECK(model.headerSize(child) == expected[i].formattedSize);
    }
    // The strings are no part of the info
    CHECK(str(model.info(model.index(0, 0, index))).find("Vendor") == std::string::npos);

    const UModelIndex section = model.parent(index);
    REQUIRE(model.rowCount(section) == 2);
    const UModelIndex padding = model.index(1, 0, section);
    CHECK(model.type(padding) == Types::Padding);
    CHECK(model.body(padding) == toBytes(std::string(0x40, '\xFF')));
    // The table and the space behind it move with the section, which can be in compressed data
    CHECK_FALSE(model.fixed(padding));
    CHECK_FALSE(model.fixed(section));
}

TEST_CASE("The value of an SMBIOS field reads as a UUID, a text or bytes")
{
    const std::string uuid("\x33\x22\x11\0\x55\x44\x77\x66\x88\x99\xAA\xBB\xCC\xDD\xEE\xFF", 16);
    CHECK(str(smbiosValueText(SMBIOS_SYSTEM, SMBIOS_SYSTEM_UUID, toBytes(uuid)))
          == "00112233-4455-6677-8899-AABBCCDDEEFF");
    // The same bytes in another field, or the UUID's field with another size, are bytes
    CHECK(str(smbiosValueText(SMBIOS_SYSTEM, 7, toBytes(uuid))) == "33221100554477668899AABBCCDDEEFF");
    CHECK(str(smbiosValueText(SMBIOS_SYSTEM, SMBIOS_SYSTEM_UUID, toBytes(uuid.substr(1))))
          == "221100554477668899AABBCCDDEEFF");
    CHECK(str(smbiosValueText(SMBIOS_SYSTEM, 7, toBytes("text "))) == "text ");
    // One zero at the end of a text, which AMI's DMI store keeps, isn't part of it
    CHECK(str(smbiosValueText(SMBIOS_SYSTEM, 7, toBytes(std::string("text", 5)))) == "text");
    CHECK(str(smbiosValueText(SMBIOS_SYSTEM, 7, toBytes(std::string("text\0\0", 6)))) == "746578740000");
    CHECK(str(smbiosValueText(SMBIOS_SYSTEM, 7, toBytes(std::string(1, '\0')))) == "00");
    CHECK(str(smbiosValueText(SMBIOS_SYSTEM, 7, toBytes("te\x01t"))) == "74650174");
    CHECK(str(smbiosText(toBytes("\xC4hnlich"))) == "C4686E6C696368");
}

TEST_CASE("Data that aren't a whole SMBIOS table stay as they are")
{
    const std::string whole = table();
    std::string shortLength = whole;
    shortLength[1] = 3;
    const std::string cases[] = {
        whole.substr(0, whole.size() - 6), // No structure that ends the table
        whole.substr(0, whole.size() - 1), // The last structure is cut off
        shortLength,                       // A formatted area shorter than its header
        std::string(0x20, '\xFF'),         // Blank data
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const UByteArray image = imageOf(cases[i]);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        CHECK(countItems(model, Types::SmbiosTable) == 0);
        CHECK(countItems(model, Types::SmbiosStructure) == 0);
    }
}

TEST_SUITE_END();

}
