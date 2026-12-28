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
