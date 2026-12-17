/* dell_component_list_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the parser of Dell's list of firmware components.
 */

#include <string>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffsparser.h"
#include "../../parserinvariants.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "../uefi/uefi_file.h"
#include "../uefi/uefi_section.h"
#include "dell_component_list.h"

namespace {

TEST_SUITE_BEGIN("dell_component_list");

// A record with the GUID of 16 copies of the byte, the version parts and their kinds, and the name
std::string component(const char guidByte, const UINT16 (&version)[4], const char* kinds, const std::string & name)
{
    std::string bytes(4 + sizeof(EFI_GUID) + 8, '\0');
    put(bytes, 0, DELL_COMPONENT_FIRST_FIELD, 4);
    bytes.replace(4, sizeof(EFI_GUID), std::string(sizeof(EFI_GUID), guidByte));
    for (size_t i = 0; i < 4; i++)
        put(bytes, 4 + sizeof(EFI_GUID) + 2 * i, version[i], 2);
    bytes += std::string(kinds, DELL_COMPONENT_VERSION_PARTS);
    std::string length(2, '\0');
    put(length, 0, name.size(), 2);
    bytes += length;
    for (const char c : name)
        bytes += std::string(1, c) + std::string(1, '\0');
    return bytes + std::string(2, '\0');
}

std::string components()
{
    const UINT16 bios[4] = { 10, 14, 0, 0 };
    const UINT16 ethernet[4] = { 23, 30, 21, 21 };
    const UINT16 controller[4] = { 1, 9, 0, 0 };
    return component('\x11', bios, "AN  ", "System BIOS")
        + component('\x22', ethernet, "AAAA", "Gigabit Ethernet")
        + component('\x33', controller, "NNN ", "Embedded Controller ");
}

UByteArray listImage(const UByteArray & guid, const std::string & data)
{
    const std::string file = ffsFileWithGuid(std::string(guid.constData(), sizeof(EFI_GUID)),
                                             EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, data));
    return toBytes(ffsVolume({ file }, 0x1000));
}

TEST_CASE("Each record of Dell's component list is an item with its name, GUID and version")
{
    const std::string data = components();
    const UByteArray image = listImage(DELL_COMPONENT_LIST_FILE_GUID, data);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(parser.getMessages().empty());
    CHECK(ParserInvariants(&model).verify(image).empty());
    REQUIRE(countItems(model, Types::DellComponent) == 3);
    const UModelIndex first = firstItem(model, Types::DellComponent);
    const UModelIndex section = model.parent(first);
    CHECK(model.rowCount(section) == 3);
    CHECK(str(model.name(first)) == "Dell component");
    CHECK(str(model.text(first)) == "System BIOS");
    CHECK(str(model.info(first))
              .find("\nName: System BIOS\nGUID: 11111111-1111-1111-1111-111111111111\nVersion: A.14 (10.14.0.0)")
          != std::string::npos);
    CHECK((model.header(first) == toBytes(data.substr(0, sizeof(DELL_COMPONENT_HEADER)))));
    CHECK(str(model.info(model.index(1, 0, section))).find("\nVersion: N.U.L.L (23.30.21.21)")
          != std::string::npos);
    // Spaces at the end of a name aren't shown
    const UModelIndex third = model.index(2, 0, section);
    CHECK(str(model.text(third)) == "Embedded Controller");
    CHECK(str(model.info(third)).find("\nVersion: 1.9.0 (1.9.0.0)") != std::string::npos);
}

TEST_CASE("A version with a part of an unknown kind shows the numbers only")
{
    const UINT16 version[4] = { 1, 40, 0, 0 };
    const std::string kinds[] = { "NX  ", "NA  " };
    for (const std::string & kind : kinds) {
        CAPTURE(kind);
        const UByteArray image =
            listImage(DELL_COMPONENT_LIST_FILE_GUID, component('\x11', version, kind.c_str(), "A"));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        const UModelIndex index = firstItem(model, Types::DellComponent);
        REQUIRE(index.isValid());
        CHECK(str(model.info(index)).find("\nVersion: 1.40.0.0") != std::string::npos);
    }
}

TEST_CASE("Only records that fill the raw section of the file exactly are shown as components")
{
    const std::string data = components();
    std::string otherFirst = data;
    put(otherFirst, 0, 2, 4);
    std::string noZero = data;
    noZero[noZero.size() - 1] = 'x';
    const struct {
        UByteArray guid;
        std::string data;
        int components;
    } cases[] = {
        { DELL_COMPONENT_LIST_FILE_GUID, data, 3 },
        { UByteArray(sizeof(EFI_GUID), '\x33'), data, 0 },
        { DELL_COMPONENT_LIST_FILE_GUID, data + std::string(1, '\0'), 0 },
        { DELL_COMPONENT_LIST_FILE_GUID, data.substr(0, data.size() - 1), 0 },
        { DELL_COMPONENT_LIST_FILE_GUID, otherFirst, 0 },
        { DELL_COMPONENT_LIST_FILE_GUID, noZero, 0 },
        { DELL_COMPONENT_LIST_FILE_GUID, data.substr(0, sizeof(DELL_COMPONENT_HEADER) - 1), 0 },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const UByteArray image = listImage(cases[i].guid, cases[i].data);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(countItems(model, Types::DellComponent) == cases[i].components);
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_SUITE_END();

}
