/* intel_flash_descriptor_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the flash descriptor.
 */

#include <cstddef>
#include <string>
#include <vector>

#include "../../../tests/unit/hashed_images.h"
#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../bytereader.h"
#include "../../ffsparser.h"
#include "../../parserinvariants.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "intel_flash_descriptor.h"
#include "intel_me_manifest.h"

namespace {

TEST_SUITE_BEGIN("intel_flash_descriptor");

// The descriptor region's info of an Intel image
static std::string regionInfo(const std::string & bytes, FfsParser & parser, TreeModel & model)
{
    const UByteArray image = toBytes(bytes);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex descriptor = model.index(0, 0, model.index(0, 0));
    REQUIRE(model.subtype(descriptor) == Subtypes::DescriptorRegion);
    return str(model.info(descriptor));
}

// The descriptor region's info of an Intel image whose descriptor dword at the given offset is changed
static std::string descriptorInfo(const size_t offset, const UINT32 value, FfsParser & parser, TreeModel & model,
                                  const std::string & entry = std::string())
{
    std::string bytes = intelImage(false);
    put(bytes, offset, value, 4);
    bytes.replace(0xFF0, entry.size(), entry);
    return regionInfo(bytes, parser, model);
}

TEST_CASE("A small file is only told to be too small for a descriptor when it has the signature of one")
{
    const size_t places[] = { offsetof(FLASH_DESCRIPTOR_HEADER, Signature), 0, 0x100 };
    for (size_t i = 0; i < sizeof(places) / sizeof(places[0]); i++) {
        CAPTURE(i);
        std::string file(FLASH_DESCRIPTOR_SIZE - 1, '\xFF');
        put(file, places[i], FLASH_DESCRIPTOR_SIGNATURE, 4);
        TreeModel model;
        FfsParser parser(&model);
        (void)parser.parse(toBytes(file));
        const bool isDescriptor = i != 2;
        CHECK(hasMessage(parser, "Input file is smaller than minimum descriptor size") == isDescriptor);
    }
}

TEST_CASE("A descriptor whose map can't be right makes no Intel image, and the message is about no item")
{
    // The highest base there can be is E0h, and no two sections are at the same place
    const struct {
        UINT8 component;
        UINT8 region;
        UINT8 master;
        const char* messages;
    } cases[] = {
        { 0x03, 0x04, 0x08, "" },
        { 0x03, 0x04, 0xE0, "" },
        { 0x03, 0x04, 0xE1, "IFD-002 error\n" },
        { 0x03, 0x04, 0x04, "IFD-002 error\n" },
        { 0x03, 0x04, 0x03, "IFD-002 error\n" },
        { 0x03, 0xE0, 0x08, "" },
        { 0x03, 0xE1, 0x08, "IFD-003 error\n" },
        { 0x03, 0x03, 0x08, "IFD-003 error\n" },
        { 0xE0, 0x04, 0x08, "" },
        { 0xE1, 0x04, 0x08, "IFD-004 error\n" },
    };
    const size_t map = sizeof(FLASH_DESCRIPTOR_HEADER);
    const size_t sectionSize = 0x40;
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string bytes = intelImage(false);
        // The section that goes to the highest base is there too
        const UINT8 bases[] = { cases[i].component, cases[i].region, cases[i].master };
        const size_t sections[] = { 0x30, 0x40, 0x80 };
        for (size_t k = 0; k < 3; k++) {
            if (bases[k] == 0xE0)
                bytes.replace(0xE00, sectionSize, bytes.substr(sections[k], sectionSize));
        }
        bytes[map] = (char)cases[i].component;
        bytes[map + 2] = (char)cases[i].region;
        bytes[map + offsetof(FLASH_DESCRIPTOR_MAP, MasterBase)] = (char)cases[i].master;
        const UByteArray image = toBytes(bytes);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        CHECK(messagesAbout(parser, UModelIndex()) == cases[i].messages);
        // Without its regions, the image is searched for volumes like any other
        const bool isIntelImage = cases[i].messages[0] == '\0';
        CHECK((model.subtype(model.index(0, 0)) == Subtypes::IntelImage) == isIntelImage);
        CHECK(countItems(model, Types::Volume) == 1);
    }
}

