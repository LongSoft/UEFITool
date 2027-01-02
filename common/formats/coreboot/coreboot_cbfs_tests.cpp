/* coreboot_cbfs_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Tests of CBFS.
 */

#include <cstddef>
#include <string>
#include <utility>
#include <vector>

#include "../../../tests/unit/cbfs_images.h"
#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffsparser.h"
#include "../../iteminfo.h"
#include "../../parsercontext.h"
#include "../../parserinvariants.h"
#include "../../resolver.h"
#include "../../records.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "../../utility.h"
#include "../uefi/uefi_file.h"
#include "../uefi/uefi_section.h"
#include "coreboot_cbfs.h"
#include "coreboot_flash_map.h"

namespace {

TEST_SUITE_BEGIN("coreboot_cbfs");

TEST_CASE("The files of a CBFS are items with their names, types and attributes")
{
    const std::string stage =
        attribute(CBFS_ATTRIBUTE_STAGE, number(1) + number(0x2000) + number(0x10) + number(0x800));
    const std::string packed =
        attribute(CBFS_ATTRIBUTE_COMPRESSION, number(CBFS_COMPRESSION_ZSTD) + number(0x5000));
    const std::string data = "data";
    const std::string files = aligned(cbfsFile(CBFS_FILE_RAW, "config", data, hashAttribute(data)))
        + aligned(cbfsFile(CBFS_FILE_STAGE, "fallback/stage", "code", stage), '\x5A') // Old data in the alignment
        + aligned(cbfsFile(CBFS_FILE_RAW, "locale", zstdStream(std::string(0x5000, 'x')),
                           packed + std::string(8, '\xFF')))
        + aligned(cbfsFile(CBFS_FILE_EMPTY, "", std::string(0x30, '\xFF')))
        + aligned(cbfsFile(CBFS_FILE_CMOS_LAYOUT, "cmos_layout.bin", "cmos"));
    // It doesn't start at a boundary of the image
    const UByteArray image = imageWithControllerFirmware("data" + files + "rest");
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(image).empty());
    CHECK_FALSE(hasMessage(parser, "CBFS"));

    REQUIRE(countItems(model, Types::CbfsFileSystem) == 1);
    const UModelIndex index = firstItem(model, Types::CbfsFileSystem);
    CHECK(model.name(index) == UString("CBFS"));
    CHECK(itemTypeToUString(Types::CbfsFileSystem) == UString("CBFS"));
    CHECK(model.fullSize(index) == files.size());
    CHECK(str(model.info(index)).find("File count: 5") != std::string::npos);
    REQUIRE(model.rowCount(index) == 5);

    const UModelIndex config = model.index(0, 0, index);
    CHECK(model.name(config) == UString("CBFS file"));
    CHECK(model.text(config) == UString("config"));
    CHECK(itemTypeToUString(Types::CbfsFile) == UString("CBFS file"));
    CHECK(itemSubtypeToUString(Types::CbfsFile, model.subtype(config)) == UString("Raw"));
    CHECK(model.body(config) == toBytes(data));
    CHECK(isUniformByte(model.tail(config), 0xFF) > 0);
    CHECK(str(model.info(config)).find("File name: config\nFile type: 50h\nSHA256 data hash: valid")
          != std::string::npos);
    CHECK(str(uniqueItemName(config)) == "CBFS_file_Raw_CBFS_file_config");

    const UModelIndex code = model.index(1, 0, index);
    CHECK(itemSubtypeToUString(Types::CbfsFile, model.subtype(code)) == UString("Stage"));
    CHECK(str(model.info(code))
              .find("File type: 11h\nLoad address: 100002000h\nEntry point: 100002010h\n"
                    "Memory size: 800h (2048)")
          != std::string::npos);
    CHECK(str(model.info(model.index(2, 0, index)))
              .find("File type: 50h\nCompression algorithm: Zstandard\nUncompressed size: 5000h (20480)")
          != std::string::npos);

    const UModelIndex empty = model.index(3, 0, index);
    CHECK(itemSubtypeToUString(Types::CbfsFile, model.subtype(empty)) == UString("Empty"));
    CHECK(model.text(empty).isEmpty());
    CHECK(str(model.info(empty)).find("File name") == std::string::npos);
    CHECK(itemSubtypeToUString(Types::CbfsFile, model.subtype(model.index(4, 0, index)))
          == UString("CMOS layout"));
}

TEST_CASE("A wrong hash of a CBFS file is an error, and one of another kind isn't verified")
{
    const std::string data = "data";
    std::string wrong = hashAttribute(data);
    wrong[wrong.size() - 1] = (char)(wrong[wrong.size() - 1] ^ 1);
    const std::string other = attribute(CBFS_ATTRIBUTE_HASH, number(1) + std::string(20, '\x11'));
    const std::string files = aligned(cbfsFile(CBFS_FILE_RAW, "wrong", data, wrong))
        + aligned(cbfsFile(CBFS_FILE_RAW, "other", data, other));
    const UByteArray image = imageWithControllerFirmware(files);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(image).empty());
    const UModelIndex index = firstItem(model, Types::CbfsFileSystem);
    REQUIRE(model.rowCount(index) == 2);
    CHECK(countMessages(parser, "Hash of the CBFS file is invalid", model.index(0, 0, index)) == 1);
    CHECK(str(model.info(model.index(0, 0, index))).find("SHA256 data hash: invalid") != std::string::npos);
    CHECK(str(model.info(model.index(1, 0, index))).find("Data hash: not verified, the algorithm isn't supported")
          != std::string::npos);

    // The hash covers the data of the file alone
    const std::vector<INTEGRITY_RECORD> records = integrityOf(model, model.index(0, 0, index));
    REQUIRE(records.size() == 1);
    CHECK(records[0].mechanism == IntegrityMechanisms::CbfsFileHash);
    CHECK(records[0].result == IntegrityResults::Invalid);
    CHECK(records[0].offset
          == model.base(model.index(0, 0, index)) + model.header(model.index(0, 0, index)).size());
    CHECK(records[0].size == data.size());
}

TEST_CASE("The hash of a CBFS file that was filled in later isn't wrong, as it's that of an empty one")
{
    // The hash was made when the file held zeros. In a file of another size it is wrong
    const std::string data = "data";
    const std::string files =
        aligned(cbfsFile(CBFS_FILE_RAW, "later", data, hashAttribute(std::string(data.size(), '\0'))))
        + aligned(cbfsFile(CBFS_FILE_RAW, "wrong", data, hashAttribute(std::string(data.size() + 1, '\0'))));
    const UByteArray image = imageWithControllerFirmware(files);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(image).empty());
    const UModelIndex index = firstItem(model, Types::CbfsFileSystem);
    REQUIRE(model.rowCount(index) == 2);
    const UModelIndex later = model.index(0, 0, index);
    CHECK(countMessages(parser, "Hash of the CBFS file is invalid", later) == 0);
    CHECK(countMessages(parser, "Hash of the CBFS file is invalid", model.index(1, 0, index)) == 1);
    CHECK(str(model.info(later)).find("SHA256 data hash: not verified, it is that of zeros") != std::string::npos);
    const std::vector<INTEGRITY_RECORD> records = integrityOf(model, later);
    REQUIRE(records.size() == 1);
    CHECK(records[0].result == IntegrityResults::NotVerified);
}

