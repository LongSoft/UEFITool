/* intel_ifwi_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the layouts of ME regions.
 */

#include <cstddef>
#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/parsed_image.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffsparser.h"
#include "../../parserinvariants.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "../../utility.h"
#include "intel_ifwi.h"

namespace {

TEST_SUITE_BEGIN("intel_ifwi");

TEST_CASE("An ME region of no known layout is reported as one, though its IFWI offsets point past it")
{
    // The ME region at 1000h is 5Ah up to its last byte, so it isn't empty, and both IFWI layouts would find their
    // data partition far past it
    std::string bytes = intelImage(false);
    bytes[0x1FFF] = '\0';
    const UByteArray image = toBytes(bytes);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK_FALSE(hasMessage(parser, "ME region is empty"));
    CHECK(hasMessage(parser, "Unknown ME region format"));
    CHECK_FALSE(hasMessage(parser, "too small to fit IFWI"));
}

TEST_CASE("An ME region that ends before the header of a layout does is too small for it")
{
    // The end of the image cuts the ME region short, which is behind the BIOS region in block 1. The signature of
    // a partition table can stand behind 10h bytes, and the IFWI headers are 48h and 50h bytes long
    const struct {
        size_t size;
        const char* messages;
    } cases[] = {
        { 3, "ME-003 error\n" },      { 0x13, "ME-003 error\n" }, { 0x14, "ME-004 error\n" },
        { 0x47, "ME-004 error\n" },   { 0x48, "ME-005 error\n" }, { 0x4F, "ME-005 error\n" },
        { 0x50, "ME-006 warning\n" },
    };
    std::vector<std::vector<UINT16>> regions;
    regions.push_back(region(Subtypes::BiosRegion, 1, 1));
    regions.push_back(region(Subtypes::MeRegion, 2, 2));
    const std::string start = intelDescriptor(regions) + ffsVolume(std::vector<std::string>(), 0x1000);
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const UByteArray image = toBytes(start + 'M' + std::string(cases[i].size - 1, '\x5A'));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        const UModelIndex me = firstOfSubtype(model, Types::Region, Subtypes::MeRegion);
        REQUIRE(me.isValid());
        CHECK(model.fullSize(me) == cases[i].size);
        CHECK(model.rowCount(me) == 0);
        CHECK(messagesAbout(parser, me) == cases[i].messages);
    }
}

// An Intel image whose ME region, at 1000h and 6000h long, is an IFWI layout. Its data partition is at 1000h of
// the region, its first boot partition at 3000h, both 2000h long, and its second one where it is said to be
static std::string imageWithIfwi(const bool isIfwi17, const UINT32 bootOffset, const UINT32 bootSize)
{
    size_t entry = offsetof(IFWI_16_LAYOUT_HEADER, DataPartition);
    if (isIfwi17)
        entry = offsetof(IFWI_17_LAYOUT_HEADER, DataPartition);
    std::string me(0x1000, '\0');
    const UINT32 places[][2] = { { 0x1000, 0x2000 }, { 0x3000, 0x2000 }, { bootOffset, bootSize } };
    for (size_t i = 0; i < 3; i++) {
        put(me, entry + i * sizeof(IFWI_HEADER_ENTRY), places[i][0], 4);
        put(me, entry + i * sizeof(IFWI_HEADER_ENTRY) + 4, places[i][1], 4);
    }
    me += padTo(meRegionFile(std::string(0x10, '\xFF'), 0x20).substr(0x10), 0x2000, '\xFF');
    me += bpdtPartition(std::string(0x1000, 'b')) + std::string(0x1000, '\0');
    std::vector<std::vector<UINT16>> regions;
    regions.push_back(region(Subtypes::MeRegion, 1, 6));
    regions.push_back(region(Subtypes::BiosRegion, 7, 8));
    return intelDescriptor(regions) + me + ffsVolume(std::vector<std::string>(), 0x2000);
}

