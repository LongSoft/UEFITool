/* insyde_flash_device_map_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the parser of Insyde's flash device map.
 */

#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffsparser.h"
#include "../../parserinvariants.h"
#include "../../records.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "../../utility.h"
#include "insyde_flash_device_map.h"

namespace {

TEST_SUITE_BEGIN("insyde_flash_device_map");

#define TEST_IMAGE_SIZE 0x1000
#define TEST_MAP_OFFSET 0x400
#define TEST_AREA_SIZE  0x80

static const std::string BOOT_VOLUME("\x56\x6D\xD7\xE3\x8A\x98\x6B\x4D\x89\x13\x64\xF2\xDF\x1D\xF6\xA6", 16);

static std::string entryOf(const std::string & guid, const UINT32 attributes, const UINT64 offset = 0)
{
    std::string entry = guid + std::string(sizeof(INSYDE_FLASH_DEVICE_MAP_ENTRY) - guid.size(), '\0');
    entry[offsetof(INSYDE_FLASH_DEVICE_MAP_ENTRY, RegionId)] = '\x1A';
    put(entry, offsetof(INSYDE_FLASH_DEVICE_MAP_ENTRY, RegionOffset), offset, 8);
    put(entry, offsetof(INSYDE_FLASH_DEVICE_MAP_ENTRY, RegionSize), TEST_AREA_SIZE, 8);
    put(entry, offsetof(INSYDE_FLASH_DEVICE_MAP_ENTRY, Attributes), attributes, 4);
    // The test image is blank in front of the map
    const UByteArray hash = hashOf(TCG_HASH_ALGORITHM_ID_SHA256, UByteArray(TEST_AREA_SIZE, '\xFF'));
    return entry + std::string(hash.constData(), hash.size());
}

// The map with the checksum of its header made right
static std::string summed(const std::string & map)
{
    std::string result = map;
    const size_t place = offsetof(INSYDE_FLASH_DEVICE_MAP_HEADER, Checksum);
    result[place] = 0;
    const UINT8* bytes = reinterpret_cast<const UINT8*>(result.data());
    result[place] = (char)calculateChecksum8(bytes, sizeof(INSYDE_FLASH_DEVICE_MAP_HEADER));
    return result;
}

static std::string mapOf(const std::string & entries, const UINT32 gap = 0)
{
    std::string map(sizeof(INSYDE_FLASH_DEVICE_MAP_HEADER) + gap, '\0');
    put(map, offsetof(INSYDE_FLASH_DEVICE_MAP_HEADER, Signature), INSYDE_FLASH_DEVICE_MAP_SIGNATURE, 4);
    put(map, offsetof(INSYDE_FLASH_DEVICE_MAP_HEADER, Size), map.size() + entries.size(), 4);
    put(map, offsetof(INSYDE_FLASH_DEVICE_MAP_HEADER, DataOffset), map.size(), 4);
    put(map, offsetof(INSYDE_FLASH_DEVICE_MAP_HEADER, EntrySize), 0x54, 4);
    put(map, offsetof(INSYDE_FLASH_DEVICE_MAP_HEADER, Revision), INSYDE_FLASH_DEVICE_MAP_MAX_REVISION, 1);
    return summed(map) + entries;
}

// The map in front of a volume. Areas are only verified in an image whose addresses a volume at its top tells
static UByteArray imageWith(const std::string & map, const bool hasTopVolume = false)
{
    const std::vector<std::string> files;
    std::string image(TEST_IMAGE_SIZE, '\xFF');
    image.replace(TEST_MAP_OFFSET, map.size(), map);
    const std::string volume = hasTopVolume ? topVolume(files) : ffsVolume(files, TEST_IMAGE_SIZE);
    return toBytes(image + volume);
}

static bool holds(const TreeModel & model, const UModelIndex & index, const std::string & text)
{
    return str(model.info(index)).find(text) != std::string::npos;
}

TEST_CASE("The entries of a map are named by their GUID, or have the GUID as their name")
{
    const std::string entries = entryOf(BOOT_VOLUME, 1, 0x100) + entryOf(std::string(16, '\x22'), 3);
    const UINT32 gaps[] = { 0, 8 };
    for (size_t i = 0; i < 2; i++) {
        CAPTURE(i);
        std::string map = mapOf(entries, gaps[i]);
        put(map, offsetof(INSYDE_FLASH_DEVICE_MAP_HEADER, FdBaseAddress), 0xFF000000, 8);
        const UByteArray image = imageWith(summed(map));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(parser.getMessages().empty());
        const UModelIndex index = firstItem(model, Types::InsydeFlashDeviceMapStore);
        REQUIRE(index.isValid());
        CHECK(str(model.name(index)) == "Insyde H2O FlashDeviceMap");
        CHECK(model.offset(index) == TEST_MAP_OFFSET);
        CHECK(model.headerSize(index) == sizeof(INSYDE_FLASH_DEVICE_MAP_HEADER) + gaps[i]);
        CHECK(holds(model, index,
                    "\nEntry size: 54h (84)\nEntry format: 00h\nRevision: 04h\nExtension count: 0\n"
                    "Flash descriptor base address: FF000000h\nChecksum: "));

        REQUIRE(model.rowCount(index) == 2);
        const UModelIndex entry = model.index(0, 0, index);
        CHECK(model.type(entry) == Types::InsydeFlashDeviceMapEntry);
        CHECK(str(model.name(entry)) == "Boot Firmware Volume");
        CHECK(model.headerSize(entry) == sizeof(INSYDE_FLASH_DEVICE_MAP_ENTRY));
        CHECK(model.bodySize(entry) == 0x20);
        CHECK(holds(model, entry,
                    "\nRegion type: E3D76D56-988A-4D6B-8913-64F2DF1DF6A6\n"
                    "Region ID: 1A000000000000000000000000000000\n"
                    "Region address: FF000100h\nRegion size: 00000080h\n"
                    "Attributes: 00000001h (EntryValid, HashIgnored)\nSHA256: "));
        const UModelIndex unknown = model.index(1, 0, index);
        CHECK(str(model.name(unknown)) == "22222222-2222-2222-2222-222222222222");
        CHECK(holds(model, unknown, "\nAttributes: 00000003h (EntryIgnored, HashIgnored)\n"));
        CHECK(parser.getSecurityInfo().isEmpty());
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("The checksum of a map covers its header")
{
    // The last byte of the header, and the first one of the entries
    const size_t changed[] = { sizeof(INSYDE_FLASH_DEVICE_MAP_HEADER) - 1,
                               sizeof(INSYDE_FLASH_DEVICE_MAP_HEADER) };
    for (size_t i = 0; i < 2; i++) {
        CAPTURE(i);
        std::string map = mapOf(entryOf(BOOT_VOLUME, 1));
        map[changed[i]] ^= 1;
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(imageWith(map)) == U_SUCCESS);
        const UModelIndex index = firstItem(model, Types::InsydeFlashDeviceMapStore);
        const char* checksum = i == 0 ? "h, invalid, should be " : "h, valid";
        CHECK(holds(model, index, checksum));
        const std::string text = "FlashDeviceMap store checksum is invalid";
        CHECK(countMessages(parser, text, index) == (size_t)(i == 0));
        if (i == 0)
            CHECK(messageLevel(parser, text) == MessageLevels::Error);
    }
}

TEST_CASE("The hash of an area is verified unless the entry says that it can be modified or is ignored")
{
    std::string changed = entryOf(BOOT_VOLUME, 0);
    changed[changed.size() - 1] = (char)(changed[changed.size() - 1] ^ 1);
    std::string ignored = changed;
    put(ignored, offsetof(INSYDE_FLASH_DEVICE_MAP_ENTRY, Attributes), 2, 4);
    const std::string entries = entryOf(BOOT_VOLUME, 0, 0x100) + changed + entryOf(BOOT_VOLUME, 1) + ignored;
    std::string map = mapOf(entries);
    const UINT32 imageAddress = 0xFFFEF000; // Of its 11000h bytes below 4 GB
    put(map, offsetof(INSYDE_FLASH_DEVICE_MAP_HEADER, FdBaseAddress), imageAddress, 8);
    const UByteArray image = imageWith(map, true);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex index = firstItem(model, Types::InsydeFlashDeviceMapStore);
    REQUIRE(model.rowCount(index) == 4);
    const UINT8 results[] = { IntegrityResults::Valid, IntegrityResults::Invalid };
    for (int i = 0; i < 2; i++) {
        const std::vector<INTEGRITY_RECORD> integrity = integrityOf(model, model.index(i, 0, index));
        REQUIRE(integrity.size() == 1);
        CHECK(integrity[0].result == results[i]);
    }
    CHECK(storedHashes(model, model.index(0, 0, index), image) == "SHA-256 at 34h over 100h+80h: right\n");
    CHECK(storedHashes(model, model.index(1, 0, index), image) == "SHA-256 at 34h over 0h+80h: wrong\n");
    CHECK(holds(model, model.index(3, 0, index), "\nAttributes: 00000002h (EntryIgnored, HashIgnored)\n"));
    for (int i = 2; i < 4; i++) {
        CHECK(integrityOf(model, model.index(i, 0, index)).empty());
        CHECK(storedHashes(model, model.index(i, 0, index), image).empty());
    }
    CHECK(messageCount(parser, "hash mismatch") == 1);
    CHECK(messageCount(parser, "Insyde protected range [0h:80h] hash mismatch") == 1);

    const std::string security = str(parser.getSecurityInfo());
    CHECK(security.find("Insyde Flash Device Map found at base 00000400h\nProtected ranges:\n"
                        "Address: FFFEF100h Size: 80h\nHash: ")
          != std::string::npos);
    CHECK(security.find("Address: FFFEF000h Size: 80h\nHash: ") != std::string::npos);
    CHECK(security.find("found at base") == security.rfind("found at base"));
}

TEST_CASE("An area without a size or an address has no hash to verify")
{
    std::string withoutSize = entryOf(BOOT_VOLUME, 0);
    put(withoutSize, offsetof(INSYDE_FLASH_DEVICE_MAP_ENTRY, RegionSize), 0, 8);
    const std::string map = mapOf(withoutSize + entryOf(BOOT_VOLUME, 0, UINT32_MAX));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(imageWith(map, true)) == U_SUCCESS);
    const UModelIndex index = firstItem(model, Types::InsydeFlashDeviceMapStore);
    REQUIRE(model.rowCount(index) == 2);
    CHECK(integrityOf(model, model.index(0, 0, index)).empty());
    CHECK(integrityOf(model, model.index(1, 0, index)).empty());
    CHECK(messageCount(parser, "Insyde protected range") == 0);
    CHECK(str(parser.getSecurityInfo()).find("Insyde Flash Device Map") == std::string::npos);
}

TEST_CASE("Unknown attributes of an entry are shown and have a message")
{
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(imageWith(mapOf(entryOf(BOOT_VOLUME, 0x31)))) == U_SUCCESS);
    const UModelIndex index = firstItem(model, Types::InsydeFlashDeviceMapStore);
    CHECK(holds(model, model.index(0, 0, index),
                "\nAttributes: 00000031h (EntryValid, HashIgnored, unknown 30h)\n"));
    const std::string text = "FlashDeviceMap entry with unknown attributes 00000030h";
    CHECK(messageCount(parser, text) == 1);
    CHECK(messageLevel(parser, text) == MessageLevels::Warning);
}

