/* phoenix_cmos_map_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the parser of the map of settings in the CMOS memory.
 */

#include <cstring>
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
#include "phoenix_cmos_map.h"

namespace {

TEST_SUITE_BEGIN("phoenix_cmos_map");

static std::string variable(const UINT8 guidIndex, const UINT16 bitSize, const UINT16 bitOffset,
                            const std::string & name)
{
    std::string bytes(sizeof(PHOENIX_CMOS_VARIABLE), '\0');
    put(bytes, offsetof(PHOENIX_CMOS_VARIABLE, GuidIndex), guidIndex, 1);
    put(bytes, offsetof(PHOENIX_CMOS_VARIABLE, Unknown1), 0x5A, 1);
    put(bytes, offsetof(PHOENIX_CMOS_VARIABLE, Unknown2), 1, 1);
    put(bytes, offsetof(PHOENIX_CMOS_VARIABLE, BitSize), bitSize, 2);
    put(bytes, offsetof(PHOENIX_CMOS_VARIABLE, BitOffset), bitOffset, 2);
    for (size_t i = 0; i < name.size(); i++)
        bytes += std::string(1, name[i]) + '\0';
    return bytes + std::string(2, '\0');
}

static std::string bank(const UINT16 indexPort)
{
    std::string bytes(sizeof(PHOENIX_CMOS_BANK), '\0');
    put(bytes, offsetof(PHOENIX_CMOS_BANK, IndexPort), indexPort, 2);
    put(bytes, offsetof(PHOENIX_CMOS_BANK, DataPort), indexPort + 1, 2);
    put(bytes, offsetof(PHOENIX_CMOS_BANK, LastRegister), 0x7F, 1);
    return bytes;
}

// The number of the entries, and the entries
static std::string table(const std::vector<std::string> & entries)
{
    std::string bytes(2, '\0');
    put(bytes, 0, entries.size(), 2);
    for (size_t i = 0; i < entries.size(); i++)
        bytes += entries[i];
    return bytes;
}

static std::vector<std::string> twoBanks()
{
    std::vector<std::string> banks;
    banks.push_back(bank(0x70));
    banks.push_back(bank(0x72));
    return banks;
}

static std::vector<std::string> twoVariables()
{
    std::vector<std::string> variables;
    variables.push_back(variable(0, 8, 0x1E0, "TpmSaveState"));
    variables.push_back(variable(1, 24, 0x200, "Acpi"));
    return variables;
}

static std::string cmosMap(const std::vector<std::string> & banks = twoBanks(),
                           const std::vector<std::string> & variables = twoVariables())
{
    std::vector<std::string> guids;
    guids.push_back(std::string(16, '\x11'));
    guids.push_back(std::string(16, '\x22'));
    const std::string separator(1, '\0');
    std::string map(sizeof(PHOENIX_CMOS_MAP_HEADER), '\0');
    put(map, offsetof(PHOENIX_CMOS_MAP_HEADER, UnknownOffset), map.size(), 2);
    map += separator;
    put(map, offsetof(PHOENIX_CMOS_MAP_HEADER, GuidsOffset), map.size(), 2);
    map += table(guids) + separator;
    put(map, offsetof(PHOENIX_CMOS_MAP_HEADER, BanksOffset), map.size(), 2);
    map += table(banks) + separator;
    put(map, offsetof(PHOENIX_CMOS_MAP_HEADER, VariablesOffset), map.size(), 2);
    map += table(variables);
    put(map, offsetof(PHOENIX_CMOS_MAP_HEADER, Size), map.size(), 4);
    return map;
}

// A volume with a raw file of the map's GUID, which has the data in a raw section or without one
static UByteArray imageOf(const std::string & data, const bool inSection)
{
    const std::string guid(PHOENIX_CMOS_MAP_FILE_GUID.constData(), 16);
    std::string file = ffsFileWithGuid(guid, EFI_FV_FILETYPE_RAW, data);
    if (inSection)
        file = ffsFileWithGuid(guid, EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, data));
    return toBytes(ffsVolume(std::vector<std::string>(1, file), 0x1000));
}