TEST_CASE("A boot partition where the IFWI header, another one or no data is, is left out with a message")
{
    const struct {
        bool isIfwi17;
        UINT32 offset;
        UINT32 size;
        const char* messages; // About the header
        UINT32 kept;          // The bytes of the partition that are an item
    } cases[] = {
        // The header of 48h bytes, and the one of 50h bytes
        { false, 0x47, 0x100, "IFWI-002 error\n", 0 },
        { false, 0x48, 0x100, "", 0x100 },
        { true, 0x4F, 0x100, "IFWI-008 error\n", 0 },
        { true, 0x50, 0x100, "", 0x100 },
        // The region ends at 6000h
        { false, 0x6000, 1, "IFWI-003 error\n", 0 },
        { false, 0x5000, 0x1001, "IFWI-004 error\n", 0x1000 },
        { false, 0x5000, 0x1000, "", 0x1000 },
        { true, 0x6000, 1, "IFWI-009 error\n", 0 },
        { true, 0x5000, 0x1001, "IFWI-010 error\n", 0x1000 },
        { true, 0x5000, 0x1000, "", 0x1000 },
        // The first boot partition ends at 5000h
        { false, 0x4000, 0x1000, "IFWI-005 info\n", 0 },
        { false, 0x4000, 0x1001, "IFWI-006 error\n", 0 },
        { true, 0x4000, 0x1000, "IFWI-011 info\n", 0 },
        { true, 0x4000, 0x1001, "IFWI-012 error\n", 0 },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const UByteArray image = toBytes(imageWithIfwi(cases[i].isIfwi17, cases[i].offset, cases[i].size));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        const UModelIndex header = firstItem(model, Types::IfwiHeader);
        REQUIRE(header.isValid());
        const char* name = cases[i].isIfwi17 ? "IFWI 1.7 header" : "IFWI 1.6 header";
        CHECK(str(model.name(header)) == name);
        CHECK(messagesAbout(parser, header) == cases[i].messages);
        // The data partition and the first boot partition stay as they are
        std::vector<UINT32> sizes;
        const std::vector<UModelIndex> children = childrenOf(model, model.parent(header));
        for (size_t k = 0; k < children.size(); k++) {
            if (model.type(children[k]) != Types::IfwiPartition)
                continue;
            if (model.offset(children[k]) == cases[i].offset)
                CHECK(model.fullSize(children[k]) == cases[i].kept);
            else
                CHECK(model.fullSize(children[k]) == 0x2000);
            sizes.push_back(model.fullSize(children[k]));
        }
        const size_t partitions = cases[i].kept ? 3 : 2;
        CHECK(sizes.size() == partitions);
    }
}

TEST_CASE("An ME region or update file is parsed as an ME region")
{
    // Update images keep their partition table after 16 FFh bytes or zeros, with any checksum, and region
    // extracts and update images after ROM bypass code, with a header checksum that holds
    CHECK(rootSubtype(meRegionFile(std::string(0x10, '\xFF'), 0x20)) == Subtypes::MeRegion);
    CHECK(rootSubtype(meRegionFile(std::string(0x10, '\0'), 0x20)) == Subtypes::MeRegion);
    std::string unsummed = meRegionFile(std::string(0x10, '\xFF'), 0x20);
    unsummed[0x1B]++;
    CHECK(rootSubtype(unsummed) == Subtypes::MeRegion);
    const std::string code("\x20\x20\x80\x0F\x40\x00\x00\x10\x00\x00\x00\x00\x00\x00\x00\x00", 0x10);
    CHECK(rootSubtype(meRegionFile(code, 0x30)) == Subtypes::MeRegion);
    CHECK(rootSubtype(meRegionFile(std::string("\xE9\xEB\x0F\x02", 4) + std::string(0xC, '\0'), 0x20))
          == Subtypes::MeRegion);

    // Other bytes before the table are no ROM bypass vector the file is known to have
    std::string uncovered = meRegionFile(code, 0x30);
    uncovered[0x1B]++;
    CHECK(rootSubtype(uncovered) == Subtypes::UefiImage);
    std::string unsummedHeader = meRegionFile(code, 0x20);
    unsummedHeader[0x1B]++;
    CHECK(rootSubtype(unsummedHeader) == Subtypes::UefiImage);
    CHECK(rootSubtype(meRegionFile(std::string(0x10, '\xFF'), 0x20).substr(0x10)) == Subtypes::UefiImage);
}

