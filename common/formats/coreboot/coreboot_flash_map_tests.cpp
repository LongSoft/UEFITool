/* coreboot_flash_map_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Tests of flash maps.
 */

#include <cstddef>
#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffsparser.h"
#include "../../parserinvariants.h"
#include "../../records.h"
#include "../../resolver.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "../../utility.h"
#include "../uefi/uefi_file.h"
#include "../uefi/uefi_section.h"
#include "coreboot_flash_map.h"

namespace {

TEST_SUITE_BEGIN("coreboot_flash_map");

static std::string mapArea(const UINT32 offset, const UINT32 size, const std::string & name, const UINT16 flags)
{
    std::string area(sizeof(COREBOOT_FLASH_MAP_AREA), '\0');
    put(area, offsetof(COREBOOT_FLASH_MAP_AREA, Offset), offset, 4);
    put(area, offsetof(COREBOOT_FLASH_MAP_AREA, Size), size, 4);
    area.replace(offsetof(COREBOOT_FLASH_MAP_AREA, Name), name.size(), name);
    put(area, offsetof(COREBOOT_FLASH_MAP_AREA, Flags), flags, 2);
    return area;
}

// A map of a flash of 256 KB, whose areas lie in each other
static std::string flashMap()
{
    std::string map(sizeof(COREBOOT_FLASH_MAP_HEADER), '\0');
    map.replace(0, 8, "__FMAP__");
    map[offsetof(COREBOOT_FLASH_MAP_HEADER, MajorVersion)] = 1;
    map[offsetof(COREBOOT_FLASH_MAP_HEADER, MinorVersion)] = 1;
    put(map, offsetof(COREBOOT_FLASH_MAP_HEADER, BaseAddress), 0xFFFC0000, 8);
    put(map, offsetof(COREBOOT_FLASH_MAP_HEADER, FlashSize), 0x40000, 4);
    map.replace(offsetof(COREBOOT_FLASH_MAP_HEADER, Name), 5, "FLASH");
    put(map, offsetof(COREBOOT_FLASH_MAP_HEADER, AreaCount), 2, 2);
    return map + mapArea(0, 0x40000, "WP_RO", 0) + mapArea(0x21000, 0x1000, "COREBOOT", 5);
}

TEST_CASE("A flash map is an item with one for each area")
{
    const std::string map = flashMap();
    const UByteArray image = imageWithControllerFirmware("data" + map + "data");
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(image).empty());
    REQUIRE(countItems(model, Types::CorebootFlashMap) == 1);
    const UModelIndex index = firstItem(model, Types::CorebootFlashMap);
    CHECK(model.name(index) == UString("Flash map"));
    CHECK(model.text(index) == UString("FLASH"));
    CHECK(itemTypeToUString(Types::CorebootFlashMap) == UString("Flash map"));
    CHECK(model.fullSize(index) == map.size());
    CHECK(str(model.info(index))
              .find("Map name: FLASH\nVersion: 1.1\nFlash address: FFFC0000h\nFlash size: 40000h (262144)\n"
                    "Area count: 2")
          != std::string::npos);

    REQUIRE(model.rowCount(index) == 2);
    const UModelIndex area = model.index(1, 0, index);
    CHECK(model.name(area) == UString("Flash area"));
    CHECK(model.text(area) == UString("COREBOOT"));
    CHECK(itemTypeToUString(Types::CorebootFlashMapArea) == UString("Flash map area"));
    CHECK(str(model.info(area))
              .find("Area name: COREBOOT\nArea offset: 21000h\nArea size: 1000h (4096)\n"
                    "Flags: 0005h (static, read-only)")
          != std::string::npos);
    CHECK(str(uniqueItemName(area)) == "Flash_map_area_Flash_area_COREBOOT");
    // Outside an AMD image the opened image needn't start where the flash does
    CHECK(referencesOf(model, area).empty());
}

