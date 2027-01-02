/* intel_image_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of Intel images: their regions and the data between them.
 */

#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffsparser.h"
#include "../../messages.h"
#include "../../parserinvariants.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "intel_image.h"

namespace {

TEST_SUITE_BEGIN("intel_image");

// The name, offset and size of each item in an Intel image, with what its info says is missing at the end
static std::vector<std::string> imageItems(const std::string & bytes, FfsParser & parser, TreeModel & model)
{
    CHECK(parser.parse(toBytes(bytes)) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(toBytes(bytes)).empty());
    const UModelIndex root = model.index(0, 0);
    REQUIRE(model.subtype(root) == Subtypes::IntelImage);
    std::vector<std::string> items;
    for (int row = 0; row < model.rowCount(root); row++) {
        const UModelIndex item = model.index(row, 0, root);
        std::string line = str(model.name(item) + usprintf(" %Xh %Xh", model.offset(item), model.fullSize(item)));
        const std::string info = str(model.info(item));
        const size_t missing = info.find("Missing at the end: ");
        if (missing != std::string::npos)
            line += ", missing " + info.substr(missing + 20, info.find('\n', missing) - missing - 20);
        items.push_back(line);
    }
    return items;
}

TEST_CASE("An Intel image of which only a part is in the file shows the regions that are there")
{
    // The ME region is in blocks 1 and 2, the BIOS region in blocks 3 to 6 and region 13 in blocks 7 and 8
    std::vector<std::vector<UINT16>> regions;
    regions.push_back(region(0, 0, 0));
    regions.push_back(region(2, 1, 2));
    regions.push_back(region(1, 3, 6));
    regions.push_back(region(13, 7, 8));
    const std::string whole = intelDescriptor(regions)
        + std::string(0x2000, '\x5A')
        + ffsVolume(std::vector<std::string>(), 0x4000)
        + std::string(0x2000, '\x5A');
    const struct {
        size_t size;
        const char* items;
        size_t outside;  // Messages about regions that aren't in the file at all
        const char* cut; // The region that goes on behind its end, or NULL
    } cases[] = {
        { 0x9000,
          "Descriptor region 0h 1000h|ME region 1000h 2000h|BIOS region 3000h 4000h|Reserved1 region 7000h 2000h|",
          0, NULL },
        { 0x8000,
          "Descriptor region 0h 1000h|ME region 1000h 2000h|BIOS region 3000h 4000h|"
          "Reserved1 region 7000h 1000h, missing 1000h (4096)|",
          0, "Reserved1" },
        { 0x7000, "Descriptor region 0h 1000h|ME region 1000h 2000h|BIOS region 3000h 4000h|", 1, NULL },
        { 0x4800,
          "Descriptor region 0h 1000h|ME region 1000h 2000h|BIOS region 3000h 1800h, missing 2800h (10240)|", 1,
          "BIOS" },
        { 0x3000, "Descriptor region 0h 1000h|ME region 1000h 2000h|", 2, NULL },
        { 0x2000, "Descriptor region 0h 1000h|ME region 1000h 1000h, missing 1000h (4096)|", 2, "ME" },
        { 0x1000, "Descriptor region 0h 1000h|", 3, NULL },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        TreeModel model;
        FfsParser parser(&model);
        const std::vector<std::string> items = imageItems(whole.substr(0, cases[i].size), parser, model);
        std::string all;
        for (size_t k = 0; k < items.size(); k++)
            all += items[k] + "|";
        CHECK(all == cases[i].items);
        const std::string hint = " the opened image. If your system uses dual-chip storage, please append";
        CHECK(messageCount(parser, "region is located outside of" + hint) == cases[i].outside);
        const int cutMessages = cases[i].cut ? 1 : 0;
        CHECK(messageCount(parser, "region goes on behind the end of" + hint) == cutMessages);
        if (cases[i].cut)
            CHECK(hasMessage(parser, std::string(cases[i].cut) + " region goes on behind the end of"));
    }
}

TEST_CASE("A descriptor with a BIOS region as long as the image is Gigabyte's only if that region starts at 0")
{
    // Gigabyte's descriptor gives the BIOS region the whole flash, and it starts where the ME region ends
    std::vector<std::vector<UINT16>> regions;
    regions.push_back(region(2, 1, 1));
    regions.push_back(region(1, 0, 3));
    const std::string contents = std::string(0x1000, '\x5A') + ffsVolume(std::vector<std::string>(), 0x2000);
    TreeModel model;
    FfsParser parser(&model);
    std::vector<std::string> items = imageItems(intelDescriptor(regions) + contents, parser, model);
    REQUIRE(items.size() == 3);
    CHECK(items[2] == "BIOS region 2000h 2000h");

    // The first of two chips can be as long as the BIOS region in the second one
    regions[1] = region(1, 4, 7);
    TreeModel halfModel;
    FfsParser halfParser(&halfModel);
    items = imageItems(intelDescriptor(regions) + contents, halfParser, halfModel);
    REQUIRE(items.size() == 3);
    // So its volume is in no region
    CHECK(items[2] == "8C8CE578-8A3D-4F1C-9935-896185C32DD3 2000h 2000h");
    CHECK(messageCount(halfParser, "BIOS region is located outside of the opened image") == 1);
}

TEST_CASE("Gigabyte's BIOS region has no bytes when the ME region ends with the image, which is a warning")
{
    const struct {
        UINT16 meLast;
        const char* items;
        const char* messages; // About the image
    } cases[] = {
        { 2, "Descriptor region 0h 1000h|ME region 1000h 2000h|BIOS region 3000h 1000h|", "" },
        { 3, "Descriptor region 0h 1000h|ME region 1000h 3000h|", "IFD-010 warning\n" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::vector<std::vector<UINT16>> regions;
        regions.push_back(region(Subtypes::MeRegion, 1, cases[i].meLast));
        regions.push_back(region(Subtypes::BiosRegion, 0, 3));
        TreeModel model;
        FfsParser parser(&model);
        const std::vector<std::string> items = imageItems(
            intelDescriptor(regions) + std::string(0x2000, '\x5A') + ffsVolume(std::vector<std::string>(), 0x1000),
            parser, model);
        std::string all;
        for (size_t k = 0; k < items.size(); k++)
            all += items[k] + "|";
        CHECK(all == cases[i].items);
        CHECK(messagesAbout(parser, model.index(0, 0)) == cases[i].messages);
    }
}

TEST_CASE("A descriptor that places no BIOS region, or a region over itself, makes no Intel image")
{
    // First and last 4 KB block of the regions, in an image of 4 blocks. A last block 0 is no region
    const struct {
        UINT16 me[2];
        UINT16 bios[2];
        const char* messages; // About no item
        const char* text;
    } cases[] = {
        { { 1, 1 }, { 2, 3 }, "", NULL },
        // The BIOS region of Gigabyte's descriptor starts where the ME region ends
        { { 1, 1 }, { 0, 3 }, "", NULL },
        { { 1, 0 }, { 0, 3 }, "IFD-006 warning\n", "Can't determine BIOS region start" },
        { { 1, 1 }, { 2, 0 }, "IFD-007 error\n", "BIOS region not found in descriptor" },
        { { 1, 1 }, { 3, 2 }, "IFD-007 error\n", "BIOS region not found in descriptor" },
        // An erased entry is no region either
        { { 0xFFFF, 0xFFFF }, { 2, 3 }, "", NULL },
        { { 1, 1 }, { 0xFFFF, 0xFFFF }, "IFD-007 error\n", "BIOS region not found in descriptor" },
        { { 0, 1 }, { 2, 3 }, "IFD-008 error\n", "ME region has intersection with flash descriptor" },
        { { 3, 3 }, { 0, 2 }, "IFD-008 error\n", "BIOS region has intersection with flash descriptor" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::vector<std::vector<UINT16>> regions;
        regions.push_back(region(Subtypes::MeRegion, cases[i].me[0], cases[i].me[1]));
        regions.push_back(region(Subtypes::BiosRegion, cases[i].bios[0], cases[i].bios[1]));
        const UByteArray image = toBytes(intelDescriptor(regions)
                                         + std::string(0x1000, '\x5A')
                                         + ffsVolume(std::vector<std::string>(), 0x2000));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        CHECK(messagesAbout(parser, UModelIndex()) == cases[i].messages);
        if (cases[i].text)
            CHECK(hasMessage(parser, cases[i].text));
        // The volume is found either way
        const UINT8 subtype = cases[i].text ? Subtypes::UefiImage : Subtypes::IntelImage;
        CHECK(model.subtype(model.index(0, 0)) == subtype);
        CHECK(countItems(model, Types::Volume) == 1);
    }
}

TEST_CASE("An ME region of one byte value only is empty, which is a warning, and isn't searched for a layout")
{
    const struct {
        char fill;
        char last;
        const char* state; // Nothing for a region that isn't empty
        const char* messages;
    } cases[] = {
        { '\xFF', '\xFF', "State: empty (FFh)", "ME-001 warning\n" },
        { '\0', '\0', "State: empty (00h)", "ME-001 warning\n" },
        { '\xFF', '\0', NULL, "ME-006 warning\n" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string bytes = intelImage(false);
        bytes.replace(0x1000, 0x1000, std::string(0xFFF, cases[i].fill) + cases[i].last);
        TreeModel model;
        FfsParser parser(&model);
        const std::vector<std::string> items = imageItems(bytes, parser, model);
        REQUIRE(items.size() == 3);
        CHECK(items[1] == "ME region 1000h 1000h");
        const UModelIndex me = model.index(1, 0, model.index(0, 0));
        CHECK(messagesAbout(parser, me) == cases[i].messages);
        const std::string info = str(model.info(me));
        if (cases[i].state)
            CHECK(info.find(cases[i].state) != std::string::npos);
        else
            CHECK(info.find("State") == std::string::npos);
    }
}

TEST_CASE("A GbE region cut short before its MAC address and version is an item all the same")
{
    // The image ends 5 bytes into the GbE region in block 3, too few for the MAC address
    std::vector<std::vector<UINT16>> regions;
    regions.push_back(region(Subtypes::MeRegion, 1, 1));
    regions.push_back(region(Subtypes::BiosRegion, 2, 2));
    regions.push_back(region(Subtypes::GbeRegion, 3, 3));
    const std::string bytes = intelDescriptor(regions)
        + std::string(0x1000, '\x5A')
        + ffsVolume(std::vector<std::string>(), 0x1000)
        + std::string(5, '\x11');
    TreeModel model;
    FfsParser parser(&model);
    const std::vector<std::string> items = imageItems(bytes, parser, model);
    REQUIRE(items.size() == 4);
    CHECK(items[2] == "BIOS region 2000h 1000h");
    CHECK(items[3] == "GbE region 3000h 5h, missing FFBh (4091)");
}

TEST_CASE("An erased GbE region says that it is empty, and has neither a MAC address nor a version")
{
    std::vector<std::vector<UINT16>> regions;
    regions.push_back(region(Subtypes::BiosRegion, 1, 1));
    regions.push_back(region(Subtypes::GbeRegion, 2, 2));
    const std::string start = intelDescriptor(regions) + ffsVolume(std::vector<std::string>(), 0x1000);
    std::string settings(0x1000, '\xFF');
    settings.replace(0, 6, "\x02\x11\x22\x33\x44\x55");
    settings.replace(10, 2, std::string("\x34\x12", 2));
    const std::string contents[] = { std::string(0x1000, '\xFF'), settings };
    for (int i = 0; i < 2; i++) {
        CAPTURE(i);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(start + contents[i])) == U_SUCCESS);
        const UModelIndex root = model.index(0, 0);
        const UModelIndex gbe = model.index(model.rowCount(root) - 1, 0, root);
        REQUIRE(model.subtype(gbe) == Subtypes::GbeRegion);
        const std::string info = str(model.info(gbe));
        CHECK((info.find("State: empty (FFh)") != std::string::npos) == (i == 0));
        CHECK((info.find("MAC: 02:11:22:33:44:55\nVersion: ") != std::string::npos) == (i == 1));
        CHECK((info.find("Version") != std::string::npos) == (i == 1));
    }
}

TEST_CASE("The messages about regions behind the end of an Intel image are about the image item")
{
    // The image ends 5 bytes into the GbE region in block 3, and the PDR region in block 4 is wholly behind it
    std::vector<std::vector<UINT16>> regions;
    regions.push_back(region(Subtypes::MeRegion, 1, 1));
    regions.push_back(region(Subtypes::BiosRegion, 2, 2));
    regions.push_back(region(Subtypes::GbeRegion, 3, 3));
    regions.push_back(region(Subtypes::PdrRegion, 4, 4));
    const std::string bytes = intelDescriptor(regions)
        + std::string(0x1000, '\x5A')
        + ffsVolume(std::vector<std::string>(), 0x1000)
        + std::string(5, '\x11');
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(bytes)) == U_SUCCESS);
    const UModelIndex image = model.index(0, 0);
    REQUIRE(model.subtype(image) == Subtypes::IntelImage);
    CHECK(countMessages(parser, "GbE region goes on behind the end of the opened image", image) == 1);
    CHECK(countMessages(parser, "PDR region is located outside of the opened image", image) == 1);
}

