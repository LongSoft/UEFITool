/* intel_string_packs_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the parser of string packs of the Framework's HII.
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
#include "intel_string_packs.h"

namespace {

TEST_SUITE_BEGIN("intel_string_packs");

static std::string utf16(const char* text)
{
    std::string result;
    for (const char* c = text; *c; c++)
        result += std::string(1, *c) + std::string(1, '\0');
    return result + std::string(2, '\0');
}

// A pack as Intel's tools build it: the header, the offsets of the strings, then the strings, of which the
// first two are the language code and its printable name
static std::string packOf(const char* language)
{
    const std::string strings = utf16(language) + utf16("Language") + utf16("Setup");
    const UINT32 count = 3;
    std::string pack(sizeof(FRAMEWORK_STRING_PACK) + count * sizeof(UINT32), '\0');
    const UINT32 languageOffset = (UINT32)pack.size();
    const UINT32 printableOffset = languageOffset + (UINT32)utf16(language).size();
    put(pack, 6, languageOffset, 4);
    put(pack, 10, printableOffset, 4);
    put(pack, 14, count, 4);
    put(pack, sizeof(FRAMEWORK_STRING_PACK), languageOffset, 4);
    pack += strings;
    put(pack, 0, pack.size(), 4);
    put(pack, 4, FRAMEWORK_HII_STRING_PACK, 2);
    return pack;
}

// The pack that ends the list is a header with a length of 0
static std::string endPack()
{
    std::string pack(sizeof(FRAMEWORK_STRING_PACK), '\0');
    put(pack, 4, FRAMEWORK_HII_STRING_PACK, 2);
    return pack;
}

struct Section {
    std::string name;
    std::string info;
    int childCount;
    size_t messageCount;
};

static Section parsedSection(const std::string & body)
{
    const std::string file = ffsFile(0x31, EFI_FV_FILETYPE_DRIVER, ffsSection(EFI_SECTION_MM_DEPEX, body));
    const UByteArray image = toBytes(ffsVolume({ file }, 0x1000));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(image).empty());
    const UModelIndex section = firstItem(model, Types::Section);
    REQUIRE(section.isValid());
    const Section result = { str(model.name(section)), str(model.info(section)), model.rowCount(section),
                             parser.getMessages().size() };
    return result;
}

static bool endsWith(const std::string & text, const std::string & end)
{
    return text.size() >= end.size() && text.compare(text.size() - end.size(), end.size(), end) == 0;
}

TEST_CASE("A section of type 1Ch with string packs is a section of strings")
{
    Section section = parsedSection(packOf("eng") + endPack());
    CHECK(section.name == "HII strings section");
    CHECK(endsWith(section.info, "\nContents: HII string packs\nLanguages: eng"));
    CHECK(section.childCount == 0);
    CHECK(section.messageCount == 0);

    section = parsedSection(packOf("eng") + packOf("fra") + packOf("chi") + endPack());
    CHECK(section.name == "HII strings section");
    CHECK(endsWith(section.info, "\nLanguages: eng, fra, chi"));
    CHECK(section.messageCount == 0);
}

TEST_CASE("An image that keeps fewer languages has zeros behind the list")
{
    Section section = parsedSection(packOf("eng") + endPack() + std::string(0x2BA, '\0'));
    CHECK(section.name == "HII strings section");
    CHECK(endsWith(section.info, "\nLanguages: eng\nZeros behind the list: 2BAh (698)"));
    CHECK(section.messageCount == 0);

    section = parsedSection(packOf("eng") + endPack());
    CHECK(section.info.find("Zeros") == std::string::npos);
}

TEST_CASE("A section of type 1Ch with a dependency expression stays an MM dependency")
{
    const Section section = parsedSection(bytesOfHex("02") + std::string(16, '\x11') + bytesOfHex("08"));
    CHECK(section.name == "MM dependency section");
    CHECK(section.info.find("PUSH 11111111-1111-1111-1111-111111111111") != std::string::npos);
    CHECK(section.info.find("Contents") == std::string::npos);
    CHECK(section.messageCount == 0);
}

TEST_CASE("Data that isn't a whole list of string packs is read as a dependency expression")
{
    const std::string pack = packOf("eng");
    std::string body;
    SUBCASE("No pack that ends the list")
    {
        body = pack;
    }
    SUBCASE("Data behind the pack that ends the list")
    {
        body = pack + endPack() + std::string(3, '\0') + std::string(1, '\x01');
    }
    SUBCASE("Only the pack that ends the list")
    {
        body = endPack();
    }
    SUBCASE("A pack of forms")
    {
        body = pack + endPack();
        put(body, 4, 3, 2);
    }
    SUBCASE("The end pack has another type")
    {
        body = pack + endPack();
        put(body, pack.size() + 4, 3, 2);
    }
    SUBCASE("A pack shorter than its header")
    {
        body = pack + endPack();
        put(body, 0, sizeof(FRAMEWORK_STRING_PACK) - 1, 4);
    }
    SUBCASE("A pack longer than the section")
    {
        body = pack + endPack();
        put(body, 0, body.size() + 1, 4);
    }
    SUBCASE("The language code is in the header")
    {
        body = pack + endPack();
        put(body, 6, sizeof(FRAMEWORK_STRING_PACK) - 2, 4);
    }
    SUBCASE("The language code is behind the pack")
    {
        body = pack + endPack();
        put(body, 6, pack.size(), 4);
    }
    SUBCASE("The language code doesn't end in the pack")
    {
        body = pack.substr(0, pack.size() - utf16("Language").size() - utf16("Setup").size() - 2) + endPack();
        put(body, 0, body.size() - endPack().size(), 4);
        put(body, 10, sizeof(FRAMEWORK_STRING_PACK) + 3 * sizeof(UINT32), 4);
    }
    SUBCASE("The language code is empty")
    {
        body = packOf("") + endPack();
    }
    SUBCASE("The language code is too long")
    {
        body = packOf("123456789") + endPack();
    }
    SUBCASE("The language code has a character that isn't printable")
    {
        body = packOf("en\x01") + endPack();
    }
    SUBCASE("The printable name is behind the pack")
    {
        body = pack + endPack();
        put(body, 10, pack.size(), 4);
    }
    const Section section = parsedSection(body);
    CHECK(section.name == "MM dependency section");
    CHECK(section.info.find("Contents") == std::string::npos);
}

TEST_CASE("A language code of the longest length is shown")
{
    const Section section = parsedSection(packOf("12345678") + endPack());
    CHECK(section.name == "HII strings section");
    CHECK(endsWith(section.info, "\nLanguages: 12345678"));
}

TEST_SUITE_END();

}