TEST_CASE("Data with the signature of a flash map and fields that make no sense is none")
{
    const size_t firstArea = sizeof(COREBOOT_FLASH_MAP_HEADER);
    const size_t secondArea = firstArea + sizeof(COREBOOT_FLASH_MAP_AREA);
    const struct {
        size_t offset;
        std::string bytes;
    } cases[] = {
        { 4, "AP_x" },
        { offsetof(COREBOOT_FLASH_MAP_HEADER, MajorVersion), "\x02" },
        { offsetof(COREBOOT_FLASH_MAP_HEADER, AreaCount), std::string(1, '\0') },
        { offsetof(COREBOOT_FLASH_MAP_HEADER, AreaCount) + 1, "\x10" }, // More areas than there is data
        { offsetof(COREBOOT_FLASH_MAP_HEADER, Name), std::string(1, '\0') },
        { offsetof(COREBOOT_FLASH_MAP_HEADER, Name) + 1, "\x80" },
        { offsetof(COREBOOT_FLASH_MAP_HEADER, Name) + 1, "\x7F" },
        { offsetof(COREBOOT_FLASH_MAP_HEADER, Name), std::string(32, 'A') }, // No zero behind it
        { secondArea + offsetof(COREBOOT_FLASH_MAP_AREA, Name), "\x01" },
        { firstArea + offsetof(COREBOOT_FLASH_MAP_AREA, Offset), "\x01" }, // One byte behind the flash
        { secondArea + offsetof(COREBOOT_FLASH_MAP_AREA, Size), "\xFF\xFF\xFF\xFF" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string map = flashMap();
        map.replace(cases[i].offset, cases[i].bytes.size(), cases[i].bytes);
        const UByteArray image = imageWithControllerFirmware("data" + map + "data");
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        CHECK(countItems(model, Types::CorebootFlashMap) == 0);
    }
}

TEST_CASE("A flash map with more areas than real ones have is none")
{
    for (int extra = 0; extra < 2; extra++) {
        CAPTURE(extra);
        const size_t count = COREBOOT_FLASH_MAP_MAX_AREAS + extra;
        std::string map = flashMap();
        put(map, offsetof(COREBOOT_FLASH_MAP_HEADER, AreaCount), count, 2);
        for (size_t i = 2; i < count; i++)
            map += mapArea(0, 0x1000, "AREA", 0);
        const UByteArray image = imageWithControllerFirmware("data" + map + "data");
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(countItems(model, Types::CorebootFlashMap) == 1 - extra);
    }
}

TEST_CASE("In an AMD image, the areas of a flash map are references to the flash")
{
    std::string bytes(0x40000, '\xFF');
    placeAmdDirectories(bytes, std::vector<std::string>());
    const std::string map = flashMap();
    bytes.replace(0x30000, map.size(), map);
    const UByteArray image = toBytes(bytes);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(image).empty());
    const UModelIndex index = firstItem(model, Types::CorebootFlashMap);
    REQUIRE(index.isValid());
    const UModelIndex area = model.index(1, 0, index);
    const std::vector<REFERENCE_RECORD> references = referencesOf(model, area);
    REQUIRE(references.size() == 1);
    CHECK(references[0].field == offsetof(COREBOOT_FLASH_MAP_AREA, Offset));
    CHECK(references[0].value == 0x21000);
    ReferenceTarget target;
    REQUIRE(resolveReference(&model, area, references[0], target));
    CHECK(model.base(target.item) + target.offset == 0x21000);
    CHECK(model.type(target.item) == Types::DirectoryTable);
}

// 100h bytes, and then a flash of 10000h bytes with a map at 1000h and a file system at 3000h
static std::string flashWithAreas(const std::string & ownName, const UINT32 flashSize)
{
    const std::string areas = mapArea(0, 0x8000, "WP_RO", 0)
        + mapArea(0x1000, 0x1000, ownName, 0)
        + mapArea(0x2000, 0x1000, "RO_DATA", 0)
        + mapArea(0x3000, 0x5000, "COREBOOT", 0)
        + mapArea(0x8000, 0x4000, "RW", 0)
        + mapArea(0x8000, 0x4000, "RW_SHARED", 0)
        + mapArea(0x8000, 0x1000, "SHARED_DATA", 0);
    std::string map = flashMap().substr(0, sizeof(COREBOOT_FLASH_MAP_HEADER)) + areas;
    put(map, offsetof(COREBOOT_FLASH_MAP_HEADER, AreaCount), areas.size() / sizeof(COREBOOT_FLASH_MAP_AREA), 2);
    put(map, offsetof(COREBOOT_FLASH_MAP_HEADER, FlashSize), flashSize, 4);
    std::string flash(0x10000, '\x5A');
    flash.replace(0x1000, map.size(), map);
    const std::string file = std::string("LARCHIVE\0\0\0\x10\0\0\0\x50\0\0\0\0\0\0\0\x30", 24) + "config";
    flash.replace(0x3000, 0x40, padTo(padTo(file, 0x30, '\0'), 0x40, 'c'));
    return std::string(0x100, '\x11') + flash;
}