TEST_CASE("A map shows its banks, and its variables with their place in the CMOS memory")
{
    for (int inSection = 0; inSection < 2; inSection++) {
        CAPTURE(inSection);
        const UByteArray image = imageOf(cmosMap(), inSection != 0);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(parser.getMessages().empty());
        CHECK(countItems(model, Types::Section) == (UINT32)inSection);
        const UModelIndex map = firstItem(model, Types::PhoenixCmosMap);
        REQUIRE(map.isValid());
        CHECK(str(model.name(map)) == "Phoenix CMOS map");
        const std::string expected = "\nSize: 79h (121)\nBank 1: ports 70h and 71h, registers 00h-7Fh"
                                     "\nBank 2: ports 72h and 73h, registers 00h-7Fh\nVariables: 2";
        CHECK(str(model.info(map)).find(expected) != std::string::npos);
        REQUIRE(model.rowCount(map) == 2);

        const UModelIndex first = model.index(0, 0, map);
        CHECK(model.type(first) == Types::PhoenixCmosVariable);
        CHECK(str(model.name(first)) == "11111111-1111-1111-1111-111111111111");
        CHECK(str(model.text(first)) == "TpmSaveState");
        CHECK(model.headerSize(first) == sizeof(PHOENIX_CMOS_VARIABLE) + 2 * 13);
        CHECK(str(model.info(first))
                  .find("\nVariable name: TpmSaveState\nVariable GUID: 11111111-1111-1111-1111-111111111111"
                        "\nBit offset: 1E0h\nBit size: 8\nUnknown 1: 5Ah\nUnknown 2: 01h")
              != std::string::npos);
        const UModelIndex second = model.index(1, 0, map);
        CHECK(str(model.name(second)) == "22222222-2222-2222-2222-222222222222");
        CHECK(str(model.text(second)) == "Acpi");
        CHECK(str(model.info(second)).find("\nBit offset: 200h\nBit size: 24\n") != std::string::npos);
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("What follows a map isn't part of it")
{
    const std::string map = cmosMap();
    const struct {
        std::string rest;
        bool isAlignment;
    } cases[] = {
        { std::string(1, '\0'), true },
        { std::string(3, '\0'), true },
        { std::string(4, '\0'), false },
        { "abc", false },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const UByteArray image = imageOf(map + cases[i].rest, true);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        const UModelIndex index = firstItem(model, Types::PhoenixCmosMap);
        REQUIRE(index.isValid());
        CHECK(model.headerSize(index) + model.bodySize(index) == map.size());
        CHECK(model.hasEmptyAlignmentBytes(index) == !cases[i].isAlignment);
        const int items = cases[i].isAlignment ? 1 : 2;
        CHECK(model.rowCount(model.parent(index)) == items);
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("The size of a map can leave out the last byte of the last name")
{
    const std::string map = cmosMap();
    for (UINT32 shortBy = 0; shortBy < 3; shortBy++) {
        CAPTURE(shortBy);
        std::string data = map;
        put(data, offsetof(PHOENIX_CMOS_MAP_HEADER, Size), map.size() - shortBy, 4);
        const UByteArray image = imageOf(data, true);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        const UModelIndex index = firstItem(model, Types::PhoenixCmosMap);
        REQUIRE(index.isValid() == (shortBy < 2));
        if (index.isValid())
            CHECK(model.headerSize(index) + model.bodySize(index) == map.size());
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

// Whether the data is shown as a map
static bool isMap(const std::string & data)
{
    const UByteArray image = imageOf(data, true);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(image).empty());
    return countItems(model, Types::PhoenixCmosMap) == 1;
}

TEST_CASE("Data that contradicts itself is no map")
{
    const std::string map = cmosMap();
    REQUIRE(isMap(map));
    const size_t guids = sizeof(PHOENIX_CMOS_MAP_HEADER) + 1;
    const size_t banks = guids + 2 + 2 * 16 + 1;
    const size_t variables = banks + 2 + 2 * sizeof(PHOENIX_CMOS_BANK) + 1;
    const struct {
        size_t offset;
        UINT32 value;
        size_t size;
    } changes[] = {
        { offsetof(PHOENIX_CMOS_MAP_HEADER, Size), (UINT32)map.size() + 1, 4 },
        { offsetof(PHOENIX_CMOS_MAP_HEADER, Size), UINT32_MAX, 4 },
        { offsetof(PHOENIX_CMOS_MAP_HEADER, GuidsOffset), sizeof(PHOENIX_CMOS_MAP_HEADER) - 1, 2 },
        { offsetof(PHOENIX_CMOS_MAP_HEADER, GuidsOffset), (UINT32)guids + 2, 2 },
        { offsetof(PHOENIX_CMOS_MAP_HEADER, BanksOffset), (UINT32)banks - 2, 2 },
        { offsetof(PHOENIX_CMOS_MAP_HEADER, VariablesOffset), (UINT32)variables - 2, 2 },
        { offsetof(PHOENIX_CMOS_MAP_HEADER, VariablesOffset), UINT16_MAX, 2 },
        { guids, 3, 2 },             // More GUIDs than fit in front of the banks
        { guids, 1, 2 },             // The second variable has none
        { variables, 0, 2 },         // Without variables
        { variables, 1, 2 },         // Something behind the last variable
        { variables, 3, 2 },         // A variable behind the end
        { variables + 2, 2, 1 },     // Without a GUID
        { variables + 2 + 7, 0, 2 }, // Without a name
        { map.size() - 2, 'x', 2 },  // A name without an end
    };
    for (size_t i = 0; i < sizeof(changes) / sizeof(changes[0]); i++) {
        CAPTURE(i);
        std::string data = map;
        put(data, changes[i].offset, changes[i].value, changes[i].size);
        CHECK_FALSE(isMap(data));
    }
    CHECK_FALSE(isMap(map.substr(0, sizeof(PHOENIX_CMOS_MAP_HEADER) - 1)));
    CHECK_FALSE(isMap(map.substr(0, map.size() - 1)));

    std::vector<std::string> threeBanks = twoBanks();
    threeBanks.push_back(bank(0x74));
    CHECK_FALSE(isMap(cmosMap(threeBanks)));

    CHECK_FALSE(isMap(cmosMap(twoBanks(), std::vector<std::string>())));
    CHECK_FALSE(isMap(cmosMap(twoBanks(), std::vector<std::string>(1, variable(0, 8, 0, "")))));
}

TEST_CASE("The parts of a map follow each other without a gap or an overlap")
{
    const std::string separator(1, '\0');
    const std::string end = table(twoBanks()) + separator + table(twoVariables());
    const UINT32 banksSize = 2 + 2 * sizeof(PHOENIX_CMOS_BANK) + 1;
    const size_t guidsOffsetAt = offsetof(PHOENIX_CMOS_MAP_HEADER, GuidsOffset);
    const struct {
        UINT32 guidsOffset;
        UINT32 guidsSize; // With the number in front of them, the byte behind them and a gap
        bool isMap;
    } cases[] = {
        { sizeof(PHOENIX_CMOS_MAP_HEADER), 2 + 2 * 16 + 1, true },
        { sizeof(PHOENIX_CMOS_MAP_HEADER), 2 + 2 * 16 + 2, false },
        // The offset of the GUIDs is their number, too, and they begin in the header
        { (UINT32)guidsOffsetAt, 2 + (UINT32)guidsOffsetAt * 16 + 1, false },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const UINT32 banksOffset = cases[i].guidsOffset + cases[i].guidsSize;
        std::string map(banksOffset, '\0');
        put(map, sizeof(PHOENIX_CMOS_MAP_HEADER), 2, 2);
        put(map, offsetof(PHOENIX_CMOS_MAP_HEADER, Size), banksOffset + end.size(), 4);
        put(map, guidsOffsetAt, cases[i].guidsOffset, 2);
        put(map, offsetof(PHOENIX_CMOS_MAP_HEADER, BanksOffset), banksOffset, 2);
        put(map, offsetof(PHOENIX_CMOS_MAP_HEADER, VariablesOffset), banksOffset + banksSize, 2);
        CHECK(isMap(map + end) == cases[i].isMap);
    }
}

TEST_CASE("Only the file of the map's GUID is read as one")
{
    const std::string file = ffsFile(0x11, EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, cmosMap()));
    const UByteArray image = toBytes(ffsVolume(std::vector<std::string>(1, file), 0x1000));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(countItems(model, Types::PhoenixCmosMap) == 0);
}

TEST_SUITE_END();

}