TEST_CASE("The version of a descriptor is a warning when it isn't the known one, and none is no version")
{
    const struct {
        UINT32 version;
        const char* info;
        const char* messages; // About the image
    } cases[] = {
        { 1U << 21, "\nFlash descriptor version: 1.0\n", "" },
        { 1U << 21 | 1U << 14, "\nFlash descriptor version: 1.1, unknown\n", "IFD-014 warning\n" },
        { 2U << 21, "\nFlash descriptor version: 2.0, unknown\n", "IFD-014 warning\n" },
        { 0, NULL, "" },
        { FLASH_DESCRIPTOR_VERSION_INVALID, NULL, "" },
    };
    const size_t place = sizeof(FLASH_DESCRIPTOR_HEADER) + offsetof(FLASH_DESCRIPTOR_MAP, DescriptorVersion);
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        TreeModel model;
        FfsParser parser(&model);
        const std::string info = descriptorInfo(place, cases[i].version, parser, model);
        if (cases[i].info)
            CHECK(info.find(cases[i].info) != std::string::npos);
        else
            CHECK(info.find("Flash descriptor version") == std::string::npos);
        CHECK(messagesAbout(parser, model.index(0, 0)) == cases[i].messages);
    }
}

TEST_CASE("A flash chip that isn't in the table is named by its vendor, when the first byte of its ID tells it")
{
    CHECK(str(jedecIdToUString(0xEF, 0x70, 0x19)) == "Winbond W25Q256JV-M");
    CHECK(str(jedecIdToUString(0xEF, 0x4F, 0x18)) == "Unknown Winbond chip");
    CHECK(str(jedecIdToUString(0x9D, 0x7F, 0x7A)) == "Unknown ISSI chip");
    // Two vendors use this one, and 7Fh only says that the vendor's byte follows
    CHECK(str(jedecIdToUString(0x20, 0xBA, 0x14)) == "Unknown Micron or XMC chip");
    CHECK(str(jedecIdToUString(0x7F, 0x37, 0x20)) == "Unknown");
    CHECK(str(jedecIdToUString(0x55, 0x40, 0x18)) == "Unknown");
}

TEST_CASE("An erased upper map holds no VSCC table")
{
    TreeModel model;
    FfsParser parser(&model);
    const std::string info = descriptorInfo(0xEFC, 0xFFFFFFFF, parser, model);
    CHECK(info.find("Flash chips in VSCC table: none") != std::string::npos);
    CHECK_FALSE(hasMessage(parser, "unknown JEDEC ID"));
}

TEST_CASE("A VSCC table that runs past the descriptor lists no chips and says so")
{
    TreeModel model;
    FfsParser parser(&model);
    // At FF0h, eight dwords long
    const std::string info = descriptorInfo(0xEFC, 0x000008FF, parser, model);
    CHECK(info.find("Flash chips in VSCC table: none") != std::string::npos);
    CHECK(hasMessage(parser, "VSCC table at FF0h, 20h bytes, runs past the descriptor"));
    CHECK_FALSE(hasMessage(parser, "unknown JEDEC ID"));
}

TEST_CASE("A VSCC table that ends with the descriptor is read")
{
    TreeModel model;
    FfsParser parser(&model);
    // At FF0h, four dwords long: two entries, the first one used
    std::string entry(16, '\0');
    put(entry, 0, 0x1840EF, 3);
    const std::string info = descriptorInfo(0xEFC, 0x000004FF, parser, model, entry);
    CHECK(info.find("Flash chips in VSCC table:\nEF4018 (") != std::string::npos);
    CHECK_FALSE(hasMessage(parser, "runs past the descriptor"));
}

TEST_CASE("An erased FLMAP2 holds no processor straps")
{
    TreeModel model;
    FfsParser parser(&model);
    descriptorInfo(0x1C, 0xFFFFFFFF, parser, model);
    const std::string info = str(model.info(model.index(0, 0)));
    CHECK(info.find("\nPROC straps: none") != std::string::npos);
}

