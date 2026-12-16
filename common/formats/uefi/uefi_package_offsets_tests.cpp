/* uefi_package_offsets_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the parser of the offsets of strings and forms in drivers.
 */

#include <string>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffsparser.h"
#include "../../parserinvariants.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "uefi_file.h"
#include "uefi_package_offsets.h"
#include "uefi_section.h"

namespace {

TEST_SUITE_BEGIN("uefi_package_offsets");

static std::string recordOf(const UByteArray & kind, const UINT64 offset)
{
    std::string record(kind.constData(), (size_t)kind.size());
    record.resize(sizeof(PACKAGE_OFFSET_RECORD), '\0');
    put(record, (size_t)kind.size(), offset, sizeof(offset));
    return record;
}

struct RawSection {
    std::string info;
    int childCount;
};

static RawSection parsedSection(const std::string & body)
{
    const std::string file = ffsFile(0x31, EFI_FV_FILETYPE_DRIVER, ffsSection(EFI_SECTION_RAW, body));
    const UByteArray image = toBytes(ffsVolume({ file }, 0x1000));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(parser.getMessages().empty());
    CHECK(ParserInvariants(&model).verify(image).empty());
    const UModelIndex section = firstItem(model, Types::Section);
    REQUIRE(section.isValid());
    const RawSection result = { str(model.info(section)), model.rowCount(section) };
    return result;
}

static bool endsWith(const std::string & text, const std::string & end)
{
    return text.size() >= end.size() && text.compare(text.size() - end.size(), end.size(), end) == 0;
}

TEST_CASE("A raw section tells where the strings and the forms of its driver are")
{
    std::string body = recordOf(STRING_PACKAGES_GUID, 0x13EC0);
    RawSection section = parsedSection(body);
    CHECK(endsWith(section.info, "\nOffsets of strings in the driver: 13EC0h"));
    CHECK(section.childCount == 0);

    body += recordOf(FORM_PACKAGES_GUID, 0x15090) + recordOf(FORM_PACKAGES_GUID, 0x123456789A);
    section = parsedSection(body);
    CHECK(endsWith(section.info,
                   "\nOffsets of strings in the driver: 13EC0h"
                   "\nOffsets of forms in the driver: 15090h, 123456789Ah"));
    CHECK(section.childCount == 0);

    section = parsedSection(recordOf(FORM_PACKAGES_GUID, 0));
    CHECK(endsWith(section.info, "\nOffsets of forms in the driver: 0h"));
    CHECK(section.info.find("Offsets of strings") == std::string::npos);
}

TEST_CASE("A raw section with anything else doesn't tell where strings and forms are")
{
    const std::string record = recordOf(STRING_PACKAGES_GUID, 0x13EC0);
    std::string body;
    SUBCASE("Another GUID")
    {
        body = recordOf(toBytes(std::string(16, '\x11')), 0x13EC0);
    }
    SUBCASE("Another GUID in the second record")
    {
        body = record + recordOf(toBytes(std::string(16, '\x11')), 1);
    }
    SUBCASE("A part of a record")
    {
        body = record.substr(0, sizeof(PACKAGE_OFFSET_RECORD) - 1);
    }
    SUBCASE("A part of a second record")
    {
        body = record + record.substr(0, 1);
    }
    SUBCASE("Too many records")
    {
        for (int i = 0; i < 65; i++)
            body += record;
    }
    CHECK(parsedSection(body).info.find("in the driver") == std::string::npos);
}

TEST_CASE("An empty raw section gets no line")
{
    const std::string info = parsedSection(std::string()).info;
    CHECK_FALSE(endsWith(info, "\n"));
    CHECK(info.find("in the driver") == std::string::npos);
}

TEST_CASE("As many records as a raw section can have are all shown")
{
    std::string body;
    for (int i = 0; i < 64; i++)
        body += recordOf(FORM_PACKAGES_GUID, 0x1000 + i);
    const std::string info = parsedSection(body).info;
    CHECK(info.find("1000h, 1001h, ") != std::string::npos);
    CHECK(endsWith(info, ", 103Fh"));
}

TEST_SUITE_END();

}