TEST_CASE("The hash of a CBFS file without data is verified, but covers no bytes")
{
    const std::string none;
    const std::string files = aligned(cbfsFile(CBFS_FILE_RAW, "empty", none, hashAttribute(none)))
        + aligned(cbfsFile(CBFS_FILE_RAW, "other", "data"));
    const UByteArray image = imageWithControllerFirmware(files);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK_FALSE(hasMessage(parser, "invariant"));
    CHECK(ParserInvariants(&model).verify(image).empty());
    const UModelIndex file = model.index(0, 0, firstItem(model, Types::CbfsFileSystem));
    REQUIRE(file.isValid());
    CHECK(str(model.info(file)).find("SHA256 data hash: valid") != std::string::npos);
    CHECK(integrityOf(model, file).empty());
}

// Four files with what the hash over the headers goes over, and a last one that holds it
struct HashedFiles {
    std::string settings;
    std::string deleted;
    std::string empty;
    std::string last; // Without its data
    std::string hash;

    explicit HashedFiles(const UINT32 lastType)
        : settings(cbfsFile(CBFS_FILE_RAW, "config", "data", attribute(CBFS_ATTRIBUTE_ALIGNMENT, number(0x40)))),
          deleted(cbfsFile(CBFS_FILE_DELETED, "old", "none")),
          empty(cbfsFile(CBFS_FILE_EMPTY, "", std::string(0x30, '\xFF'))),
          last(headerOf(cbfsFile(lastType, "last", std::string(HEADERS_HASH_SIZE, 'x')), HEADERS_HASH_SIZE)),
          hash(headersHash(headerOf(settings, 4) + last))
    { }
    std::string bytes() const { return aligned(settings) + aligned(deleted) + aligned(empty) + last + hash; }
};

static const char* const headersLine = "SHA256 CBFS headers hash: ";

TEST_CASE("The hash over the headers of a CBFS is verified, wherever it lies")
{
    const HashedFiles inBlock(CBFS_FILE_BOOT_BLOCK);
    const HashedFiles inFile(CBFS_FILE_RAW);
    const std::string empty(HEADERS_HASH_SIZE, '\xFF');
    const std::string cases[] = {
        inBlock.bytes(),
        inFile.bytes(),
        // Behind the file system, and in front of it
        aligned(inFile.settings) + inFile.last + empty + "padding" + inFile.hash,
        inFile.hash + "padding" + aligned(inFile.settings) + inFile.last + empty,
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const UByteArray image = imageWithControllerFirmware(cases[i]);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        CHECK_FALSE(hasMessage(parser, "CBFS"));
        const UModelIndex system = firstItem(model, Types::CbfsFileSystem);
        const UModelIndex first = model.index(0, 0, system);
        const UModelIndex last = model.index(model.rowCount(system) - 1, 0, system);
        const UINT32 place = (UINT32)image.indexOf(toBytes(CBFS_HEADERS_HASH_SIGNATURE));
        UINT32 offset = 0;
        const UModelIndex holder = model.findByBase(place, UModelIndex(), &offset);
        CHECK(str(model.info(holder)).find(headersLine + std::string("valid")) != std::string::npos);
        const UString expected =
            usprintf("SHA-256 at %Xh over %Xh+%Xh %Xh+%Xh: right\n", (UINT32)(offset + sizeof(CBFS_HEADERS_HASH)),
                     model.base(first), 0x34U, model.base(last), 0x28U);
        CHECK(storedHashes(model, holder, image) == str(expected));
    }
}

TEST_CASE("Only a change in the header of a file that isn't empty breaks the hash over the headers")
{
    const HashedFiles files(CBFS_FILE_RAW);
    const std::string bytes = files.bytes();
    const size_t deleted = aligned(files.settings).size();
    const size_t empty = deleted + aligned(files.deleted).size();
    const struct {
        size_t place;
        char byte;
        bool isValid;
    } cases[] = {
        { sizeof(CBFS_FILE_HEADER), 'k', false },
        { offsetof(CBFS_FILE_HEADER, DataSize) + 3, 3, false },
        { offsetof(CBFS_FILE_HEADER, Type) + 3, CBFS_FILE_MMA, false },
        { files.settings.size() - 5, 0x20, false }, // The alignment
        { files.settings.size() - 4, 'D', true },
        { deleted + sizeof(CBFS_FILE_HEADER), 'O', true },
        { empty + files.empty.size() - 1, 'E', true },
        { empty + offsetof(CBFS_FILE_HEADER, Type), 0, false }, // Not an empty one any more
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string changed = bytes;
        REQUIRE(changed[cases[i].place] != cases[i].byte);
        changed[cases[i].place] = cases[i].byte;
        const UByteArray image = imageWithControllerFirmware(changed);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        const UModelIndex last = model.index(3, 0, firstItem(model, Types::CbfsFileSystem));
        const std::string info = str(model.info(last));
        CHECK(hasMessage(parser, "Hash of the CBFS headers is invalid") != cases[i].isValid);
        CHECK((info.find(headersLine + std::string("valid")) != std::string::npos) == cases[i].isValid);
        const bool hasBoth =
            info.find("Stored hash: ") != std::string::npos && info.find("Computed hash: ") != std::string::npos;
        CHECK(hasBoth != cases[i].isValid);
        const std::vector<INTEGRITY_RECORD> records = integrityOf(model, last);
        REQUIRE_FALSE(records.empty());
        CHECK(records[0].mechanism == IntegrityMechanisms::CbfsHeadersHash);
        CHECK(records[0].result == integrityResultOf(cases[i].isValid));
    }
}

// A map of areas with these places and sizes in the image
static std::string mapOfAreas(const std::vector<std::pair<std::string, std::pair<UINT32, UINT32>>> & areas)
{
    std::string map(sizeof(COREBOOT_FLASH_MAP_HEADER), '\0');
    map.replace(0, 8, "__FMAP__");
    map[offsetof(COREBOOT_FLASH_MAP_HEADER, MajorVersion)] = 1;
    map.replace(offsetof(COREBOOT_FLASH_MAP_HEADER, Name), 5, "FLASH");
    put(map, offsetof(COREBOOT_FLASH_MAP_HEADER, FlashSize), 0x3000, 4);
    put(map, offsetof(COREBOOT_FLASH_MAP_HEADER, AreaCount), areas.size(), 2);
    for (size_t i = 0; i < areas.size(); i++) {
        std::string area(sizeof(COREBOOT_FLASH_MAP_AREA), '\0');
        put(area, offsetof(COREBOOT_FLASH_MAP_AREA, Offset), areas[i].second.first, 4);
        put(area, offsetof(COREBOOT_FLASH_MAP_AREA, Size), areas[i].second.second, 4);
        area.replace(offsetof(COREBOOT_FLASH_MAP_AREA, Name), areas[i].first.size(), areas[i].first);
        map += area;
    }
    return map;
}

