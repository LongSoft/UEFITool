/* phoenix_flash_map_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the parser of the flash map of Phoenix firmware.
 */

#include <cstddef>
#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffsparser.h"
#include "../../parserinvariants.h"
#include "../../records.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "../uefi/uefi_volume.h"
#include "phoenix_flash_map.h"

namespace {

TEST_SUITE_BEGIN("phoenix_flash_map");

static const std::string MICROCODES("\x0E\x69\x3F\xFD\xB0\xB4\x68\x4D\x89\xDB\x19\xA1\xA3\x31\x8F\x90", 16);

static std::string entryOf(const std::string & guid, const UINT16 dataType)
{
    std::string entry(sizeof(PHOENIX_FLASH_MAP_ENTRY), '\0');
    entry.replace(0, guid.size(), guid);
    put(entry, offsetof(PHOENIX_FLASH_MAP_ENTRY, DataType), dataType, 2);
    put(entry, offsetof(PHOENIX_FLASH_MAP_ENTRY, EntryType), 0x10, 2);
    put(entry, offsetof(PHOENIX_FLASH_MAP_ENTRY, PhysicalAddress), 0xFFC00000, 8);
    put(entry, offsetof(PHOENIX_FLASH_MAP_ENTRY, Size), 0x4000, 4);
    put(entry, offsetof(PHOENIX_FLASH_MAP_ENTRY, Offset), 0x1000, 4);
    return entry;
}

static std::string flashMap(const std::string & entries, const UINT16 count)
{
    std::string map(sizeof(PHOENIX_FLASH_MAP_HEADER), '\0');
    map.replace(0, PHOENIX_FLASH_MAP_SIGNATURE_SIZE, "_FLASH_MAP");
    put(map, offsetof(PHOENIX_FLASH_MAP_HEADER, NumEntries), count, 2);
    put(map, offsetof(PHOENIX_FLASH_MAP_HEADER, Reserved), 0x77, 4);
    return map + entries;
}

TEST_CASE("The entries of a map are named by their GUID, and their data type is their subtype")
{
    const std::string entries =
        entryOf(MICROCODES, 1) + entryOf(std::string(16, '\x22'), 0) + entryOf(std::string(16, '\0'), 2);
    const UByteArray image = toBytes(nvramVolume(flashMap(entries, 3)));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(parser.getMessages().empty());
    const UModelIndex index = firstItem(model, Types::PhoenixFlashMapStore);
    REQUIRE(index.isValid());
    CHECK(str(model.name(index)) == "Phoenix SCT flash map");
    CHECK(str(model.info(index)).find("\nEntries: 3\nReserved: 00000077h") != std::string::npos);
    CHECK(model.headerSize(index) == sizeof(PHOENIX_FLASH_MAP_HEADER));

    struct ExpectedEntry {
        UINT8 subtype;
        const char* text;
    };
    const ExpectedEntry expected[] = {
        { Subtypes::DataFlashMapEntry, "Microcodes" },
        { Subtypes::VolumeFlashMapEntry, "" },
        { Subtypes::UnknownFlashMapEntry, "" },
    };
    REQUIRE(model.rowCount(index) == 3);
    for (int i = 0; i < 3; i++) {
        CAPTURE(i);
        const UModelIndex entry = model.index(i, 0, index);
        CHECK(model.type(entry) == Types::PhoenixFlashMapEntry);
        CHECK(model.subtype(entry) == expected[i].subtype);
        CHECK(str(model.text(entry)) == expected[i].text);
        CHECK(model.offset(entry) == sizeof(PHOENIX_FLASH_MAP_HEADER) + i * sizeof(PHOENIX_FLASH_MAP_ENTRY));
        CHECK(str(model.info(entry))
                  .find("\nEntry type: 0010h\nSize: 00004000h\nOffset: 00001000h\n"
                        "Physical address: FFC00000h")
              != std::string::npos);
    }
    CHECK(str(model.name(model.index(1, 0, index))) == "22222222-2222-2222-2222-222222222222");

    // The address of an entry in use is a reference to its range, which this image has no place for
    for (int i = 0; i < 3; i++) {
        CAPTURE(i);
        const std::vector<REFERENCE_RECORD> references = referencesOf(model, model.index(i, 0, index));
        const size_t expectedCount = i < 2 ? 1 : 0;
        REQUIRE(references.size() == expectedCount);
        if (references.empty())
            continue;
        CHECK(references[0].field == offsetof(PHOENIX_FLASH_MAP_ENTRY, PhysicalAddress));
        CHECK(references[0].width == 8);
        CHECK(references[0].encoding == ReferenceEncodings::PhysicalAddress);
        CHECK(references[0].value == 0xFFC00000);
    }
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("A map takes as many entries as fit in 4 KB")
{
    for (UINT16 count = PHOENIX_FLASH_MAP_MAX_ENTRIES; count <= PHOENIX_FLASH_MAP_MAX_ENTRIES + 1; count++) {
        CAPTURE(count);
        std::string entries;
        for (UINT16 i = 0; i < count; i++)
            entries += entryOf(MICROCODES, 1);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(nvramVolume(flashMap(entries, count)))) == U_SUCCESS);
        CHECK(countItems(model, Types::PhoenixFlashMapStore) == (int)(count <= PHOENIX_FLASH_MAP_MAX_ENTRIES));
        CHECK(parser.getMessages().empty());
    }
}