// The info of the IFWI 1.7 header of an image, which has a message when its checksum is wrong
static std::string ifwi17HeaderInfo(const std::string & image, const bool isInvalid)
{
    TreeModel model;
    FfsParser parser(&model);
    (void)parser.parse(toBytes(image));
    const UModelIndex header = firstItem(model, Types::IfwiHeader);
    REQUIRE(header.isValid());
    const std::string text = "IFWI 1.7 header checksum is invalid";
    CHECK(countMessages(parser, text, header) == (size_t)isInvalid);
    if (isInvalid)
        CHECK(messageLevel(parser, text) == MessageLevels::Error);
    return str(model.info(header));
}

TEST_CASE("The checksum of an IFWI 1.7 header is a CRC32 of HeaderSize bytes behind the ROM bypass vector")
{
    const size_t region = 0x1000;
    const size_t checksum = region + offsetof(IFWI_17_LAYOUT_HEADER, Checksum);
    const size_t covered = sizeof(IFWI_17_LAYOUT_HEADER) - 0x10;
    std::string image = ifwi17Image(0, false);
    put(image, checksum, 0, 4);
    const UINT32 crc = (UINT32)crc32(0, reinterpret_cast<const UINT8*>(image.data() + region + 0x10), covered);
    put(image, checksum, crc, 4);
    const std::string valid = str(usprintf("\nChecksum: %08Xh, valid", crc));
    CHECK(ifwi17HeaderInfo(image, false).find(valid) != std::string::npos);
    put(image, checksum, crc ^ 1, 4);
    CHECK(ifwi17HeaderInfo(image, true).find(", invalid, should be ") != std::string::npos);

    // A header size that runs past the region leaves the checksum unverified
    put(image, region + offsetof(IFWI_17_LAYOUT_HEADER, HeaderSize), 0xFFFF, 2);
    CHECK(ifwi17HeaderInfo(image, false).find(", not verified, header size is invalid") != std::string::npos);
}

// An Intel image whose region of the number given, at 1000h, is an IFWI 1.7 layout. The data partition given is at
// 1000h of the region, and a boot partition with a BPDT behind it
static std::string ifwi17ImageWith(const UINT16 regionNumber, const std::string & dataPartition)
{
    const std::string bootPartition = bpdtPartition(std::string(0x1000, 'b'));
    std::string layout(0x1000, '\0');
    put(layout, offsetof(IFWI_17_LAYOUT_HEADER, HeaderSize), sizeof(IFWI_17_LAYOUT_HEADER) - 0x10, 2);
    put(layout, offsetof(IFWI_17_LAYOUT_HEADER, DataPartition.Offset), 0x1000, 4);
    put(layout, offsetof(IFWI_17_LAYOUT_HEADER, DataPartition.Size), dataPartition.size(), 4);
    put(layout, offsetof(IFWI_17_LAYOUT_HEADER, BootPartition), 0x3000, 4);
    put(layout, offsetof(IFWI_17_LAYOUT_HEADER, BootPartition) + 4, bootPartition.size(), 4);
    std::vector<std::vector<UINT16>> regions;
    regions.push_back(region(Subtypes::BiosRegion, 6, 7));
    regions.push_back(region(regionNumber, 1, 5));
    return intelDescriptor(regions)
        + layout
        + padTo(dataPartition, 0x2000, '\xFF')
        + bootPartition
        + ffsVolume(std::vector<std::string>(), 0x2000);
}

// The header of an IFWI 1.7 layout with its checksum, which has the size of its temp page as given
static std::string ifwi17Header(const UINT32 dataOffset, const UINT32 bootOffset, const UINT32 tempPageSize)
{
    std::string header(sizeof(IFWI_17_LAYOUT_HEADER), '\0');
    header.replace(0, 0x10, 0x10, '\xFF');
    put(header, offsetof(IFWI_17_LAYOUT_HEADER, HeaderSize), sizeof(IFWI_17_LAYOUT_HEADER) - 0x10, 2);
    put(header, offsetof(IFWI_17_LAYOUT_HEADER, DataPartition.Offset), dataOffset, 4);
    put(header, offsetof(IFWI_17_LAYOUT_HEADER, DataPartition.Size), 0x2000, 4);
    put(header, offsetof(IFWI_17_LAYOUT_HEADER, BootPartition), bootOffset, 4);
    put(header, offsetof(IFWI_17_LAYOUT_HEADER, BootPartition) + 4, 0x2000, 4);
    put(header, offsetof(IFWI_17_LAYOUT_HEADER, TempPage.Size), tempPageSize, 4);
    const UINT32 crc =
        (UINT32)crc32(0, reinterpret_cast<const UINT8*>(header.data() + 0x10), (uInt)header.size() - 0x10);
    put(header, offsetof(IFWI_17_LAYOUT_HEADER, Checksum), crc, 4);
    return header;
}