TEST_CASE("Of several file systems the hash over the headers is that of the one it fits")
{
    static const UINT32 secondStart = 0x1000;
    const std::string one = cbfsFile(CBFS_FILE_RAW, "one", "1");
    const std::string two = cbfsFile(CBFS_FILE_RAW, "two", "22");
    const std::string three = cbfsFile(CBFS_FILE_RAW, "three", std::string(HEADERS_HASH_SIZE, 'x'));
    const std::string threeHeader = headerOf(three, HEADERS_HASH_SIZE);
    const std::string other = headersHash("others");
    const std::pair<UINT32, UINT32> first(0, secondStart);
    const std::pair<UINT32, UINT32> second(secondStart, secondStart);
    const std::pair<UINT32, UINT32> own(2 * secondStart, secondStart);
    const std::string named = mapOfAreas({ { "FMAP", own }, { "FW_MAIN_A", first }, { "COREBOOT", second } });
    const struct {
        std::string first;
        std::string second;
        std::string map;
        UINT32 covered; // The file system the hash is for
        bool isValid;
    } cases[] = {
        { one, two + headersHash(headerOf(one, 1)), "", 0, true },
        { one + headersHash(headerOf(two, 2)), two, "", secondStart, true },
        // One that fits none is for the area with the files that never change, or for the files around it
        { one, two + other, named, secondStart, false },
        { one + other, two, named, secondStart, false },
        { one, threeHeader + other, "", secondStart, false },
        { one, two + other, "", 0, false },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string area = cases[i].first;
        area.resize(secondStart, 'x');
        area += cases[i].second;
        area.resize(2 * secondStart, 'x');
        const UByteArray image = imageWithControllerFirmware(area + cases[i].map);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        CHECK(hasMessage(parser, "Hash of the CBFS headers is invalid") != cases[i].isValid);
        const UINT32 place = (UINT32)image.indexOf(toBytes(CBFS_HEADERS_HASH_SIGNATURE));
        const std::vector<INTEGRITY_RECORD> records = integrityOf(model, model.findByBase(place));
        REQUIRE(records.size() == 1);
        CHECK(records[0].offset == cases[i].covered);
    }
}

// Two flash maps in front of a file system whose only file holds the hash over its header, with bytes behind it
struct HashedMap {
    static const UINT32 SECOND_MAP = 0x200;
    static const UINT32 FILES_START = 0x400;
    std::string first;
    std::string second;

    HashedMap()
        : first(flashMapOf({ { 0, FILES_START, "FMAP" }, { FILES_START, 0x1000, "COREBOOT" } }, 0x3000)),
          second(flashMapOf({ { SECOND_MAP, SECOND_MAP, "FMAP" } }, 0x3000))
    { }
    UByteArray image(const std::string & behind, const std::string & before = std::string()) const
    {
        const size_t size = before.size() + HEADERS_HASH_SIZE + behind.size();
        const std::string header = headerOf(cbfsFile(CBFS_FILE_RAW, "one", std::string(size, 'x')), size);
        const std::string maps = padTo(padTo(first, SECOND_MAP, 'x') + second, FILES_START, 'x');
        return imageWithControllerFirmware(maps + header + before + headersHash(header) + behind);
    }
};

static const char* const mapLine = "SHA256 flash map hash: ";

TEST_CASE("The hash of the flash map behind the one over the headers is verified")
{
    const HashedMap maps;
    const struct {
        std::string hash;
        UINT32 covered; // The place of the map
        size_t size;
        bool isValid;
    } cases[] = {
        { sha256Of(maps.first), 0, maps.first.size(), true },
        { sha256Of(maps.second), HashedMap::SECOND_MAP, maps.second.size(), true },
        { sha256Of("another map"), 0, maps.first.size(), false },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const UByteArray image = maps.image(cases[i].hash);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        const UINT32 place = (UINT32)image.indexOf(toBytes(CBFS_HEADERS_HASH_SIGNATURE));
        UINT32 offset = 0;
        const UModelIndex holder = model.findByBase(place, UModelIndex(), &offset);
        CHECK(hasMessage(parser, "Hash of the flash map is invalid") != cases[i].isValid);
        const std::string info = str(model.info(holder));
        CHECK(info.find(headersLine + std::string("valid")) != std::string::npos);
        CHECK((info.find(mapLine + std::string("valid")) != std::string::npos) == cases[i].isValid);
        CHECK((info.find(mapLine + std::string("invalid")) != std::string::npos) != cases[i].isValid);
        const std::vector<INTEGRITY_RECORD> records = integrityOf(model, holder);
        REQUIRE(records.size() == 2);
        CHECK(records[1].mechanism == IntegrityMechanisms::FlashMapHash);
        CHECK(records[1].result == integrityResultOf(cases[i].isValid));
        CHECK(records[1].offset == cases[i].covered);
        CHECK(records[1].size == cases[i].size);
        const UString stored = usprintf("SHA-256 at %Xh over %Xh+%Xh: ", (UINT32)(offset + HEADERS_HASH_SIZE),
                                        cases[i].covered, (UINT32)cases[i].size);
        CHECK(storedHashes(model, holder, image).find(str(stored)) != std::string::npos);
    }
}

TEST_CASE("Without a flash map or its hash, nothing is said about one")
{
    const HashedMap maps;
    HashedMap none;
    none.first = "no map";
    none.second = "none";
    const std::string hash = sha256Of(maps.first);
    const std::string cut = hash.substr(0, hash.size() - 1);
    // Up to the next file, so that the file has no bytes behind its data
    const size_t cutSize = cbfsFile(CBFS_FILE_RAW, "one", "").size() + HEADERS_HASH_SIZE + cut.size();
    const std::string filler(aligned(std::string(cutSize, 'x')).size() - cutSize, 'x');
    const UByteArray cases[] = {
        maps.image(std::string(hash.size(), '\0')),
        maps.image(std::string(hash.size(), '\xFF')),
        maps.image(cut, filler),
        none.image(hash),
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(cases[i]) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(cases[i]).empty());
        CHECK_FALSE(hasMessage(parser, "flash map"));
        const UINT32 place = (UINT32)cases[i].indexOf(toBytes(CBFS_HEADERS_HASH_SIGNATURE));
        const UModelIndex holder = model.findByBase(place);
        CHECK(str(model.info(holder)).find("flash map") == std::string::npos);
        CHECK(integrityOf(model, holder).size() == 1);
    }
}

TEST_CASE("The signature of a hash over the headers alone is none")
{
    const std::string file = cbfsFile(CBFS_FILE_RAW, "one", "1");
    const std::string hash = headersHash(headerOf(file, 1));
    const std::string volume = topVolume({ ffsFile(0x41, EFI_FV_FILETYPE_FREEFORM, "data") });
    // Up to the next file, so that it has no bytes behind its data
    const size_t cutHeader = cbfsFile(CBFS_FILE_RAW, "cut", "").size();
    const std::string filler(2 * CBFS_FILE_ALIGNMENT - cutHeader - (hash.size() - 1), 'x');
    const std::string cut = cbfsFile(CBFS_FILE_RAW, "cut", filler + hash.substr(0, hash.size() - 1));
    ItemInfo unsupported;
    unsupported.notVerified("CBFS headers hash", "the algorithm isn't supported");
    const struct {
        std::string image;
        std::string info;
    } cases[] = {
        { volume + hash, "" },                              // No files
        { volume + aligned(file) + hash.substr(0, 9), "" }, // The image ends in it
        { volume + aligned(file) + hash.substr(0, hash.size() - 1), "" },
        { volume + aligned(file) + aligned(cut) + "rest", "" }, // The file ends in it
        { volume + aligned(file) + headersHash("", 3), str(unsupported.toString()) },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const UByteArray image = toBytes(cases[i].image);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        CHECK_FALSE(hasMessage(parser, "CBFS headers"));
        const UINT32 place = (UINT32)image.indexOf(toBytes(CBFS_HEADERS_HASH_SIGNATURE));
        const UModelIndex holder = model.findByBase(place);
        CHECK(model.records(holder, RecordKinds::StoredHash).empty());
        CHECK(integrityOf(model, holder).empty());
        const std::string info = str(model.info(holder));
        CHECK((info.find("CBFS headers hash") == std::string::npos) == cases[i].info.empty());
        CHECK(info.find(cases[i].info) != std::string::npos);
    }
}