// An Intel image with the given count of chipset straps at 100h and one of them set
static std::string intelImageWithStrap(const UINT8 count, const UINT32 offset, const UINT32 value)
{
    std::string bytes = intelImage(false);
    bytes[0x1A] = 0x10;
    bytes[0x1B] = (char)count;
    bytes.replace(0x100, 4 * (size_t)count, std::string(4 * (size_t)count, '\0'));
    put(bytes, 0x100 + offset, value, 4);
    return bytes;
}

TEST_CASE("The top swap block size comes from the strap that the count of the straps tells")
{
    const struct {
        UINT8 count;
        UINT32 offset;
        UINT32 value;
        const char* info;
    } cases[] = {
        { 11, 0x8, 0x2, "256 KB\n  PCH strap 8h: 00000002h" },
        { 11, 0x8, 0x3, "reserved value 3\n  PCH strap 8h: 00000003h" },
        { 18, 0x0, 0x40000000, "256 KB\n  PCH strap 0h: 40000000h" },
        { 21, 0x0, 0x80000000, "1 MB\n  PCH strap 0h: 80000000h" },
        { 21, 0x0, 0xA0000000, "reserved value 5\n  PCH strap 0h: A0000000h" },
        { 66, 0xF0, 0x20, "256 KB\n  PCH strap F0h: 00000020h" },
        { 70, 0x4C, 0x70, "8 MB\n  PCH strap 4Ch: 00000070h" },
        { 130, 0xF8, 0xF, "64 KB\n  PCH strap F8h: 0000000Fh" },
        { 154, 0x1D0, 0x30, "512 KB\n  PCH strap 1D0h: 00000030h" },
        { 5, 0x10, 0x30, NULL },
        { 90, 0x38, 0x20, NULL },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        TreeModel model;
        FfsParser parser(&model);
        const std::string info =
            regionInfo(intelImageWithStrap(cases[i].count, cases[i].offset, cases[i].value), parser, model);
        if (cases[i].info)
            CHECK(info.find(std::string("\nTop swap block size: ") + cases[i].info) != std::string::npos);
        else
            CHECK(info.find("op swap block size") == std::string::npos);
    }
}

TEST_CASE("Two layouts of 90 straps keep the top swap block size in different ones")
{
    for (int layout = 1; layout <= 2; layout++) {
        CAPTURE(layout);
        const int strapOffset = layout == 1 ? 0x148 : 0x38;
        std::string bytes = intelImageWithStrap(90, strapOffset, 0x20);
        put(bytes, 0x104, layout << 8, 4);
        TreeModel model;
        FfsParser parser(&model);
        const std::string info = regionInfo(bytes, parser, model);
        const char* strapText = layout == 1 ? "256 KB\n  PCH strap 148h" : "256 KB\n  PCH strap 38h";
        CHECK(info.find(strapText) != std::string::npos);
    }
}

TEST_CASE("Descriptors with 179 straps have a top swap block size for the processor and one for the chipset")
{
    std::string bytes = intelImageWithStrap(179, 0x150, 0x10);
    // 58 processor straps at 400h
    put(bytes, 0x1C, 0x3A40, 4);
    put(bytes, 0x400 + 0x70, 0x60, 4);
    TreeModel model;
    FfsParser parser(&model);
    const std::string info = regionInfo(bytes, parser, model);
    CHECK(info.find("\nTop swap block size: 4 MB\n  Processor strap 70h: 00000060h") != std::string::npos);
    CHECK(info.find("\nChipset top swap block size: 128 KB\n  PCH strap 150h: 00000010h") != std::string::npos);

    // A processor with fewer straps has no known size, and the chipset's doesn't stand for it
    put(bytes, 0x1C, 0x0540, 4);
    TreeModel shortModel;
    FfsParser shortParser(&shortModel);
    const std::string shortInfo = regionInfo(bytes, shortParser, shortModel);
    CHECK(shortInfo.find("\nTop swap block size") == std::string::npos);
    CHECK(shortInfo.find("\nChipset top swap block size: 128 KB") != std::string::npos);
}