TEST_CASE("A copy of the IFWI 1.7 header is an item, and both say whether they are the same")
{
    const std::string header = ifwi17Header(0x2000, 0x4000, 0);
    const std::string other = ifwi17Header(0x2000, 0x4000, 0x1000);
    std::string damaged = header;
    damaged[0x20] ^= 1;
    const struct {
        std::string copy;
        size_t offset;
        const char* state; // Nothing for bytes that are no copy
    } cases[] = {
        { header, 0x1000, "identical" },
        // Some layouts have it 6 bytes in front of its page
        { header, 0xFFA, "identical" },
        { other, 0x1000, "differs" },
        { other, 0xFFA, "differs" },
        { damaged, 0x1000, "" },
        { header, 0x1008, "" },
        { std::string(sizeof(IFWI_17_LAYOUT_HEADER), '\xFF'), 0x1000, "" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string layout = padTo(header, 0x2000, '\xFF');
        layout.replace(cases[i].offset, cases[i].copy.size(), cases[i].copy);
        std::vector<std::vector<UINT16>> regions;
        regions.push_back(region(Subtypes::BiosRegion, 7, 8));
        regions.push_back(region(Subtypes::MeRegion, 1, 6));
        const UByteArray image =
            toBytes(intelDescriptor(regions)
                    + layout
                    + padTo(meRegionFile(std::string(0x10, '\xFF'), 0x20).substr(0x10, 0x1000), 0x2000, '\xFF')
                    + padTo(bpdtPartition(std::string(0x1000, 'b')), 0x2000, '\xFF')
                    + ffsVolume(std::vector<std::string>(), 0x2000));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        const UModelIndex primary = firstItem(model, Types::IfwiHeader);
        REQUIRE(primary.isValid());
        CHECK(str(itemSubtypeToUString(Types::IfwiHeader, model.subtype(primary))) == "Primary");
        const std::string state = cases[i].state;
        const std::string inPrimary = str(usprintf("\nBackup header at %Xh: ", (UINT32)cases[i].offset));
        CHECK((str(model.info(primary)).find(inPrimary + state) != std::string::npos) == !state.empty());
        const size_t headers = state.empty() ? 1 : 2;
        CHECK(countItems(model, Types::IfwiHeader) == headers);
        CHECK(countItems(model, Types::FptStore) == 1);
        CHECK(countItems(model, Types::BpdtStore) == 1);
        if (state.empty())
            continue;
        // Behind the padding between the two
        const UModelIndex backup = model.index(2, 0, model.parent(primary));
        REQUIRE(model.type(backup) == Types::IfwiHeader);
        CHECK(str(model.name(backup)) == "IFWI 1.7 header");
        CHECK(str(itemSubtypeToUString(Types::IfwiHeader, model.subtype(backup))) == "Backup");
        CHECK(model.offset(backup) == cases[i].offset);
        CHECK(textOf(model.body(backup)) == cases[i].copy);
        const std::string info = str(model.info(backup));
        CHECK(info.find("\nPrimary header at 0h: " + state) != std::string::npos);
        CHECK(info.find("\nHeader size: 40h\n") != std::string::npos);
        CHECK(info.find(", valid\nData partition offset: 2000h\n") != std::string::npos);
        const std::string tempPage = state == "identical" ? "\nTemp page size: 0h" : "\nTemp page size: 1000h";
        CHECK(info.find(tempPage) != std::string::npos);
    }
}

TEST_CASE("Bytes of a partition are no copy of the IFWI 1.7 header")
{
    const std::string header = ifwi17Header(0x1000, 0x3000, 0);
    std::string image = ifwi17ImageWith(Subtypes::IeRegion, padTo(header, 0x2000, '\x90'));
    image.replace(0x1000, header.size(), header);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(image)) == U_SUCCESS);
    CHECK(countItems(model, Types::IfwiHeader) == 1);
    CHECK(countItems(model, Types::IfwiPartition) == 2);
    CHECK_FALSE(hasMessage(parser, "IFWI partition"));
}