TEST_CASE("Only so many hashes over the headers are verified")
{
    const std::string file = cbfsFile(CBFS_FILE_RAW, "one", "1");
    std::string area = aligned(file);
    for (int i = 0; i <= MAX_VERIFIED_ITEMS; i++)
        area += headersHash(headerOf(file, 1));
    const UByteArray image = imageWithControllerFirmware(area);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(image).empty());
    const UModelIndex holder = model.findByBase((UINT32)image.indexOf(toBytes(CBFS_HEADERS_HASH_SIGNATURE)));
    CHECK(model.records(holder, RecordKinds::StoredHash).size() == MAX_VERIFIED_ITEMS);
    ItemInfo expected;
    expected.notVerified("CBFS headers hash", "the image has too many of them");
    CHECK(str(model.info(holder)).find("\n" + str(expected.lines())) != std::string::npos);
}

TEST_CASE("A hash over the headers that fits none of the first file systems isn't called invalid")
{
    const std::string file = cbfsFile(CBFS_FILE_RAW, "one", "1");
    const std::string other = headersHash("others");
    const struct {
        int systems;
        std::string hash;
        bool isVerified;
        size_t errors;
    } cases[] = {
        { MAX_VERIFIED_ITEMS, other, true, 1 },
        { MAX_VERIFIED_ITEMS + 1, other, false, 0 },
        { MAX_VERIFIED_ITEMS + 1, headersHash(headerOf(file, 1)), true, 0 },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string area;
        for (int system = 1; system < cases[i].systems; system++) {
            area += aligned(file);
            area.resize((size_t)system * 0x1000, 'x');
        }
        area += aligned(file) + cases[i].hash;
        const UByteArray image = imageWithControllerFirmware(area);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        REQUIRE(countItems(model, Types::CbfsFileSystem) == cases[i].systems);
        const UModelIndex holder = model.findByBase((UINT32)image.indexOf(toBytes(CBFS_HEADERS_HASH_SIGNATURE)));
        const std::string info = str(model.info(holder));
        ItemInfo unverified;
        unverified.notVerified("CBFS headers hash", "the image has too many file systems");
        CHECK((info.find(str(unverified.toString())) == std::string::npos) == cases[i].isVerified);
        CHECK((info.find(headersLine) != std::string::npos) == cases[i].isVerified);
        CHECK(messageCount(parser, "Hash of the CBFS headers is invalid") == cases[i].errors);
    }
}

TEST_CASE("Attributes of a CBFS file that don't fit end the list of them")
{
    const std::string position = attribute(CBFS_ATTRIBUTE_POSITION, number(0x1234));
    const std::string alignment = attribute(CBFS_ATTRIBUTE_ALIGNMENT, number(0x40));
    const struct {
        std::string attributes;
        bool alignmentShown;
        bool hashShown;
    } cases[] = {
        { position + alignment, true, false },
        { position + std::string(8, '\0') + alignment, false, false },                               // A size of 0
        { position + number(CBFS_ATTRIBUTE_ALIGNMENT) + number(0x10) + number(0x40), false, false }, // Too large
        { position + attribute(CBFS_ATTRIBUTE_HASH, number(CBFS_HASH_SHA256) + "cut"), false, true },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const UByteArray image = imageWithControllerFirmware(
            cbfsFile(CBFS_FILE_RAW, "config", std::string(0x40, 'D'), cases[i].attributes));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        const std::string info = str(model.info(firstItem(model, Types::CbfsFile)));
        CHECK(info.find("Fixed position: 1234h") != std::string::npos);
        CHECK((info.find("Alignment: 40h") != std::string::npos) == cases[i].alignmentShown);
        CHECK((info.find("Data hash: not verified") != std::string::npos) == cases[i].hashShown);
    }
}

TEST_CASE("Data in a CBFS file is searched for known items, unless it is packed")
{
    const std::string update = microcodeUpdate(0x3D0, 0x400);
    const std::string packed =
        attribute(CBFS_ATTRIBUTE_COMPRESSION, number(CBFS_COMPRESSION_ZSTD) + number(0x5000));
    const std::string files = aligned(cbfsFile(CBFS_FILE_MICROCODE, "microcode", update))
        + aligned(cbfsFile(CBFS_FILE_RAW, "packed", update, packed));
    const UByteArray image = imageWithControllerFirmware(files);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(image).empty());
    const UModelIndex index = firstItem(model, Types::CbfsFileSystem);
    REQUIRE(model.rowCount(index) == 2);
    REQUIRE(model.rowCount(model.index(0, 0, index)) == 1);
    CHECK(model.type(model.index(0, 0, model.index(0, 0, index))) == Types::IntelMicrocode);
    CHECK(model.rowCount(model.index(1, 0, index)) == 0);
}

static std::string oldStage(const UINT32 compression, const std::string & data)
{
    std::string header(sizeof(CBFS_OLD_STAGE_HEADER), '\0');
    put(header, offsetof(CBFS_OLD_STAGE_HEADER, Compression), compression, 4);
    put(header, offsetof(CBFS_OLD_STAGE_HEADER, EntryPoint), 0x100040, 8);
    put(header, offsetof(CBFS_OLD_STAGE_HEADER, LoadAddress), 0x100000, 8);
    put(header, offsetof(CBFS_OLD_STAGE_HEADER, DataSize), data.size(), 4);
    put(header, offsetof(CBFS_OLD_STAGE_HEADER, MemorySize), 0x3000, 4);
    return header + data;
}

static std::string segment(const UINT32 type, const UINT32 compression, const UINT32 offset, const UINT32 size)
{
    return number(type)
        + number(compression)
        + number(offset)
        + number(0)
        + number(0x800000)
        + number(size)
        + number(0x9000);
}

TEST_CASE("A packed CBFS file and the code of an old stage are unpacked and searched")
{
    // The attribute and the header of the stage give the compression
    const std::string stream = compressedFixedFile();
    const std::string packed =
        attribute(CBFS_ATTRIBUTE_COMPRESSION, number(CBFS_COMPRESSION_LZMA) + number(0x1004));
    const std::string files = aligned(cbfsFile(CBFS_FILE_FSP, "fspm.bin", stream, packed))
        + aligned(cbfsFile(CBFS_FILE_OLD_STAGE, "ramstage", oldStage(CBFS_COMPRESSION_LZMA, stream)))
        + aligned(cbfsFile(CBFS_FILE_OLD_STAGE, "cut", oldStage(CBFS_COMPRESSION_LZMA, stream) + "x"));
    const UByteArray image = imageWithControllerFirmware(files);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(image).empty());
    const UModelIndex index = firstItem(model, Types::CbfsFileSystem);
    REQUIRE(model.rowCount(index) == 3);
    for (int i = 0; i < 2; i++) {
        CAPTURE(i);
        const UModelIndex file = model.index(i, 0, index);
        CHECK(model.compressed(file));
        CHECK(model.body(file) == toBytes(stream));
        CHECK(firstItem(model, Types::Volume, file).isValid());
    }
    const UModelIndex stage = model.index(1, 0, index);
    CHECK(model.headerSize(stage) == sizeof(CBFS_FILE_HEADER) + 16 + sizeof(CBFS_OLD_STAGE_HEADER));
    CHECK(str(model.info(stage))
              .find("File type: 10h\nCompression algorithm: LZMA\nLoad address: 00100000h\n"
                    "Entry point: 00100040h\nMemory size: 3000h (12288)")
          != std::string::npos);
    // Without its header the data aren't those of a stage
    const UModelIndex cut = model.index(2, 0, index);
    CHECK_FALSE(model.compressed(cut));
    CHECK(str(model.info(cut)).find("Load address") == std::string::npos);
}

