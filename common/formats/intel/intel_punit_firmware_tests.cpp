/* intel_punit_firmware_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the parser of the firmware of the power unit of Intel's Cedarview processors.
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
#include "intel_punit_firmware.h"

namespace {

TEST_SUITE_BEGIN("intel_punit_firmware");

template <size_t N> static std::string bytes(const char (&text)[N])
{
    return std::string(text, N - 1);
}

static const std::string FIELDS = bytes("\0\0\0A0000.019:Mar 25 2012\0:18:06:40\0;");

static std::string trailer(const std::string & fields = FIELDS)
{
    std::string result = std::string(2, '\0') + "\x03\x84:" + PUNIT_TITLE + fields;
    result[0] = (char)(result.size() >> 8);
    result[1] = (char)result.size();
    return result;
}

// Pages that start like the ones Intel builds: a jump to the reset code in the first, code that keeps its
// argument in the others, and blank bytes behind the code
static std::string firmware(const std::string & end = trailer(), const char first = '\x01')
{
    std::string code;
    for (int page = 0; page < PUNIT_CODE_PAGES; page++) {
        const std::string start = page == 0 ? std::string(1, first) + "\x15\x32" : std::string("\x8f\x39\xed\x14");
        code += padTo(start + std::string((size_t)page, '\x22'), PUNIT_PAGE_SIZE, '\xFF');
    }
    return code + end;
}

struct PunitItem {
    UINT8 type;
    UINT8 subtype;
    std::string name;
    std::string text;
    std::string info;
    UINT32 offset;
    UINT32 size;
    UINT32 tailSize;
};

static PunitItem itemOf(const TreeModel & model, const UModelIndex & index)
{
    const PunitItem item = { model.type(index),      model.subtype(index),
                             str(model.name(index)), str(model.text(index)),
                             str(model.info(index)), model.offset(index),
                             model.fullSize(index),  (UINT32)model.tail(index).size() };
    return item;
}

// The firmware and its pages, or nothing. A volume follows it
static std::vector<PunitItem> parsedFirmware(const std::string & data)
{
    const std::vector<std::string> noFiles;
    const UByteArray image = toBytes(padTo(data, 0x3000, '\xFF') + ffsVolume(noFiles, 0x1000));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(parser.getMessages().empty());
    CHECK(ParserInvariants(&model).verify(image).empty());
    CHECK(countItems(model, Types::Volume) == 1);

    std::vector<PunitItem> items;
    if (countItems(model, Types::PowerUnitFirmware) == 0)
        return items;
    const UModelIndex index = firstItem(model, Types::PowerUnitFirmware);
    items.push_back(itemOf(model, index));
    for (int i = 0; i < model.rowCount(index); i++)
        items.push_back(itemOf(model, model.index(i, 0, index)));
    return items;
}

static bool holds(const std::string & text, const std::string & part)
{
    return text.find(part) != std::string::npos;
}

TEST_CASE("The firmware of the power unit has its version in a trailer")
{
    const std::vector<PunitItem> items = parsedFirmware(firmware());
    REQUIRE(items.size() == 1 + PUNIT_CODE_PAGES);
    CHECK(items[0].subtype == Subtypes::IntelControllerFirmware);
    CHECK(items[0].name == "Intel P-unit firmware");
    CHECK(items[0].text == "Cedarview");
    CHECK(items[0].offset == 0);
    CHECK(items[0].size == PUNIT_TRAILER_OFFSET + 0x4B);
    CHECK(items[0].tailSize == 0x4B);
    CHECK(holds(items[0].info, "\nChip: Cedarview\nVersion: A0000.019\nBuild date: Mar 25 2012 18:06:40"));
}

TEST_CASE("Each page of the firmware is an item that shows where it runs")
{
    const std::vector<PunitItem> items = parsedFirmware(firmware());
    REQUIRE(items.size() == 1 + PUNIT_CODE_PAGES);
    for (int page = 0; page < PUNIT_CODE_PAGES; page++) {
        CAPTURE(page);
        const PunitItem & item = items[1 + (size_t)page];
        CHECK(item.type == Types::ControllerFirmware);
        CHECK(item.subtype == Subtypes::ControllerFirmwarePage);
        CHECK(item.name == "Page " + std::to_string(page));
        CHECK(item.offset == (UINT32)page * PUNIT_PAGE_SIZE);
        CHECK(item.size == PUNIT_PAGE_SIZE);
    }
    CHECK(holds(items[1].info, "\nRuns at: 00000000h-000003FFh"));
    CHECK(holds(items[2].info, "\nRuns at: 00000400h-000007FFh"));
    CHECK(holds(items[11].info, "\nRuns at: 00000400h-000007FFh"));
}

TEST_CASE("The version and the build date are read from the trailer")
{
    const std::vector<PunitItem> items =
        parsedFirmware(firmware(trailer(bytes("\0\0\0A0000.015:Oct 27 2011\0:10:05:40\0;"))));
    REQUIRE(items.size() == 1 + PUNIT_CODE_PAGES);
    CHECK(holds(items[0].info, "\nVersion: A0000.015\nBuild date: Oct 27 2011 10:05:40"));
}

TEST_CASE("Data that only look like the firmware of the power unit are none")
{
    REQUIRE(parsedFirmware(firmware()).size() == 1 + PUNIT_CODE_PAGES);
    std::string data;
    SUBCASE("No jump at the start")
    {
        data = firmware(trailer(), '\x75');
    }
    SUBCASE("Another title")
    {
        data = firmware();
        data[PUNIT_TRAILER_OFFSET + PUNIT_TITLE_OFFSET + 6] = 'P';
    }
    SUBCASE("A trailer size past its end")
    {
        data = firmware();
        data[PUNIT_TRAILER_OFFSET + 1] = (char)0x60;
    }
    SUBCASE("A trailer size that ends in its title")
    {
        data = firmware();
        data[PUNIT_TRAILER_OFFSET + 1] = (char)0x20;
    }
    SUBCASE("No version")
    {
        data = firmware(trailer(bytes("\0\0\0:Mar 25 2012\0:18:06:40\0;")));
    }
    SUBCASE("No time")
    {
        data = firmware(trailer(bytes("\0\0\0A0000.019:Mar 25 2012\0\0;")));
    }
    SUBCASE("No end")
    {
        data = firmware(trailer(bytes("\0\0\0A0000.019:Mar 25 2012\0:18:06:40\0")));
    }
    SUBCASE("More behind the end")
    {
        data = firmware(trailer(FIELDS + "x"));
    }
    SUBCASE("A text that isn't printable")
    {
        data = firmware(trailer(bytes("\0\0\0A0000.019:Mar 25\x01"
                                      "2012\0:18:06:40\0;")));
    }
    CHECK(parsedFirmware(data).empty());
}

TEST_CASE("The firmware of the power unit is found in a raw file too")
{
    const std::string file = ffsFile(0x31, EFI_FV_FILETYPE_RAW, firmware());
    const UByteArray image = toBytes(ffsVolume({ file }, 0x4000));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(parser.getMessages().empty());
    CHECK(ParserInvariants(&model).verify(image).empty());
    REQUIRE(countItems(model, Types::PowerUnitFirmware) == 1);
    CHECK(model.parent(firstItem(model, Types::PowerUnitFirmware)) == firstItem(model, Types::File));
}

TEST_CASE(
    "The firmware of the power unit stays with its file outside a volume, which the brute-force search finds")
{
    const std::string file = ffsFile(0x41, EFI_FV_FILETYPE_RAW, firmware());
    // The data of a padding file is a raw area, in which the normal parse finds no files
    const std::string data = std::string(8, '\x3C') + file + std::string(8, '\x3C');
    const UByteArray image = toBytes(topVolume({ ffsFile(0xFF, EFI_FV_FILETYPE_PAD, data) }));
    TreeModel normalModel;
    TreeModel model;
    FfsParser normal(&normalModel);
    FfsParser parser(&model);
    REQUIRE(normal.parse(image) == U_SUCCESS);
    parser.setBruteForce(true);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    REQUIRE(countItems(normalModel, Types::PowerUnitFirmware) == 1);
    // The item of the normal parse is marked for removal, and the one in the file follows it
    CHECK(countItems(model, Types::PowerUnitFirmware) == 2);
    CHECK(countItems(model, Types::File) == countItems(normalModel, Types::File) + 1);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("A firmware cut short is none")
{
    const std::vector<std::string> noFiles;
    const std::string data = firmware();
    for (size_t size = PUNIT_TRAILER_OFFSET + PUNIT_TITLE_OFFSET + 4; size < data.size(); size += 7) {
        CAPTURE(size);
        const UByteArray image = toBytes(ffsVolume(noFiles, 0x1000) + data.substr(0, size));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        CHECK(countItems(model, Types::PowerUnitFirmware) == 0);
    }
}

TEST_SUITE_END();

}
