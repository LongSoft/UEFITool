/* microsoft_region_list_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 List of flash regions in update capsules for Surface devices.
 */

#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffsparser.h"
#include "../../parserinvariants.h"
#include "../../resolver.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "microsoft_region_list.h"

namespace {

TEST_SUITE_BEGIN("microsoft_region_list");

static std::string listHeader(const UINT8 version, const size_t listSize, const UINT8 count)
{
    return std::string("UCUH") + (char)version + (char)listSize + '\0' + (char)count;
}

static std::string region(const UINT32 offset, const UINT32 size)
{
    std::string entry(sizeof(SURFACE_REGION), '\0');
    put(entry, 0, offset, sizeof(offset));
    put(entry, sizeof(offset), size, sizeof(size));
    return entry;
}

static std::string namedRegion(const char* name, const UINT32 offset, const UINT32 size)
{
    return std::string(name) + region(offset, size);
}

struct Item {
    std::string name;
    std::string info;
    UINT32 offset;
    UINT32 size;
};

// The list and its entries, or nothing if there is no list. A volume follows at an aligned offset
static std::vector<Item> parsedList(const std::string & list)
{
    const std::vector<std::string> noFiles;
    const UByteArray image = toBytes(padTo(list, 0x200, '\xFF') + ffsVolume(noFiles, 0x1000));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(parser.getMessages().empty());
    CHECK(ParserInvariants(&model).verify(image).empty());
    CHECK(countItems(model, Types::Volume) == 1);

    std::vector<Item> items;
    if (countItems(model, Types::SurfaceRegionList) == 0)
        return items;
    const UModelIndex index = firstItem(model, Types::SurfaceRegionList);
    const Item listItem = { str(model.name(index)), str(model.info(index)), model.offset(index),
                            model.fullSize(index) };
    items.push_back(listItem);
    for (int i = 0; i < model.rowCount(index); i++) {
        const UModelIndex entry = model.index(i, 0, index);
        CHECK(model.type(entry) == Types::SurfaceRegionListEntry);
        const Item entryItem = { str(model.name(entry)), str(model.info(entry)), model.offset(entry),
                                 model.fullSize(entry) };
        items.push_back(entryItem);
    }
    return items;
}

static bool holds(const std::string & text, const std::string & part)
{
    return text.find(part) != std::string::npos;
}

TEST_CASE("A list of regions without names counts their offsets from its end")
{
    const std::vector<Item> items = parsedList(listHeader(1, 0x18, 0) + region(0, 0x800) + region(0x800, 0x700));
    REQUIRE(items.size() == 3);
    CHECK(items[0].name == "Surface region list");
    CHECK(items[0].size == 0x18);
    CHECK(holds(items[0].info, "\nVersion: 1\nEntry count: 2"));
    CHECK(items[1].name == "Region");
    CHECK(items[1].offset == 8);
    CHECK(items[1].size == 8);
    CHECK(holds(items[1].info, "\nRegion offset: 0h\nRegion size: 800h (2048)\nRegion base: 18h"));
    CHECK(items[2].offset == 0x10);
    CHECK(holds(items[2].info, "\nRegion offset: 800h\nRegion size: 700h (1792)\nRegion base: 818h"));
}

TEST_CASE("A list of regions with names counts their offsets from its start")
{
    const std::vector<Item> items =
        parsedList(listHeader(2, 0x20, 2) + namedRegion("TSWP", 0x20, 0x800) + namedRegion("_DXE", 0x820, 0x700));
    REQUIRE(items.size() == 3);
    CHECK(items[0].size == 0x20);
    CHECK(holds(items[0].info, "\nVersion: 2\nEntry count: 2"));
    CHECK(items[1].name == "TSWP");
    CHECK(items[1].offset == 8);
    CHECK(items[1].size == 12);
    CHECK(holds(items[1].info, "\nRegion offset: 20h\nRegion size: 800h (2048)\nRegion base: 20h"));
    CHECK(items[2].name == "_DXE");
    CHECK(items[2].offset == 0x14);
    CHECK(holds(items[2].info, "\nRegion offset: 820h\nRegion size: 700h (1792)\nRegion base: 820h"));
}

TEST_CASE("The regions of a list lead to the items at their starts")
{
    const std::string volume = ffsVolume(std::vector<std::string>(), 0x1000);
    const std::string lists[] = {
        listHeader(1, 0x18, 0) + region(0, 0x1000) + region(0x1000, 0x1000),
        listHeader(2, 0x20, 2) + namedRegion("TSWP", 0x20, 0x1000) + namedRegion("_DXE", 0x1020, 0x1000),
    };
    for (size_t i = 0; i < sizeof(lists) / sizeof(lists[0]); i++) {
        CAPTURE(i);
        const UByteArray image = toBytes(lists[i] + volume + volume);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        const UModelIndex list = firstItem(model, Types::SurfaceRegionList);
        REQUIRE(model.rowCount(list) == 2);
        for (int row = 0; row < 2; row++) {
            CAPTURE(row);
            const std::vector<ReferencedItem> items = referencedItems(&model, model.index(row, 0, list));
            REQUIRE(items.size() == 1);
            CHECK(model.type(items[0].item) == Types::Volume);
            CHECK(model.base(items[0].item) == lists[i].size() + row * volume.size());
        }
    }
}

TEST_CASE("The base of a region past the end of the address space isn't cut")
{
    const std::vector<Item> items = parsedList(listHeader(1, 0x18, 0) + region(0, 0x800) + region(0xFFFFFFFF, 1));
    REQUIRE(items.size() == 3);
    CHECK(holds(items[2].info, "\nRegion base: 100000017h"));
}

TEST_CASE("A list has as many entries as its size allows, up to 16")
{
    for (size_t count = 16; count <= 17; count++) {
        CAPTURE(count);
        std::string named;
        std::string unnamed;
        for (size_t i = 0; i < count; i++) {
            named += namedRegion("_DXE", (UINT32)(8 + 12 * count), 0x100);
            unnamed += region(0, 0x100);
        }
        const size_t expected = count == 16 ? 17 : 0;
        CHECK(parsedList(listHeader(1, 8 + 8 * count, 0) + unnamed).size() == expected);
        CHECK(parsedList(listHeader(2, 8 + 12 * count, (UINT8)count) + named).size() == expected);
    }
}

TEST_CASE("Data that only start like a list of regions are none")
{
    const std::string named = namedRegion("TSWP", 0x14, 0x800);
    const std::string unnamed = region(0, 0x800);
    REQUIRE(parsedList(listHeader(2, 0x14, 1) + named).size() == 2);
    REQUIRE(parsedList(listHeader(1, 0x10, 0) + unnamed).size() == 2);
    std::string data;
    SUBCASE("Unknown version")
    {
        data = listHeader(3, 0x14, 1) + named;
    }
    SUBCASE("Version 0")
    {
        data = listHeader(0, 0x14, 1) + named;
    }
    SUBCASE("No entries")
    {
        data = listHeader(1, 8, 0);
    }
    SUBCASE("Less than a header")
    {
        data = listHeader(1, 7, 0) + unnamed;
    }
    SUBCASE("Size between two counts")
    {
        data = listHeader(1, 0x14, 0) + unnamed + unnamed;
    }
    SUBCASE("Count of another size")
    {
        data = listHeader(2, 0x14, 2) + named;
    }
    SUBCASE("First region without a name elsewhere")
    {
        data = listHeader(1, 0x10, 0) + region(8, 0x800);
    }
    SUBCASE("First region with a name elsewhere")
    {
        data = listHeader(2, 0x14, 1) + namedRegion("TSWP", 0x18, 0x800);
    }
    CHECK(parsedList(data).empty());
}

TEST_CASE("A list cut short is none")
{
    const std::vector<std::string> noFiles;
    const std::string list = listHeader(2, 0x14, 1) + namedRegion("TSWP", 0x14, 0x800);
    for (size_t size = 4; size < list.size(); size++) {
        CAPTURE(size);
        const UByteArray image = toBytes(ffsVolume(noFiles, 0x1000) + list.substr(0, size));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        CHECK(countItems(model, Types::SurfaceRegionList) == 0);
    }
}

TEST_SUITE_END();

}