TEST_CASE("A map with entries of another kind is an item without entries, and has a message")
{
    const size_t offsets[] = { offsetof(INSYDE_FLASH_DEVICE_MAP_HEADER, EntrySize),
                               offsetof(INSYDE_FLASH_DEVICE_MAP_HEADER, EntryFormat) };
    for (size_t i = 0; i < 2; i++) {
        CAPTURE(i);
        std::string map = mapOf(entryOf(BOOT_VOLUME, 0) + "more");
        map[offsets[i]]++;
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(imageWith(summed(map))) == U_SUCCESS);
        const UModelIndex index = firstItem(model, Types::InsydeFlashDeviceMapStore);
        REQUIRE(index.isValid());
        CHECK(model.rowCount(index) == 0);
        CHECK(model.bodySize(index) == 0x58);
        const std::string text = "FlashDeviceMap store with unknown entry format or size";
        CHECK(messageCount(parser, text) == 1);
        CHECK(messageLevel(parser, text) == MessageLevels::Warning);
    }
}

TEST_CASE("A map of a newer revision is no item, and has a message if its size fits")
{
    const UINT32 sizes[] = { 0x70, sizeof(INSYDE_FLASH_DEVICE_MAP_HEADER) - 1,
                             2 * TEST_IMAGE_SIZE - TEST_MAP_OFFSET + 1 };
    for (size_t i = 0; i < sizeof(sizes) / sizeof(sizes[0]); i++) {
        CAPTURE(i);
        std::string map = mapOf(entryOf(BOOT_VOLUME, 0));
        put(map, offsetof(INSYDE_FLASH_DEVICE_MAP_HEADER, Revision), INSYDE_FLASH_DEVICE_MAP_MAX_REVISION + 1, 1);
        put(map, offsetof(INSYDE_FLASH_DEVICE_MAP_HEADER, Size), sizes[i], 4);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(imageWith(summed(map))) == U_SUCCESS);
        CHECK(countItems(model, Types::InsydeFlashDeviceMapStore) == 0);
        const std::string text = "Insyde Flash Device Map candidate with unknown revision 5";
        CHECK(messageCount(parser, text) == (size_t)(i == 0));
        if (i == 0)
            CHECK(messageLevel(parser, text) == MessageLevels::Warning);
    }
}