TEST_CASE("The messages about regions of an Intel image that can't be used are about no item")
{
    // The BIOS region overlaps the ME region, so there is no image item for the messages to be about
    std::vector<std::vector<UINT16>> regions;
    regions.push_back(region(Subtypes::MeRegion, 1, 2));
    regions.push_back(region(Subtypes::BiosRegion, 2, 3));
    const std::string bytes = intelDescriptor(regions) + std::string(0x3000, '\x5A');
    TreeModel model;
    FfsParser parser(&model);
    (void)parser.parse(toBytes(bytes));
    const std::vector<Message> messages = parser.getMessages();
    size_t overlaps = 0;
    for (size_t i = 0; i < messages.size(); i++) {
        if (messages[i].number != IntelImageMessages::RegionsOverlap)
            continue;
        CHECK(!messages[i].index.isValid());
        overlaps++;
    }
    CHECK(overlaps == 1);
}

// A region with the firmware of an Ethernet controller, which starts with the words that place its areas: each has
// an offset and the size of one of its two copies, in 4 KB units
static std::string ethernetRegion(const UINT16 controlWord, const std::vector<UINT16> & areas, const size_t size)
{
    std::string firmware(size, '\x5A');
    put(firmware, 0, controlWord, sizeof(UINT16));
    for (size_t i = 0; i < areas.size(); i++)
        put(firmware, 0x84 + i * sizeof(UINT16), areas[i], sizeof(UINT16));
    return firmware;
}