TEST_CASE("A map whose entries run past its volume is no item, and has a message")
{
    for (int i = 0; i < 2; i++) {
        CAPTURE(i);
        const bool isCut = i != 0;
        const std::string map = flashMap(entryOf(MICROCODES, 1) + entryOf(MICROCODES, 1), 2);
        std::string volume = nvramVolume(std::string());
        volume.replace(volume.size() - map.size() + isCut, map.size() - isCut, map.substr(0, map.size() - isCut));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(volume)) == U_SUCCESS);
        CHECK(countItems(model, Types::PhoenixFlashMapStore) == (int)!isCut);
        const std::string text = " can't be parsed: its 2 entries are larger than the rest of the volume";
        CHECK(messageCount(parser, text) == (size_t)isCut);
        if (isCut)
            CHECK(messageLevel(parser, text) == MessageLevels::Error);
    }
}

TEST_CASE("A volume goes on to the end in the flash map when the end in its header cuts a range of the map")
{
    // The flash begins at 1000h of the image, and its volume at 1000h of the flash. The header states 2000h bytes,
    // so the volume would end at 3000h of the flash
    const UINT32 flash = 0x1000;
    const UINT32 volumeStart = 0x2000;
    const UINT32 stated = 0x2000;
    const UINT16 data = PHOENIX_FLASH_MAP_DATA_TYPE_DATA_BLOCK;
    const std::string cutting = phoenixFlashMap(0x4000, 0x1000, 0x4000, 0x2800, 0x1000);
    const struct {
        const char* what;
        std::string map;       // At 4000h of the flash
        std::string secondMap; // At 6000h
        bool hasOtherVolume;   // From 3000h to 4000h
        bool isChecksumRight;
        UINT32 size; // Of the volume
    } cases[] = {
        { "range over the end", cutting, "", false, true, 0x4000 },
        { "wrong checksum", cutting, "", false, false, 0x4000 },
        { "range up to the end", phoenixFlashMap(0x4000, 0x1000, 0x4000, 0x2800, 0x800), "", false, false,
          stated },
        { "range behind the end", phoenixFlashMap(0x4000, 0x1000, 0x4000, 0x3000, 0x800), "", false, false,
          stated },
        { "range from the start", phoenixFlashMap(0x4000, 0x1000, 0x4000, 0x1000, 0x2001), "", false, false,
          0x4000 },
        { "range from before", phoenixFlashMap(0x4000, 0x1000, 0x4000, 0xFFF, 0x2800), "", false, false, stated },
        { "range to the mapped end", phoenixFlashMap(0x4000, 0x1000, 0x4000, 0x2800, 0x2800), "", false, false,
          0x4000 },
        { "range past it", phoenixFlashMap(0x4000, 0x1000, 0x4000, 0x2800, 0x2801), "", false, false, stated },
        { "smaller in the map", phoenixFlashMap(0x4000, 0x1000, 0x1000, 0x1800, 0x1000), "", false, false,
          stated },
        { "another volume", phoenixFlashMap(0x4000, 0x2000, 0x3000, 0x2800, 0x1000), "", false, false, stated },
        { "a copy of a map", phoenixFlashMap(0x3000, 0x1000, 0x4000, 0x2800, 0x1000), "", false, false, stated },
        { "no volume", phoenixFlashMap(0x4000, 0x1000, 0x4000, 0x2800, 0x1000, data), "", false, false, stated },
        { "up to the image's end", phoenixFlashMap(0x4000, 0x1000, 0x8000, 0x2800, 0x1000), "", false, false,
          0x8000 },
        { "past the image's end", phoenixFlashMap(0x4000, 0x1000, 0x8001, 0x2800, 0x1000), "", false, false,
          stated },
        { "two maps", cutting, phoenixFlashMap(0x6000, 0x1000, 0x4000, 0x2800, 0x1000), false, false, 0x4000 },
        { "two that differ", cutting, phoenixFlashMap(0x6000, 0x1000, 0x5000, 0x2800, 0x1000), false, false,
          stated },
        { "another volume in it", cutting, "", true, false, stated },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(cases[i].what);
        std::string volume = nvramVolume(std::string());
        volume.resize(0x8000, '\xFF');
        put(volume, offsetof(EFI_FIRMWARE_VOLUME_HEADER, FvLength), stated, 8);
        put(volume, sizeof(EFI_FIRMWARE_VOLUME_HEADER), stated / 0x1000, 4);
        put(volume, sizeof(EFI_FIRMWARE_VOLUME_HEADER) + sizeof(UINT32), 0x1000, 4);
        sumVolumeHeader(volume, sizeof(EFI_FIRMWARE_VOLUME_HEADER) + 2 * sizeof(EFI_FV_BLOCK_MAP_ENTRY));
        if (!cases[i].isChecksumRight)
            volume[offsetof(EFI_FIRMWARE_VOLUME_HEADER, Checksum)] ^= 1;
        std::string image = std::string(volumeStart, '\xFF') + volume;
        if (cases[i].hasOtherVolume)
            image.replace(flash + 0x3000, 0x1000, ffsVolume(std::vector<std::string>(), 0x1000));
        image.replace(flash + 0x4000, cases[i].map.size(), cases[i].map);
        image.replace(flash + 0x6000, cases[i].secondMap.size(), cases[i].secondMap);

        const UByteArray bytes = toBytes(image);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(bytes) == U_SUCCESS);
        const UModelIndex index = firstItem(model, Types::Volume);
        REQUIRE(index.isValid());
        CHECK(model.base(index) == volumeStart);
        CHECK(model.fullSize(index) == cases[i].size);
        const bool isFromMap = cases[i].size != stated;
        const char* const text =
            "Volume size stored in header 2000h cuts through a range of the Phoenix flash map";
        CHECK(messageCount(parser, text) == (size_t)isFromMap);
        if (isFromMap)
            CHECK(messageLevel(parser, text) == MessageLevels::Warning);
        CHECK(itemsWithMessage(parser, VolumeMessages::SizeDiffersFromBlockMap).empty());
        // The map has an item where it lies in the volume
        CHECK((countItems(model, Types::PhoenixFlashMapStore) != 0) == (cases[i].size >= 0x4000));
        CHECK(ParserInvariants(&model).verify(bytes).empty());
    }
}

TEST_CASE("Data with another signature is no map")
{
    std::string map = flashMap(entryOf(MICROCODES, 1), 1);
    map[PHOENIX_FLASH_MAP_SIGNATURE_SIZE - 1] = 'Q';
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(nvramVolume(map))) == U_SUCCESS);
    CHECK(countItems(model, Types::PhoenixFlashMapStore) == 0);
    CHECK(parser.getMessages().empty());
}

TEST_SUITE_END();

}