TEST_CASE("A CBFS file packed with LZ4 is unpacked up to the size its attribute gives")
{
    const std::string update = microcodeUpdate(0x3D0, 0x400);
    const std::string frame = storedLz4Frame(update);
    // A size no stream of this length can have doesn't count for what may be unpacked
    const UINT32 sizes[] = { (UINT32)update.size(), 0xFFFFFFFF, (UINT32)update.size() - 1 };
    for (size_t i = 0; i < sizeof(sizes) / sizeof(sizes[0]); i++) {
        CAPTURE(i);
        const std::string packed =
            attribute(CBFS_ATTRIBUTE_COMPRESSION, number(CBFS_COMPRESSION_LZ4) + number(sizes[i]));
        const UByteArray image = imageWithControllerFirmware(
            aligned(cbfsFile(CBFS_FILE_MICROCODE, "microcode", frame, packed)) + std::string(0x8000, 'x'));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        const UModelIndex file = firstItem(model, Types::CbfsFile);
        const bool fits = i < 2;
        CHECK(model.compressed(file) == fits);
        CHECK(firstItem(model, Types::IntelMicrocode, file).isValid() == fits);
        CHECK(hasMessage(parser, "CBFS file can't be unpacked") == !fits);
    }
}

TEST_CASE("A CBFS file packed with Zstandard is unpacked up to the size its attribute gives")
{
    const std::string update = microcodeUpdate(0x3D0, 0x400);
    const std::string stream = zstdStream(update);
    std::string damaged = zstdStream(update, true);
    damaged[damaged.size() - 1] ^= 1; // In the checksum of the data
    const struct {
        std::string stream;
        UINT32 size;
        bool isUnpacked;
    } cases[] = {
        { stream, (UINT32)update.size(), true },
        { stream, 0xFFFFFFFF, true }, // The header of the stream gives less
        { stream, (UINT32)update.size() - 1, false },
        { damaged, (UINT32)update.size(), false },
        { "no stream", (UINT32)update.size(), false },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const std::string packed =
            attribute(CBFS_ATTRIBUTE_COMPRESSION, number(CBFS_COMPRESSION_ZSTD) + number(cases[i].size));
        const UByteArray image = imageWithControllerFirmware(
            aligned(cbfsFile(CBFS_FILE_MICROCODE, "microcode", cases[i].stream, packed))
            + std::string(0x8000, 'x'));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        const UModelIndex file = firstItem(model, Types::CbfsFile);
        CHECK(model.compressed(file) == cases[i].isUnpacked);
        CHECK(firstItem(model, Types::IntelMicrocode, file).isValid() == cases[i].isUnpacked);
        CHECK(hasMessage(parser, "CBFS file can't be unpacked") == !cases[i].isUnpacked);
        CHECK(str(model.info(file)).find("Zstandard") != std::string::npos);
    }
}

TEST_CASE("The checksum in the header of an LZ4 stream is verified, and a wrong one keeps nothing packed")
{
    static const char* const WARNING = "Checksum of the LZ4 header is invalid";
    const std::string update = microcodeUpdate(0x3D0, 0x400);
    const std::string right = storedLz4Frame(update);
    std::string wrong = right;
    wrong[LZ4_FRAME_CHECKSUM_OFFSET] = '\x83';
    const std::string cut = wrong.substr(0, LZ4_FRAME_CHECKSUM_OFFSET);
    std::string otherFlags = wrong;
    otherFlags[4] = '\x68'; // With the unpacked size behind them, so the checksum is elsewhere
    const struct {
        std::string stream;
        const char* line; // In the info, or none
        bool isWrong;
        bool isUnpacked;
    } cases[] = {
        { right, "\nLZ4 header checksum: 82h, valid", false, true },
        { wrong, "\nLZ4 header checksum: 83h, invalid, should be 82h", true, true },
        { cut, NULL, false, false },
        { otherFlags, NULL, false, false },
    };
    const std::string attributes =
        attribute(CBFS_ATTRIBUTE_COMPRESSION, number(CBFS_COMPRESSION_LZ4) + number((UINT32)update.size()));
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const UByteArray image = imageWithControllerFirmware(
            aligned(cbfsFile(CBFS_FILE_MICROCODE, "microcode", cases[i].stream, attributes))
            + std::string(0x8000, 'x'));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        const UModelIndex file = firstItem(model, Types::CbfsFile);
        const std::string info = str(model.info(file));
        CHECK((info.find("LZ4 header checksum") != std::string::npos) == (cases[i].line != NULL));
        if (cases[i].line)
            CHECK(info.find(cases[i].line) != std::string::npos);
        CHECK(hasMessage(parser, WARNING) == cases[i].isWrong);
        CHECK(model.compressed(file) == cases[i].isUnpacked);
    }
}

TEST_CASE("The segments of a payload are items, and packed ones are unpacked")
{
    const std::string stream = compressedFixedFile();
    const UINT32 listSize = 4 * sizeof(CBFS_PAYLOAD_SEGMENT);
    const UINT32 dataOffset = listSize + 8 + (UINT32)stream.size();
    const std::string list = segment(CBFS_SEGMENT_CODE, CBFS_COMPRESSION_LZMA, listSize + 8, (UINT32)stream.size())
        + segment(CBFS_SEGMENT_BSS, 0, 0, 0)
        + segment(CBFS_SEGMENT_DATA, CBFS_COMPRESSION_NONE, dataOffset, 4)
        + segment(CBFS_SEGMENT_ENTRY, 0, 0, 0);
    const std::string payload = list + std::string(8, 'p') + stream + "data" + "rest";
    const UByteArray image = imageWithControllerFirmware(aligned(cbfsFile(CBFS_FILE_PAYLOAD, "payload", payload)));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(image).empty());
    const UModelIndex file = firstItem(model, Types::CbfsFile);
    CHECK(str(model.info(file)).find("File type: 20h\nEntry point: 00800000h") != std::string::npos);
    REQUIRE(model.rowCount(file) == 4);
    CHECK(model.type(model.index(0, 0, file)) == Types::Padding);

    const UModelIndex code = model.index(1, 0, file);
    CHECK(model.name(code) == UString("CBFS payload segment"));
    CHECK(itemTypeToUString(Types::CbfsPayloadSegment) == UString("CBFS payload segment"));
    CHECK(itemSubtypeToUString(Types::CbfsPayloadSegment, model.subtype(code)) == UString("Code"));
    CHECK(str(model.info(code))
              .find("Segment type: 434F4445h\nCompression algorithm: LZMA\nLoad address: 00800000h\n"
                    "Memory size: 9000h (36864)")
          != std::string::npos);
    CHECK(firstItem(model, Types::Volume, code).isValid());

    const UModelIndex dataItem = model.index(2, 0, file);
    CHECK(itemSubtypeToUString(Types::CbfsPayloadSegment, model.subtype(dataItem)) == UString("Data"));
    const UINT8 unknown = Subtypes::UnknownCbfsPayloadSegment;
    CHECK(itemSubtypeToUString(Types::CbfsPayloadSegment, unknown) == UString("Unknown"));
    CHECK(model.body(dataItem) == toBytes("data"));
    CHECK(model.type(model.index(3, 0, file)) == Types::Padding);
}