TEST_CASE(
    "A top swap block size that leads to an empty block is reported when the startup code's copy is elsewhere")
{
    const struct {
        UINT8 straps;     // Their layout, 5 is an unknown one
        UINT32 strap;     // Says 64 KB or 256 KB
        UINT32 copy;      // Where the copy of the last 16 bytes ends, from the end of the BIOS region
        char atStrapSize; // The bytes a 64 KB swap would start with
        bool reported;
    } cases[] = {
        { 115, 0x00, 0x40000, '\xFF', true }, { 115, 0x20, 0x40000, '\xFF', false },
        { 115, 0x00, 0, '\xFF', false },      { 115, 0x00, 0x40000, '\x5A', false },
        { 5, 0x00, 0x40000, '\xFF', false },
    };
    const std::string resetVector("\x90\x90\xE9\x43\xF8\x00\x00\x00\x00\x00\x00\x00\x00\x00\xFF\xFF", 16);
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        // The descriptor, a 4 KB ME region and a 512 KB BIOS region
        std::vector<std::vector<UINT16>> regions;
        regions.push_back(region(0, 0, 0));
        regions.push_back(region(2, 1, 1));
        regions.push_back(region(1, 2, 0x81));
        std::string bytes = intelDescriptor(regions) + std::string(0x1000, '\x5A');
        bytes[0x1A] = 0x10;
        bytes[0x1B] = (char)cases[i].straps;
        bytes.replace(0x100, 4 * (size_t)cases[i].straps, std::string(4 * (size_t)cases[i].straps, '\0'));
        put(bytes, 0x100 + 0x68, cases[i].strap, 4);
        std::string bios = ffsVolume(std::vector<std::string>(), 0x2000);
        bios += std::string(0x80000 - bios.size(), '\xFF');
        bios.replace(bios.size() - 0x10010, 16, std::string(16, cases[i].atStrapSize));
        bios.replace(bios.size() - 16, 16, resetVector);
        if (cases[i].copy)
            bios.replace(bios.size() - cases[i].copy - 16, 16, resetVector);
        TreeModel model;
        FfsParser parser(&model);
        (void)regionInfo(bytes + bios, parser, model);
        CHECK(hasMessage(parser,
                         "The top swap block size of 64 KB leads to an empty block, the copy of the startup "
                         "code is 256 KB below the end of the BIOS region")
              == cases[i].reported);
        CHECK(hasMessage(parser, "top swap block size") == cases[i].reported);
    }
}

// An Intel image of ICH8 to ICH10, whose descriptor starts with the signature, and its map follows
static std::string ichImage()
{
    std::string bytes = intelImage(false);
    const std::string map = bytes.substr(0x10, 0x14);
    bytes.replace(0, 0x14, map);
    bytes.replace(0x14, 0x10, std::string(0x10, '\xFF'));
    return bytes;
}

TEST_CASE("ICH8 to ICH10 swap blocks of 64 KB")
{
    TreeModel model;
    FfsParser parser(&model);
    CHECK(regionInfo(ichImage(), parser, model).find("\nTop swap block size: 64 KB, fixed by the chipset")
          != std::string::npos);
}

TEST_CASE("The descriptor of ICH8 to ICH10 names its layout where others show the bytes before the signature")
{
    // The parser's lines follow the sizes the model gives every item
    TreeModel model;
    FfsParser parser(&model);
    CHECK(regionInfo(ichImage(), parser, model).find("(4096)\nLayout: ICH8 to ICH10, signature at 0h\n")
          != std::string::npos);
    TreeModel otherModel;
    FfsParser otherParser(&otherModel);
    CHECK(regionInfo(intelImage(false), otherParser, otherModel)
              .find("(4096)\nEC region pointer:\nFF FF FF FF FF FF FF FF\nFF FF FF FF FF FF FF FF\nME region")
          != std::string::npos);
}

TEST_CASE("An erased flash master shows as erased, one with every access bit set doesn't")
{
    std::string bytes = intelImage(false);
    // The ME master grants every access, and the EC master at 90h stays erased
    put(bytes, 0x84, 0xFFFFFF00, 4);
    TreeModel model;
    FfsParser parser(&model);
    const std::string info = regionInfo(bytes, parser, model);
    CHECK(info.find("\nME:   FFFh FFFh") != std::string::npos);
    CHECK(info.find("\nEC:   erased") != std::string::npos);
    CHECK(info.find("\nBIOS access table:\n") != std::string::npos);
}