TEST_CASE("Paddings are cut at the areas of a flash map, and they and file systems have the name of the innermost")
{
    const UByteArray image = imageWithControllerFirmware(flashWithAreas("FMAP", 0x10000));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(image).empty());
    const UModelIndex root = model.index(0, 0);
    std::vector<std::string> items;
    for (int i = 0; i < model.rowCount(root); i++) {
        const UModelIndex item = model.index(i, 0, root);
        items.push_back(
            str(usprintf("%Xh ", model.base(item)) + model.name(item) + UString(" ") + model.text(item)));
    }
    const char* const expected[] = { "0h Padding ",
                                     "100h Padding WP_RO",
                                     "1100h Flash map FLASH",
                                     "125Eh Padding FMAP",
                                     "2100h Padding RO_DATA",
                                     "3100h CBFS COREBOOT",
                                     "3140h Padding COREBOOT",
                                     "8100h Padding SHARED_DATA",
                                     "9100h Padding RW_SHARED",
                                     "C100h Padding " };
    REQUIRE(items.size() == sizeof(expected) / sizeof(expected[0]) + 1);
    for (size_t i = 0; i + 1 < items.size(); i++)
        CHECK(items[i] == expected[i]);
}

// Counts the paddings below the item, and those of them with a text
static void countPaddings(const TreeModel & model, const UModelIndex & index, int & count, int & named)
{
    for (int i = 0; i < model.rowCount(index); i++) {
        const UModelIndex child = model.index(i, 0, index);
        if (model.type(child) == Types::Padding) {
            count++;
            named += model.text(child).isEmpty() ? 0 : 1;
        }
        countPaddings(model, child, count, named);
    }
}

TEST_CASE("Paddings in unpacked data and in a file system don't have the name of an area")
{
    const std::string data = std::string(0x40, 'Z') + jpegPicture() + std::string(0x40, 'Z');
    const std::string sections[] = { ffsSection(EFI_SECTION_RAW, data),
                                     zlibSection(ffsSection(EFI_SECTION_RAW, data)) };
    for (int i = 0; i < 2; i++) {
        CAPTURE(i);
        std::string flash = flashWithAreas("FMAP", 0x10000); // With 100h bytes in front of it
        const std::string volume = ffsVolume({ ffsFile(1, EFI_FV_FILETYPE_FREEFORM, sections[i]) });
        REQUIRE(volume.size() <= 0x1000);
        flash.replace(0x2100, volume.size(), volume);
        const std::string header = std::string("LARCHIVE\0\0\2\0\0\0\0\x50\0\0\0\0\0\0\0\x30", 24) + "config";
        flash.replace(0x3100, 0x230, padTo(padTo(header, 0x30, '\0') + data, 0x230, 'Z'));
        const UByteArray image = imageWithControllerFirmware(flash);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());

        int count = 0;
        int named = 0;
        const UModelIndex fileSystem = firstItem(model, Types::CbfsFileSystem);
        REQUIRE(str(model.text(fileSystem)) == "COREBOOT");
        countPaddings(model, fileSystem, count, named);
        CHECK(count > 0);
        CHECK(named == 0);
        count = 0;
        named = 0;
        countPaddings(model, firstItem(model, Types::Section), count, named);
        CHECK(count == 2);
        const int expectedNames = i == 0 ? 2 : 0; // Only those that aren't packed
        CHECK(named == expectedNames);
    }
}

TEST_CASE("A flash map that doesn't tell where the whole flash is in the image cuts no padding")
{
    const std::string images[] = { flashWithAreas("OTHER", 0x10000), flashWithAreas("FMAP", 0x20000),
                                   flashWithAreas("FMAP", 0x10000).substr(0x200) };
    for (size_t i = 0; i < 3; i++) {
        CAPTURE(i);
        const UByteArray image = imageWithControllerFirmware(images[i]);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        REQUIRE(countItems(model, Types::CorebootFlashMap) == 1);
        CHECK(countItems(model, Types::Padding) == 3);
        CHECK(model.text(firstItem(model, Types::CbfsFileSystem)).isEmpty());
    }
}

TEST_CASE("A flash map stays with its file outside a volume, which the brute-force search finds")
{
    const std::string file = ffsFile(0x41, EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, flashMap()));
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
    REQUIRE(countItems(normalModel, Types::CorebootFlashMap) == 1);
    // The item of the normal parse is marked for removal, and the one in the file follows it
    CHECK(countItems(model, Types::CorebootFlashMap) == 2);
    CHECK(countItems(model, Types::File) == countItems(normalModel, Types::File) + 1);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_SUITE_END();

}