TEST_CASE("The data partition of an OSSE region has a partition table only where its signature is")
{
    const std::string table = meRegionFile(std::string(0x10, '\xFF'), 0x20);
    const std::string code = std::string("\x31\xC0\x89\xE5", 4) + std::string(0x1FFC, '\x90');
    std::string laterTable = code;
    laterTable.replace(0x20, 4, "$FPT");
    const struct {
        std::string data;
        size_t tables;
        const char* message;
    } cases[] = {
        { table, 1, NULL },
        { table.substr(0x10) + std::string(0x10, '\xFF'), 1, NULL },
        { code, 0, NULL },
        { laterTable, 0, NULL },
        { std::string(0x2000, '\xFF'), 0, NULL },
        // A partition cut short, with a table that begins in it
        { table.substr(0, 0x28), 0, "Region too small to fit the FPT partition table header" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const UByteArray image = toBytes(ifwi17ImageWith(Subtypes::IeRegion, cases[i].data));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        const UModelIndex header = firstItem(model, Types::IfwiHeader);
        REQUIRE(header.isValid());
        CHECK(model.subtype(model.parent(header)) == Subtypes::OsseRegion);
        const UModelIndex dataPartition = model.index(header.row() + 2, 0, model.parent(header));
        REQUIRE(str(model.name(dataPartition)) == "Data partition");
        CHECK(countItems(model, Types::FptStore) == cases[i].tables);
        CHECK((model.rowCount(dataPartition) > 0) == (cases[i].tables > 0));
        CHECK(countItems(model, Types::BpdtStore) == 1);
        CHECK(hasMessage(parser, "FPT partition table") == (cases[i].message != NULL));
        if (cases[i].message)
            CHECK(hasMessage(parser, cases[i].message));
    }
}

TEST_CASE("A boot partition that lies in the data partition is no fault")
{
    const std::string table = meRegionFile(std::string(0x10, '\xFF'), 0x20).substr(0x10);
    std::string image = ifwi17ImageWith(Subtypes::MeRegion, table);
    // The data partition once more, without its first page
    const size_t secondBoot = 0x1000 + offsetof(IFWI_17_LAYOUT_HEADER, BootPartition) + sizeof(IFWI_HEADER_ENTRY);
    put(image, secondBoot, 0x2000, 4);
    put(image, secondBoot + 4, table.size() - 0x1000, 4);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(image)) == U_SUCCESS);
    CHECK(messageLevel(parser, "IFWI partition is located inside another IFWI partition, skipped")
          == MessageLevels::Info);
}

TEST_CASE("A partition table that is cut short in the ME region is an error")
{
    // The layout of the region is known by the signature, which the shorter partition doesn't hold as a whole
    const UINT32 sizes[] = { 0x18, 2 };
    for (size_t i = 0; i < sizeof(sizes) / sizeof(sizes[0]); i++) {
        CAPTURE(i);
        std::string image =
            ifwi17ImageWith(Subtypes::MeRegion, meRegionFile(std::string(0x10, '\xFF'), 0x20).substr(0x10));
        put(image, 0x1000 + offsetof(IFWI_17_LAYOUT_HEADER, DataPartition.Size), sizes[i], 4);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(image)) == U_SUCCESS);
        CHECK(firstItem(model, Types::IfwiHeader).isValid());
        CHECK(hasMessage(parser, "Region too small to fit the FPT partition table header"));
    }
}

TEST_CASE("A boot partition of an IFWI layout without a size is unused, and there is no message about it")
{
    std::string image =
        ifwi17ImageWith(Subtypes::MeRegion, meRegionFile(std::string(0x10, '\xFF'), 0x20).substr(0x10));
    const size_t secondBoot = 0x1000 + offsetof(IFWI_17_LAYOUT_HEADER, BootPartition) + sizeof(IFWI_HEADER_ENTRY);
    put(image, secondBoot, 0x4000, 4);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(image)) == U_SUCCESS);
    CHECK(countItems(model, Types::IfwiPartition) == 2);
    CHECK_FALSE(hasMessage(parser, "too small"));
    CHECK_FALSE(hasMessage(parser, "IFWI partition"));
}

TEST_SUITE_END();

}