TEST_CASE("Region 10 is the 10GbE2 region when it holds the firmware of an Ethernet controller")
{
    const struct {
        UINT8 region;
        UINT16 controlWord;
        UINT16 areas[6];
        const char* name;
    } cases[] = {
        { Subtypes::IeRegion, 0x0040, { 0x8001, 1, 0x8003, 1, 0x8005, 1 }, "10GbE2" },
        // A gap between the areas and behind them, and an area with two pages for each copy
        { Subtypes::IeRegion, 0x0078, { 0x8001, 1, 0x8004, 1, 0x8006, 1 }, "10GbE2" },
        { Subtypes::IeRegion, 0x0040, { 0x8000, 2, 0x8004, 1, 0x8006, 1 }, "10GbE2" },
        // The control word isn't valid
        { Subtypes::IeRegion, 0x0000, { 0x8001, 1, 0x8003, 1, 0x8005, 1 }, "IE" },
        { Subtypes::IeRegion, 0x0080, { 0x8001, 1, 0x8003, 1, 0x8005, 1 }, "IE" },
        { Subtypes::IeRegion, 0x00C0, { 0x8001, 1, 0x8003, 1, 0x8005, 1 }, "IE" },
        // An offset in words instead of 4 KB units, an area without a size, two that overlap, and one that goes
        // on behind the end of the region
        { Subtypes::IeRegion, 0x0040, { 0x8001, 1, 0x8003, 1, 0x0005, 1 }, "IE" },
        { Subtypes::IeRegion, 0x0040, { 0x8001, 1, 0x8003, 0, 0x8005, 1 }, "IE" },
        { Subtypes::IeRegion, 0x0040, { 0x8001, 1, 0x8002, 1, 0x8005, 1 }, "IE" },
        { Subtypes::IeRegion, 0x0040, { 0x8001, 1, 0x8003, 1, 0x8007, 1 }, "IE" },
        { Subtypes::IeRegion, 0x0040, { 0x8001, 1, 0x8003, 1, 0x8005, 0xFFFF }, "IE" },
        // Only region 10 is told by what it holds
        { Subtypes::Tgbe1Region, 0x0040, { 0x8001, 1, 0x8003, 1, 0x8005, 1 }, "10GbE1" },
        { Subtypes::Reserved1Region, 0x0040, { 0x8001, 1, 0x8003, 1, 0x8005, 1 }, "Reserved1" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::vector<std::vector<UINT16>> regions;
        regions.push_back(region(cases[i].region, 1, 8));
        regions.push_back(region(Subtypes::BiosRegion, 9, 9));
        const std::vector<UINT16> areas(cases[i].areas, cases[i].areas + 6);
        const std::string bytes = intelDescriptor(regions)
            + ethernetRegion(cases[i].controlWord, areas, 0x8000)
            + ffsVolume(std::vector<std::string>(), 0x1000);
        TreeModel model;
        FfsParser parser(&model);
        const std::vector<std::string> items = imageItems(bytes, parser, model);
        REQUIRE(items.size() == 3);
        const std::string name = cases[i].name;
        CHECK(items[1] == name + " region 1000h 8000h");
        const UModelIndex item = model.index(1, 0, model.index(0, 0));
        CHECK(str(itemSubtypeToUString(Types::Region, model.subtype(item))) == name);
        const std::string info = str(model.info(model.index(0, 0, model.index(0, 0))));
        CHECK(info.find("\n" + name + " region offset: 1000h\n") != std::string::npos);
    }
}

TEST_CASE("Region 10 too short for the words of an Ethernet controller's firmware stays the IE region")
{
    // The image ends before the last of the words
    std::vector<std::vector<UINT16>> regions;
    regions.push_back(region(Subtypes::BiosRegion, 1, 1));
    regions.push_back(region(Subtypes::IeRegion, 2, 9));
    const UINT16 words[] = { 0x8001, 1, 0x8003, 1, 0x8005, 1 };
    const std::string firmware = ethernetRegion(0x0040, std::vector<UINT16>(words, words + 6), 0x8000);
    const std::string bytes = intelDescriptor(regions) + ffsVolume(std::vector<std::string>(), 0x1000);
    TreeModel model;
    FfsParser parser(&model);
    const std::vector<std::string> items = imageItems(bytes + firmware.substr(0, 0x8F), parser, model);
    REQUIRE(items.size() == 3);
    CHECK(items[2] == "IE region 2000h 8Fh, missing 7F71h (32625)");
}

TEST_CASE("A region no parser is made for is searched for volumes like other raw data")
{
    const UINT8 types[] = { Subtypes::EcRegion, Subtypes::Reserved2Region };
    for (size_t i = 0; i < sizeof(types) / sizeof(types[0]); i++) {
        CAPTURE(i);
        std::vector<std::vector<UINT16>> regions;
        regions.push_back(region(types[i], 1, 2));
        regions.push_back(region(Subtypes::BiosRegion, 3, 3));
        const std::string volume = ffsVolume(std::vector<std::string>(), 0x1000);
        const UByteArray image = toBytes(
            intelDescriptor(regions) + std::string(0x800, '\x5A') + volume + std::string(0x800, '\xFF') + volume);
        TreeModel model;
        FfsParser parser(&model);
        (void)parser.parse(image);
        REQUIRE(countItems(model, Types::Volume) == 2);
        const UModelIndex found = firstItem(model, Types::Volume);
        CHECK(model.subtype(found.parent()) == types[i]);
        CHECK(model.offset(found) == 0x800);
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("Data outside of every region of an Intel image is searched for volumes like other raw data")
{
    // Block 2 is in no region, and so are the two blocks behind the BIOS region in block 3
    std::vector<std::vector<UINT16>> regions;
    regions.push_back(region(Subtypes::EcRegion, 1, 1));
    regions.push_back(region(Subtypes::BiosRegion, 3, 3));
    const std::string volume = ffsVolume(std::vector<std::string>(), 0x800);
    const std::string junk(0x800, '\x5A');
    const UByteArray image = toBytes(intelDescriptor(regions)
                                     + std::string(0x1000, '\x5A')
                                     + junk
                                     + volume
                                     + ffsVolume(std::vector<std::string>(), 0x1000)
                                     + volume
                                     + junk
                                     + std::string(0x1000, '\x5A'));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex root = model.index(0, 0);
    REQUIRE(model.subtype(root) == Subtypes::IntelImage);
    REQUIRE(countItems(model, Types::Volume) == 3);
    std::vector<UINT32> bases;
    for (int i = 0; i < model.rowCount(root); i++)
        if (model.type(model.index(i, 0, root)) == Types::Volume)
            bases.push_back(model.base(model.index(i, 0, root)));
    REQUIRE(bases.size() == 2);
    CHECK(bases[0] == 0x2800);
    CHECK(bases[1] == 0x4000);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_SUITE_END();

}