TEST_CASE("A payload with a list of segments that doesn't fit its data stays whole")
{
    const UINT32 listSize = 2 * sizeof(CBFS_PAYLOAD_SEGMENT);
    const std::string entry = segment(CBFS_SEGMENT_ENTRY, 0, 0, 0);
    const std::string lists[] = {
        segment(CBFS_SEGMENT_CODE, 0, listSize - 1, 4) + entry,      // The data are in the list
        segment(CBFS_SEGMENT_CODE, 0, listSize, 0xFFFFFFFF) + entry, // More data than there is
        segment(CBFS_SEGMENT_CODE, 0, listSize, 4),                  // No entry point
    };
    for (size_t i = 0; i < sizeof(lists) / sizeof(lists[0]); i++) {
        CAPTURE(i);
        const std::string payload = lists[i] + "data";
        const UByteArray image =
            imageWithControllerFirmware(aligned(cbfsFile(CBFS_FILE_PAYLOAD, "payload", payload)));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        CHECK(countItems(model, Types::CbfsPayloadSegment) == 0);
        CHECK(model.body(firstItem(model, Types::CbfsFile)) == toBytes(payload));
    }
}

TEST_CASE("A CBFS file whose data can't be unpacked is an error, and one that unpacks to too much stays packed")
{
    const std::string packed =
        attribute(CBFS_ATTRIBUTE_COMPRESSION, number(CBFS_COMPRESSION_LZMA) + number(0x1004));
    std::string large = compressedFixedFile();
    put(large, 5, 100 << 20, 8); // Less than a stream may give
    const UByteArray files = toBytes(aligned(cbfsFile(CBFS_FILE_RAW, "damaged", std::string(0x40, '\x11'), packed))
                                     + aligned(cbfsFile(CBFS_FILE_RAW, "large", large, packed))
                                     + aligned(cbfsFile(CBFS_FILE_RAW, "large too", large, packed)));
    TreeModel model;
    ParserContext context(&model);
    context.reset(files);
    context.unpackingBudget = (100 << 20) - 1;
    const UModelIndex root = model.addItem(0, Types::Image, Subtypes::UefiImage, UString("Image"), UString(),
                                           UString(), UByteArray(), files, UByteArray());
    REQUIRE(parseCbfs(context, files, 0, root) == U_SUCCESS);
    const UModelIndex index = firstItem(model, Types::CbfsFileSystem);
    REQUIRE(model.rowCount(index) == 3);
    // One message for all that unpacks to too much
    const std::vector<Message> messages = context.getMessages();
    REQUIRE(messages.size() == 2);
    CHECK(str(messages[0].text).find("CBFS file can't be unpacked") != std::string::npos);
    CHECK(messages[0].index == model.index(0, 0, index));
    CHECK(str(messages[1].text).find("Packed data unpacks to too much") != std::string::npos);
    CHECK(messages[1].index == model.index(1, 0, index));
    for (int i = 0; i < 3; i++)
        CHECK_FALSE(model.compressed(model.index(i, 0, index)));
}

TEST_CASE("A SEC core in a CBFS file is that of an FSP, so the image needs no volume top file")
{
    const std::string secCore = ffsFile(0x21, EFI_FV_FILETYPE_SECURITY_CORE, teSection(0, 0, 0));
    const std::string volume = ffsVolume({ secCore }, 0x1000);
    const bool inFile[] = { true, false };
    for (size_t i = 0; i < 2; i++) {
        CAPTURE(i);
        TreeModel model;
        FfsParser parser(&model);
        const std::string data = inFile[i] ? cbfsFile(CBFS_FILE_FSP, "fspm.bin", volume) : volume;
        REQUIRE(parser.parse(imageWithControllerFirmware(data)) == U_SUCCESS);
        CHECK(countItems(model, Types::Volume) == 2);
        CHECK(hasMessage(parser, "Not a single Volume Top File is found") == !inFile[i]);
    }
}

TEST_CASE("Data with the signature of a CBFS file and fields that make no sense is none")
{
    const struct {
        size_t offset;
        std::string bytes;
    } cases[] = {
        { 4, "HIVX" },
        { 8, "\x7F" },                  // More data than there is
        { 16, number(0x18) },           // The attributes where the name is
        { 16, number(0x28) },           // The attributes where the data is
        { 20, number(0x18) },           // No room for a name
        { 20, number(0xFFFFFFF0) },     // Wraps around with the size of the data
        { 24, std::string(1, '\x01') }, // A name that isn't text
        { 24, std::string(16, 'A') },   // A name without an end
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string file = cbfsFile(CBFS_FILE_RAW, "config", std::string(0x20, 'D'));
        file.replace(cases[i].offset, cases[i].bytes.size(), cases[i].bytes);
        const UByteArray image = imageWithControllerFirmware(file);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        CHECK(countItems(model, Types::CbfsFileSystem) == 0);
    }
}

TEST_CASE("A CBFS ends behind its last file, with the blank bytes up to the next boundary")
{
    const std::string file = cbfsFile(CBFS_FILE_RAW, "config", "data");
    const struct {
        std::string data;
        UINT32 size;
        int count;
    } cases[] = {
        { file + "x", (UINT32)file.size(), 1 },
        { aligned(file), (UINT32)aligned(file).size(), 1 },
        { aligned(file, '\x5A'), (UINT32)file.size(), 1 },
        // The second file isn't at a boundary
        { aligned(file) + std::string(8, '\xFF') + file, (UINT32)aligned(file).size(), 2 },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const UByteArray image = imageWithControllerFirmware(cases[i].data);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        REQUIRE(countItems(model, Types::CbfsFileSystem) == cases[i].count);
        CHECK(model.fullSize(firstItem(model, Types::CbfsFileSystem)) == cases[i].size);
    }
}

static std::string masterHeader(const UINT32 architecture = CBFS_ARCHITECTURE_NOT_SET)
{
    return number(CBFS_MASTER_HEADER_SIGNATURE)
        + number(0x31313132)
        + number(0x800000)
        + number(4)
        + number(CBFS_FILE_ALIGNMENT)
        + number(0x100)
        + number(architecture)
        + number(0);
}

// A flash map and two areas with a file system each, the second right behind the first, whose file fills its area
static std::string adjoiningSystems(const std::string & second)
{
    static const UINT32 FIRST_START = 0x400;
    static const UINT32 SECOND_START = 0x800;
    const std::vector<FlashArea> areas = { { 0, FIRST_START, "FMAP" },
                                           { FIRST_START, SECOND_START - FIRST_START, "RW_LEGACY" },
                                           { SECOND_START, 0x800, "COREBOOT" } };
    const size_t headerSize = cbfsFile(CBFS_FILE_RAW, "one", "").size();
    const std::string data(SECOND_START - FIRST_START - headerSize, 'o');
    return padTo(padTo(flashMapOf(areas, 0x1000), FIRST_START, '\xFF') + cbfsFile(CBFS_FILE_RAW, "one", data),
                 SECOND_START, '\xFF')
        + padTo(second, 0x800, '\xFF');
}

