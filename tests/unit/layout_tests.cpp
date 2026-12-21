/* layout_tests.cpp

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.


 Tests of placing the items of a container.
 */

#include <vector>

#include "../../common/layout.h"
#include "unit_tests.h"

namespace {

TEST_SUITE_BEGIN("layout");

static LayoutItem itemAt(const UINT32 offset, const UINT32 size, const bool isFixed = false)
{
    const LayoutItem item = { size, 8, 0, offset, isFixed, false };
    return item;
}

// A volume of 1000h bytes with files of 100h, with room of 100h behind the second and behind the last one
static std::vector<LayoutItem> volumeFiles()
{
    const UINT32 offsets[] = { 0x48, 0x148, 0x348, 0x448 };
    std::vector<LayoutItem> items;
    for (size_t i = 0; i < 4; i++)
        items.push_back(itemAt(offsets[i], 0x100));
    return items;
}

static const LayoutRules volumeRules = { 0x48, 0x1000, 8, 24 };

static std::vector<UINT32> placesOf(const std::vector<LayoutItem> & items, const LayoutRules & rules = volumeRules)
{
    const Layout layout = placeItems(items, rules);
    CHECK(layout.missing == 0);
    return layout.offsets;
}

static std::vector<UINT32> numbers(const UINT32 a, const UINT32 b, const UINT32 c, const UINT32 d)
{
    const UINT32 all[] = { a, b, c, d };
    return std::vector<UINT32>(all, all + 4);
}

TEST_CASE("Items that didn't change stay where they are")
{
    CHECK(placesOf(volumeFiles()) == numbers(0x48, 0x148, 0x348, 0x448));
    CHECK(placesOf(std::vector<LayoutItem>()).empty());
}

TEST_CASE("The items behind a larger one move up to the next room")
{
    std::vector<LayoutItem> items = volumeFiles();
    items[0].size = 0x181; // Ends at 1C9h, and the next begins at a multiple of 8
    CHECK(placesOf(items) == numbers(0x48, 0x1D0, 0x348, 0x448));
    // What is left of the room has to hold a pad file, or nothing
    items[0].size = 0x1F0;
    CHECK(placesOf(items) == numbers(0x48, 0x238, 0x338, 0x438));
    items[0].size = 0x200;
    CHECK(placesOf(items) == numbers(0x48, 0x248, 0x348, 0x448));
}

TEST_CASE("Behind a smaller item nothing moves if the room can hold a pad file")
{
    std::vector<LayoutItem> items = volumeFiles();
    items[0].size = 0x80;
    CHECK(placesOf(items) == numbers(0x48, 0x148, 0x348, 0x448));
    items[0].size = 0xF0;
    CHECK(placesOf(items) == numbers(0x48, 0x138, 0x348, 0x448));
    items[1].isFixed = true;
    CHECK(placeItems(items, volumeRules).missing == 8);
}

TEST_CASE("Items in front make room when one behind stays")
{
    std::vector<LayoutItem> items = volumeFiles();
    items[3].isFixed = true;
    items[2].size = 0x140;
    CHECK(placesOf(items) == numbers(0x48, 0x148, 0x248, 0x448));
    items[2].size = 0x200;
    CHECK(placesOf(items) == numbers(0x48, 0x148, 0x248, 0x448));
    items[2].size = 0x208;
    const Layout layout = placeItems(items, volumeRules);
    CHECK(layout.offsets.empty());
    CHECK(layout.missing == 8);
    CHECK(layout.blockedBy == 3);
}

TEST_CASE("An item that needs room in front of it gets as much as a pad file takes")
{
    std::vector<LayoutItem> items = volumeFiles();
    items[3].isFixed = true;
    items[3].needsRoom = true;
    items[2].size = 0x1E8; // Leaves 18h in front of the last one
    CHECK(placesOf(items) == numbers(0x48, 0x148, 0x248, 0x448));
    items[2].size = 0x200;
    const Layout layout = placeItems(items, volumeRules);
    CHECK(layout.offsets.empty());
    CHECK(layout.missing == 24);
    CHECK(layout.blockedBy == 3);
}

TEST_CASE("Room on both sides of a larger item is taken together")
{
    std::vector<LayoutItem> items;
    items.push_back(itemAt(0x48, 0x100));
    items.push_back(itemAt(0x248, 0x100)); // 100h of room in front
    items.push_back(itemAt(0x348, 0x100));
    items.push_back(itemAt(0x548, 0x100, true)); // And behind
    items[1].size = 0x280;
    CHECK(placesOf(items) == numbers(0x48, 0x148, 0x3C8, 0x548));
}

TEST_CASE("The end of the container is in the way of the last item")
{
    std::vector<LayoutItem> items = volumeFiles();
    items[3].size = 0x1000 - 0x448;
    CHECK(placesOf(items) == numbers(0x48, 0x148, 0x348, 0x448));
    items[1].size = 0x208;
    const Layout layout = placeItems(items, volumeRules);
    CHECK(layout.missing == 8);
    CHECK(layout.blockedBy == 4);
}

TEST_CASE("The data of an item is aligned, and not its header")
{
    std::vector<LayoutItem> items = volumeFiles();
    items[3].alignment = 0x100;
    items[3].alignedOffset = 0x18;
    items[3].offset = 0x4E8;
    items[2].size = 0x1A8;
    // The larger item moves, and the next one stays
    CHECK(placesOf(items) == numbers(0x48, 0x148, 0x248, 0x4E8));
    // If it has to stay, it ends at 4F0h, and the data behind it goes to 600h
    items[2].isFixed = true;
    CHECK(placesOf(items) == numbers(0x48, 0x148, 0x348, 0x5E8));
    // Room of 8 bytes can't hold a pad file, so it goes one place further
    items[2].size = 0x298;
    CHECK(placesOf(items) == numbers(0x48, 0x148, 0x348, 0x6E8));
}

TEST_CASE("A new item gets a place between its neighbors")
{
    std::vector<LayoutItem> items = volumeFiles();
    items.insert(items.begin() + 2, itemAt(UINT32_MAX, 0x80));
    const std::vector<UINT32> offsets = placesOf(items);
    REQUIRE(offsets.size() == 5);
    CHECK(offsets[1] == 0x148);
    CHECK(offsets[2] == 0x248);
    CHECK(offsets[3] == 0x348);
}

TEST_CASE("Without pad files the items follow each other")
{
    const LayoutRules rules = { 0x18, 0x1000, 4, 0 };
    std::vector<LayoutItem> items;
    const UINT32 sizes[] = { 0x11, 0x20, 0x30, 0x40 };
    for (size_t i = 0; i < 4; i++) {
        items.push_back(itemAt(0x18, sizes[i]));
        items.back().alignment = 4;
    }
    CHECK(placesOf(items, rules) == numbers(0x18, 0x2C, 0x4C, 0x7C));
    // One that stays needs the others to end right in front of it
    items[3].isFixed = true;
    items[3].offset = 0x7C;
    CHECK(placesOf(items, rules) == numbers(0x18, 0x2C, 0x4C, 0x7C));
    items[1].size = 0x1C;
    CHECK(placeItems(items, rules).blockedBy == 3);
    CHECK(placeItems(items, rules).offsets.empty());
}

TEST_SUITE_END();

}