TEST_CASE("A map whose sizes contradict each other is no item")
{
    struct FieldCase {
        size_t offset;
        UINT32 value;
        bool isMap;
    };
    const size_t size = offsetof(INSYDE_FLASH_DEVICE_MAP_HEADER, Size);
    const size_t dataOffset = offsetof(INSYDE_FLASH_DEVICE_MAP_HEADER, DataOffset);
    const FieldCase cases[] = {
        { size, 0x1C + 0x54, true },       { size, 0, false },          { size, 0x1C + 0x54 - 1, false },
        { size, 0x1C + 0x54 + 1, false },  { size, 0x1C, true },        { size, 0x1B, false },
        { size, 0x1C01, false },           { size, 0xFFFFFFFF, false }, { dataOffset, 0x1B, false },
        { dataOffset, 0x1C + 0x54, true }, { dataOffset, 0, false },    { dataOffset, 0x1C + 0x54 + 0x54, false },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string map = mapOf(entryOf(BOOT_VOLUME, 1));
        put(map, cases[i].offset, cases[i].value, 4);
        const UByteArray image = imageWith(summed(map));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(countItems(model, Types::InsydeFlashDeviceMapStore) == (int)cases[i].isMap);
        CHECK(parser.getMessages().empty());
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("The entries of a map lie behind its header and in the map, whatever their format is")
{
    const UINT32 dataOffsets[] = { 0x1B, 0x1C, 0x70, 0x71 };
    for (size_t i = 0; i < sizeof(dataOffsets) / sizeof(dataOffsets[0]); i++) {
        CAPTURE(i);
        std::string map = mapOf(entryOf(BOOT_VOLUME, 1));
        put(map, offsetof(INSYDE_FLASH_DEVICE_MAP_HEADER, EntryFormat), 1, 1);
        put(map, offsetof(INSYDE_FLASH_DEVICE_MAP_HEADER, DataOffset), dataOffsets[i], 4);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(imageWith(summed(map))) == U_SUCCESS);
        const bool isMap = i == 1 || i == 2;
        CHECK(countItems(model, Types::InsydeFlashDeviceMapStore) == (int)isMap);
        if (isMap)
            CHECK(model.headerSize(firstItem(model, Types::InsydeFlashDeviceMapStore)) == dataOffsets[i]);
    }
}

TEST_SUITE_END();

}