TEST_CASE("A CBFS ends with its area, also when the next one starts with files too")
{
    const std::string second =
        aligned(cbfsFile(CBFS_FILE_RAW, "two", "2")) + cbfsFile(CBFS_FILE_RAW, "three", "3");
    const UByteArray image = toBytes(adjoiningSystems(second));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(image).empty());
    REQUIRE(countItems(model, Types::CbfsFileSystem) == 2);
    const UModelIndex one = firstItem(model, Types::CbfsFileSystem);
    const UModelIndex two = model.index(one.row() + 1, 0, model.parent(one));
    CHECK(str(model.text(one)) == "RW_LEGACY");
    CHECK(model.rowCount(one) == 1);
    CHECK(model.fullSize(one) == 0x400);
    CHECK(str(model.text(two)) == "COREBOOT");
    CHECK(model.base(two) == 0x800);
    CHECK(model.rowCount(two) == 2);
}

TEST_CASE("The blank bytes behind the last file of a CBFS end with its area")
{
    // An area that ends between two boundaries
    static const UINT32 START = 0x400;
    const std::vector<FlashArea> areas = { { 0, START, "FMAP" },
                                           { START, 0x50, "COREBOOT" },
                                           { 0x450, 0xBB0, "NEXT" } };
    const std::string file = cbfsFile(CBFS_FILE_RAW, "one", std::string(0x20, 'o'));
    REQUIRE(file.size() == 0x48);
    const UByteArray image =
        toBytes(padTo(padTo(flashMapOf(areas, 0x1000), START, '\xFF') + file, 0x1000, '\xFF'));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(image).empty());
    CHECK(model.fullSize(firstItem(model, Types::CbfsFileSystem)) == 0x50);
}

TEST_CASE("The hash over the headers of a CBFS leaves out those of the area behind it")
{
    const std::string second = aligned(cbfsFile(CBFS_FILE_RAW, "two", "2"));
    const std::string header = headerOf(cbfsFile(CBFS_FILE_RAW, "two", "2"), 1);
    const std::string first = adjoiningSystems(second);
    const std::string firstHeader = first.substr(0x400, cbfsFile(CBFS_FILE_RAW, "one", "").size());
    // It lies behind the file systems, so that nothing in them changes
    for (size_t i = 0; i < 2; i++) {
        CAPTURE(i);
        const std::string covered = i == 0 ? firstHeader : firstHeader + header;
        std::string bytes = first;
        bytes.replace(0xF00, HEADERS_HASH_SIZE, headersHash(covered));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(bytes)) == U_SUCCESS);
        CHECK(hasMessage(parser, "Hash of the CBFS headers is invalid") == (i == 1));
    }
}

TEST_CASE("A CBFS file is packed when its attribute, or else the header of its stage, says so")
{
    const std::string stream = lzmaStream(std::string(0x100, 'c'));
    const std::string none =
        attribute(CBFS_ATTRIBUTE_COMPRESSION, number(CBFS_COMPRESSION_NONE) + number((UINT32)stream.size()));
    const std::string packed =
        attribute(CBFS_ATTRIBUTE_COMPRESSION, number(CBFS_COMPRESSION_LZMA) + number(0x100));
    const std::string stages[] = { oldStage(CBFS_COMPRESSION_NONE, stream),
                                   oldStage(CBFS_COMPRESSION_LZMA, stream) };
    const struct {
        std::string file;
        bool isPacked;
    } cases[] = {
        { cbfsFile(CBFS_FILE_RAW, "file", stream), false },
        { cbfsFile(CBFS_FILE_RAW, "file", stream, none), false },
        { cbfsFile(CBFS_FILE_RAW, "file", stream, packed), true },
        { cbfsFile(CBFS_FILE_OLD_STAGE, "file", stages[0]), false },
        { cbfsFile(CBFS_FILE_OLD_STAGE, "file", stages[0], none), false },
        { cbfsFile(CBFS_FILE_OLD_STAGE, "file", stages[1]), true },
        { cbfsFile(CBFS_FILE_OLD_STAGE, "file", stages[1], none), true },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        CHECK(isPackedCbfsFile(toBytes(cases[i].file)) == cases[i].isPacked);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(cases[i].file)) == U_SUCCESS);
        CHECK(model.hasEmptyUncompressedData(firstItem(model, Types::CbfsFile)) == !cases[i].isPacked);
    }
}

TEST_CASE("The info of a master header has its fields")
{
    const std::string headers[] = { masterHeader(), masterHeader(0x10), "?" + masterHeader().substr(1),
                                    masterHeader().substr(0, sizeof(CBFS_MASTER_HEADER) - 1) };
    const std::string fields = "Version: 31313132h\nFlash size: 800000h (8388608)\nBoot block size: 4h (4)\n"
                               "Alignment: 40h (64)\nFiles offset: 100h\nArchitecture: ";
    const std::string expected[] = { fields + "not set", fields + "10h", "", "" };
    for (size_t i = 0; i < sizeof(headers) / sizeof(headers[0]); i++) {
        CAPTURE(i);
        const std::string file = cbfsFile(CBFS_FILE_MASTER_HEADER, "master header", headers[i]);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(imageWithControllerFirmware(file)) == U_SUCCESS);
        const std::string info = str(model.info(firstItem(model, Types::CbfsFile)));
        if (expected[i].empty())
            CHECK(info.find("Architecture") == std::string::npos);
        else
            CHECK(info.find(expected[i]) != std::string::npos);
    }
}

// A CBFS that ends with a boot block. The volume in it has two images, linked for another address. The block has a
// FIT at its start, and the address of the master header at its end
struct BootImage {
    std::string header;
    std::string volumeFile;
    std::string block;
    UINT32 masterHeaderAddress; // 0 for the right one
    BootImage() : masterHeaderAddress(0)
    {
        const std::string firstImage = ffsFile(0x61, EFI_FV_FILETYPE_FREEFORM, teSection(0x200000, 0x28, 0x10));
        const std::string secondImage = ffsFile(0x62, EFI_FV_FILETYPE_FREEFORM,
                                                teSection(0x200000 + (firstImage.size() + 7) / 8 * 8, 0x28, 0x10));
        header = aligned(cbfsFile(CBFS_FILE_MASTER_HEADER, "master", masterHeader()));
        volumeFile = aligned(cbfsFile(CBFS_FILE_FSP, "fsps.bin", ffsVolume({ firstImage, secondImage }, 0x1000)));
        const UINT32 fitAddress = (UINT32)(0x100000000ULL - blockSize);
        block = fitTable(std::vector<std::pair<UINT64, UINT8>>(1, std::make_pair(0, INTEL_FIT_TYPE_EMPTY)));
        block.resize(blockSize, '\x90');
        put(block, blockSize - INTEL_FIT_POINTER_OFFSET, fitAddress, 4);
        put(block, blockSize - 16, 0x00FFFDE9, 4); // Jumps to the start of the block
        put(block, blockSize - 15, (UINT16)(16 - 3 - blockSize), 2);
    }
    std::string fileSystem() const
    {
        // Makes the block end at a boundary, as real ones do
        const std::string padding = attribute(CBFS_ATTRIBUTE_PADDING, std::string(16, '\0'));
        std::string data = header + volumeFile + cbfsFile(CBFS_FILE_BOOT_BLOCK, "bootblock", block, padding);
        const UINT32 rightAddress = (UINT32)(0x100000000ULL - (data.size() - masterHeaderOffset));
        const UINT32 address = masterHeaderAddress != 0 ? masterHeaderAddress : rightAddress;
        put(data, data.size() - 4, address, 4);
        return data;
    }
    static const UINT32 blockSize = 0x100;
    static const UINT32 masterHeaderOffset = sizeof(CBFS_FILE_HEADER) + 16;
};