TEST_CASE("An erased BIOS master gives no BIOS access table")
{
    TreeModel model;
    FfsParser parser(&model);
    const std::string info = descriptorInfo(0x80, 0xFFFFFFFF, parser, model);
    CHECK(info.find("\nBIOS: erased") != std::string::npos);
    CHECK(info.find("\nBIOS access table: none, the BIOS master is erased") != std::string::npos);
    CHECK(info.find("\nDesc  ") == std::string::npos);
}

TEST_CASE("An erased master of a legacy descriptor shows as erased")
{
    std::string bytes = intelImage(false);
    // No read clock and the masters 20h after the regions make the descriptor a legacy one
    put(bytes, 0x30, 0, 4);
    put(bytes, 0x18, 0x60 >> 4, 4);
    put(bytes, 0x60, 0x0A0B0000, 4);
    put(bytes, 0x64, 0xFFFFFFFF, 4);
    put(bytes, 0x68, 0, 4);
    TreeModel model;
    FfsParser parser(&model);
    const std::string info = regionInfo(bytes, parser, model);
    CHECK(info.find("\nBIOS: 0Bh 0Ah ME: erased\nGbE:  00h 00h") != std::string::npos);
    CHECK(info.find("\nBIOS access table:\n") != std::string::npos);
}

// The hash of the descriptor in the image below, calculated apart from the parser
static const char* const TEST_DESCRIPTOR_HASH = "D537EE60BABF34F75C167C62B9921421A604AC3C2B4EDAEE556C3257E31BF7E2";

TEST_CASE("The hash of a descriptor in the 16 KB layout covers the descriptor, and one in its copy the copy")
{
    std::vector<std::vector<UINT16>> regions;
    regions.push_back(region(0, 0, 3));
    regions.push_back(region(1, 4, 5));
    const std::string valid = bytesOfHex(TEST_DESCRIPTOR_HASH);
    const std::string notSet(FLASH_DESCRIPTOR_HASH_SIZE, '\0');
    const struct {
        const std::string & hash;
        char spare; // A byte of the descriptor that no structure uses
        const char* shown;
        const char* recorded;
    } cases[] = {
        { valid, '\xFF', "\nDescriptor hash: valid\n", "SHA-256 hash valid 0h+1000h own 320h+20h\n" },
        { valid, '\x5A', "\nDescriptor hash: invalid", "SHA-256 hash invalid 0h+1000h own 320h+20h\n" },
        { notSet, '\xFF', "\nDescriptor hash: not set\n", "" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string descriptor = intelDescriptor(regions);
        descriptor.replace(FLASH_DESCRIPTOR_HASH_OFFSET, FLASH_DESCRIPTOR_HASH_SIZE, cases[i].hash);
        descriptor[0xD00] = cases[i].spare;
        const std::string image = descriptor
            + descriptor
            + std::string(2 * FLASH_DESCRIPTOR_SIZE, '\xFF')
            + ffsVolume(std::vector<std::string>(), 0x2000);
        TreeModel model;
        FfsParser parser(&model);
        CHECK(regionInfo(image, parser, model).find(cases[i].shown) != std::string::npos);
        const UModelIndex index = model.index(0, 0, model.index(0, 0));
        CHECK(ownProtections(model, index) == cases[i].recorded);
        const bool isSet = cases[i].recorded[0] != '\0';
        const UINT8 ofDescriptor = isSet ? ItemCoverage::Full : ItemCoverage::None;
        REQUIRE(model.rowCount(index) == 4);
        CHECK(model.coverage(model.index(0, 0, index)) == ofDescriptor);
        CHECK(model.coverage(model.index(1, 0, index)) == ofDescriptor);
        CHECK(model.coverage(model.index(2, 0, index)) == ItemCoverage::None);
        CHECK(ParserInvariants(&model).verify(toBytes(image)).empty());
        const bool isWrong = std::string(cases[i].recorded).find("invalid") != std::string::npos;
        const std::string text = "Descriptor hash at 320h doesn't match the descriptor";
        CHECK(countMessages(parser, text, model.index(0, 0)) == (size_t)isWrong);
        if (isWrong)
            CHECK(messageLevel(parser, text) == MessageLevels::Error);
    }
}

TEST_CASE("Each backup copy of a descriptor is verified by the hash that it stores itself")
{
    const std::string descriptor = hashedDescriptor('\xFF');
    std::string damaged = descriptor;
    damaged[0xD00] = 'x';
    std::string withoutHash = descriptor;
    withoutHash.replace(FLASH_DESCRIPTOR_HASH_OFFSET, FLASH_DESCRIPTOR_HASH_SIZE,
                        std::string(FLASH_DESCRIPTOR_HASH_SIZE, '\0'));
    std::string withoutSignature = descriptor;
    withoutSignature[offsetof(FLASH_DESCRIPTOR_HEADER, Signature)] ^= 1;
    const char* const valid = "SHA-256 hash valid 0h+1000h own 320h+20h\n";
    const struct {
        std::string backup;
        const char* recorded;
    } cases[] = {
        { descriptor, valid },
        // Another descriptor than the one in use, but whole
        { hashedDescriptor('n'), valid },
        { damaged, "SHA-256 hash invalid 0h+1000h own 320h+20h\n" },
        { withoutHash, "" },
        { withoutSignature, "" },
        { std::string(FLASH_DESCRIPTOR_SIZE, '\xFF'), "" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string image = imageWithDescriptor(descriptor, cases[i].backup);
        // The spare space is no backup slot, whatever it holds
        image.replace(2 * FLASH_DESCRIPTOR_SIZE, 2 * FLASH_DESCRIPTOR_SIZE, cases[i].backup + descriptor);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(image)) == U_SUCCESS);
        const UModelIndex index = model.index(0, 0, model.index(0, 0));
        REQUIRE(model.rowCount(index) == 4);
        CHECK(ownProtections(model, index) == valid);
        const UINT8 ofCopy = cases[i].recorded[0] != '\0' ? ItemCoverage::Full : ItemCoverage::None;
        for (int slot = 1; slot < 3; slot++) {
            CAPTURE(slot);
            CHECK(ownProtections(model, model.index(slot, 0, index)) == cases[i].recorded);
            CHECK(model.coverage(model.index(slot, 0, index)) == ofCopy);
        }
        // What is wrong with a copy has no message, as the platform doesn't use it
        CHECK_FALSE(hasMessage(parser, "doesn't match the descriptor"));
        CHECK(model.coverage(model.index(3, 0, index)) == ItemCoverage::None);
        CHECK(ParserInvariants(&model).verify(toBytes(image)).empty());
    }
}