TEST_CASE("The boot block of a coreboot image that leads to the master header ends at 4 GB")
{
    const std::string volume = ffsVolume(std::vector<std::string>(), 0x1000);
    const UByteArray image = toBytes(volume + BootImage().fileSystem());
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(image).empty());
    const std::vector<ADDRESS_MAPPING_RECORD> mappings = mappingsOf(model, model.index(0, 0));
    REQUIRE(mappings.size() == 1);
    CHECK(mappings[0].addressDiff == 0x100000000ULL - image.size());

    const UModelIndex files = firstItem(model, Types::CbfsFileSystem);
    const UModelIndex block = model.index(model.rowCount(files) - 1, 0, files);
    REQUIRE(model.subtype(block) == CBFS_FILE_BOOT_BLOCK);
    CHECK(recoveryPathCount(model, block, RecoveryPathReasons::BootBlock) == 1);
    CHECK(str(model.info(block)).find("Reset vector: E9 0D FF 00 90 90 90 90\nMaster header address: FFFF")
          != std::string::npos);
    CHECK(countItems(model, Types::IntelFit) == 1);
    const std::vector<REFERENCE_RECORD> references = referencesOf(model, block);
    REQUIRE(references.size() == 3);
    const UINT8 purposes[] = { ReferencePurposes::ResetVector, ReferencePurposes::MasterHeader,
                               ReferencePurposes::FitPointer };
    for (size_t i = 0; i < 3; i++) {
        CAPTURE(i);
        ReferenceTarget target;
        CHECK(references[i].purpose == purposes[i]);
        REQUIRE(resolveReference(&model, block, references[i], target));
        if (purposes[i] == ReferencePurposes::MasterHeader)
            CHECK(target.item == model.index(0, 0, files));
        else
            CHECK(model.type(target.item) == Types::IntelFit);
    }

    // Coreboot copies the volume to memory, so its images may be linked for any address
    CHECK_FALSE(hasMessage(parser, "are linked for volume address"));
    const UModelIndex copied = firstItem(model, Types::Volume, files);
    CHECK(str(model.info(firstItem(model, Types::Section, copied))).find("but the image is at")
          != std::string::npos);
}

TEST_CASE("A boot block that leads to no master header or isn't at the end of the image gives no addresses")
{
    const std::string volume = ffsVolume(std::vector<std::string>(), 0x1000);
    BootImage elsewhere;
    BootImage outside;
    BootImage small;
    elsewhere.masterHeaderAddress = 0xFFFFFFE0;
    outside.masterHeaderAddress = 0xFF000000;
    small.block = small.block.substr(BootImage::blockSize - sizeof(X86_RESET_VECTOR_DATA) + 1);
    std::string otherType = BootImage().fileSystem();
    put(otherType, otherType.rfind("LARCHIVE") + offsetof(CBFS_FILE_HEADER, Type) + 3, CBFS_FILE_RAW, 1);
    // What is unpacked has no address
    const std::string files = cbfsFile(CBFS_FILE_RAW, "middle", BootImage().fileSystem());
    const std::string unpackedSize = number((UINT32)files.size());
    const std::string packed =
        cbfsFile(CBFS_FILE_RAW, "inner", storedLz4Frame(files),
                 attribute(CBFS_ATTRIBUTE_COMPRESSION, number(CBFS_COMPRESSION_LZ4) + unpackedSize));
    const struct {
        std::string data;
        bool hasInfo;
    } cases[] = {
        { volume + BootImage().fileSystem() + std::string(0x1000, '\xFF'), true },
        { BootImage().fileSystem() + std::string(0x40, 'x') + volume, true },
        { volume + elsewhere.fileSystem(), false },
        { volume + outside.fileSystem(), false },
        { volume + small.fileSystem(), false },
        { volume + otherType, false },
        { volume + packed, false },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(cases[i].data)) == U_SUCCESS);
        CHECK(mappingsOf(model, model.index(0, 0)).empty());
        const UModelIndex files = firstItem(model, Types::CbfsFileSystem);
        const UModelIndex block = model.index(model.rowCount(files) - 1, 0, files);
        const bool hasInfo = str(model.info(block)).find("Master header address") != std::string::npos;
        CHECK(hasInfo == cases[i].hasInfo);
    }
}

TEST_CASE("A CBFS stays with its file outside a volume, which the brute-force search finds")
{
    const std::string files = aligned(cbfsFile(CBFS_FILE_RAW, "config", "data"));
    const std::string file = ffsFile(0x41, EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, files));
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
    REQUIRE(countItems(normalModel, Types::CbfsFileSystem) == 1);
    // The item of the normal parse is marked for removal, and the one in the file follows it
    CHECK(countItems(model, Types::CbfsFileSystem) == 2);
    CHECK(countItems(model, Types::File) == countItems(normalModel, Types::File) + 1);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("Only the first hash of a CBFS file is verified")
{
    const std::string data = "data";
    const std::string other = hashAttribute("other");
    const UByteArray image =
        imageWithControllerFirmware(aligned(cbfsFile(CBFS_FILE_RAW, "two", data, hashAttribute(data) + other)));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex file = model.index(0, 0, firstItem(model, Types::CbfsFileSystem));
    const std::string info = str(model.info(file));
    CHECK(info.find("SHA256 data hash: valid") != std::string::npos);
    CHECK(info.find("Data hash: not verified, the file has another one") != std::string::npos);
    CHECK_FALSE(hasMessage(parser, "Hash of the CBFS file is invalid"));
    const std::vector<INTEGRITY_RECORD> records = integrityOf(model, file);
    REQUIRE(records.size() == 1);
    CHECK(records[0].result == IntegrityResults::Valid);
}

TEST_CASE("No more segments of a payload become items than an image may have")
{
    const UINT32 count = 60;
    const UINT32 listSize = (count + 1) * sizeof(CBFS_PAYLOAD_SEGMENT);
    std::string payload;
    for (UINT32 i = 0; i < count; i++)
        payload += segment(CBFS_SEGMENT_DATA, CBFS_COMPRESSION_NONE, listSize + 4 * i, 4);
    payload += segment(CBFS_SEGMENT_ENTRY, 0, 0, 0) + std::string(4 * count, 'd');
    const UByteArray bytes = imageWithControllerFirmware(aligned(cbfsFile(CBFS_FILE_PAYLOAD, "payload", payload)));
    const std::string image(bytes.constData(), (size_t)bytes.size());
    CHECK(itemsWithLimit(image, 20) <= 26);
    CHECK(itemsWithLimit(image, 1000) > 60);
}

TEST_SUITE_END();

}