// What the info of an item says about a descriptor
static std::string descriptorLines(const TreeModel & model, const UModelIndex & item)
{
    const std::string info = str(model.info(item));
    const size_t start = info.find("EC region pointer:");
    return start == std::string::npos ? std::string() : info.substr(start);
}

TEST_CASE("A descriptor and its copies say whether they are the same, and show their own info if not")
{
    const std::string descriptor = hashedDescriptor('\xFF');
    FLASH_DESCRIPTOR_MAP map;
    const UByteArray bytes = toBytes(descriptor);
    REQUIRE(ByteReader(bytes).read(sizeof(FLASH_DESCRIPTOR_HEADER), map));
    std::string other = descriptor;
    put(other, (size_t)map.MasterBase * 0x10, 0x00B00A00, sizeof(UINT32)); // The access of the BIOS
    put(other, FLASH_DESCRIPTOR_RECOVERY_POLICY_OFFSET, 0x12345678, sizeof(UINT32));
    other.replace(FLASH_DESCRIPTOR_HASH_OFFSET, FLASH_DESCRIPTOR_HASH_SIZE, hashOfDescriptor(other));
    const std::string empty(FLASH_DESCRIPTOR_SIZE, '\xFF');
    const struct {
        std::string backups[2];
        const char* states[2]; // Of the copies, nothing for a slot without one
        bool isShown;          // The info of each descriptor
        size_t messages;
    } cases[] = {
        { { descriptor, empty }, { "identical", "" }, false, 0 },
        { { descriptor, descriptor }, { "identical", "identical" }, false, 0 },
        { { empty, empty }, { "", "" }, false, 0 },
        { { other, empty }, { "differs", "" }, true, 1 },
        { { other, descriptor }, { "differs", "identical" }, true, 1 },
        { { descriptor, other }, { "identical", "differs" }, true, 0 },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string image = imageWithDescriptor(descriptor, cases[i].backups[0]);
        image.replace(2 * FLASH_DESCRIPTOR_SIZE, FLASH_DESCRIPTOR_SIZE, cases[i].backups[1]);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(image)) == U_SUCCESS);
        const UModelIndex index = model.index(0, 0, model.index(0, 0));
        REQUIRE(model.rowCount(index) == 4);
        // The line about the copy stands in front of the info in an item of its own
        std::string ofDescriptor = descriptorLines(model, index);
        const size_t line = ofDescriptor.find("Backup copy at 1000h: ");
        if (line != std::string::npos)
            ofDescriptor.erase(line, ofDescriptor.find('\n', line) + 1 - line);
        if (!cases[i].isShown)
            ofDescriptor.clear();
        const std::string main = str(model.info(model.index(0, 0, index)));
        CHECK(descriptorLines(model, model.index(0, 0, index)) == ofDescriptor);
        for (int slot = 0; slot < 2; slot++) {
            CAPTURE(slot);
            const std::string state = cases[i].states[slot];
            const std::string copy = str(model.info(model.index(slot + 1, 0, index)));
            const std::string shown = descriptorLines(model, model.index(slot + 1, 0, index));
            const std::string label = slot == 0 ? "\nBackup copy at 1000h: " : "\nBackup copy at 2000h: ";
            CHECK((main.find(label + state) != std::string::npos) == !state.empty());
            CHECK((copy.find("\nDescriptor at 0h: " + state) != std::string::npos) == !state.empty());
            if (state != "differs") {
                const std::string expected = state.empty() ? std::string() : ofDescriptor;
                CHECK(shown == expected);
                continue;
            }
            CHECK(shown.find("\nBIOS region offset: 4000h\n") != std::string::npos);
            CHECK(shown.find("\nDescriptor hash: valid\n") != std::string::npos);
            CHECK(shown.find("\nRecovery policy: 12345678h\n") != std::string::npos);
            CHECK(shown.find("\nBIOS: 00Ah 00Bh\n") != std::string::npos);
            CHECK(shown.find("Backup copy") == std::string::npos);
        }
        CHECK(descriptorLines(model, model.index(3, 0, index)).empty());
        CHECK(parser.getMessages().size() == cases[i].messages);
        CHECK(ParserInvariants(&model).verify(toBytes(image)).empty());
    }
}

TEST_CASE("The hash of a descriptor is stored in it and in each backup copy with the same bytes")
{
    const std::string descriptor = hashedDescriptor('\xFF');
    const std::string right = "SHA-256 at 320h over 0h+1000h: right\n";
    const std::string rightInCopy = "SHA-256 at 320h over 1000h+1000h: right\n";
    std::string other = descriptor;
    other[0xD00] = 'x';
    std::string withManifest = descriptor;
    put(withManifest, FLASH_DESCRIPTOR_FDV_MANIFEST_OFFSET + offsetof(CPD_MANIFEST_HEADER, HeaderId),
        ME_MANIFEST_HEADER_ID, sizeof(UINT32));
    withManifest.replace(FLASH_DESCRIPTOR_HASH_OFFSET, FLASH_DESCRIPTOR_HASH_SIZE, hashOfDescriptor(withManifest));
    const struct {
        std::string descriptor;
        std::string backup;
        std::string stored[4]; // By the part of the region
    } cases[] = {
        { descriptor, descriptor, { right, rightInCopy } },
        { descriptor, other, { right, "" } },
        { descriptor, std::string(FLASH_DESCRIPTOR_SIZE, '\xFF'), { right, "" } },
        // Nobody can sign it anew, and the manifest can cover the hash
        { withManifest, withManifest, { "", "" } },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const UByteArray image = toBytes(imageWithDescriptor(cases[i].descriptor, cases[i].backup));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        const UModelIndex index = model.index(0, 0, model.index(0, 0));
        REQUIRE(model.rowCount(index) == 4);
        for (int row = 0; row < 4; row++)
            CHECK(storedHashes(model, model.index(row, 0, index), image) == cases[i].stored[row]);
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_SUITE_END();

}
