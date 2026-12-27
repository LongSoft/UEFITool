/* phoenix_hash_file_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of Phoenix's file with the hashes of protected ranges.
 */

#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../crypto/sha2.h"
#include "../../ffsparser.h"
#include "../../parserinvariants.h"
#include "../../records.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "../../utility.h"
#include "../uefi/uefi_file.h"
#include "../uefi/uefi_section.h"
#include "phoenix_hash_file.h"

namespace {

TEST_SUITE_BEGIN("phoenix_hash_file");

// A Phoenix flash map of areas given as (offset, size) in the flash image
static std::string phoenixFlashMap(const std::vector<std::pair<UINT32, UINT32>> & areas)
{
    std::string map = std::string("_FLASH_MAP") + std::string(6, '\0');
    put(map, 10, areas.size(), 2);
    for (size_t i = 0; i < areas.size(); i++) {
        std::string entry = std::string(16, 'G') + std::string(20, '\0');
        put(entry, 28, areas[i].second, 4);
        put(entry, 32, areas[i].first, 4);
        map += entry;
    }
    return map;
}

// The files of a volume that starts a flash image: a data file with 16 body bytes at 60h, a file holding the
// flash maps, and a Phoenix hash file of one entry for the data, at 60h or the offset given, of a SHA-256 or
// SHA-384 hash
static std::vector<std::string> phoenixFiles(const std::string & maps, const bool sha384Entry = false,
                                             const UINT32 dataOffset = 0x60)
{
    const std::string data(16, 'x');
    UINT8 hash[SHA384_HASH_SIZE];
    if (sha384Entry)
        sha384(data.data(), (unsigned long)data.size(), hash);
    else
        sha256(data.data(), (unsigned long)data.size(), hash);
    std::string table = std::string("$HASHTBL") + std::string(4, '\0');
    put(table, 8, 1, 4);
    const int hashSize = sha384Entry ? SHA384_HASH_SIZE : SHA256_HASH_SIZE;
    table += hashEntry(std::string(reinterpret_cast<const char*>(hash), hashSize), dataOffset, 0x10);
    std::vector<std::string> files;
    files.push_back(ffsFile(0x41, EFI_FV_FILETYPE_RAW, data));
    files.push_back(ffsFile(0x42, EFI_FV_FILETYPE_RAW, maps));
    files.push_back(
        ffsFileWithGuid(std::string(PHOENIX_HASH_FILE_GUID.constData(), 16), EFI_FV_FILETYPE_RAW, table));
    return files;
}

// FFh padding of 1000h, then a flash image of 10000h: a volume ending at 4 GB with the files above. The bytes
// given follow the flash image
static UByteArray phoenixImage(const std::string & maps, const std::string & after = std::string(),
                               const bool sha384Entry = false, const UINT32 dataOffset = 0x60)
{
    return toBytes(std::string(0x1000, '\xFF') + topVolume(phoenixFiles(maps, sha384Entry, dataOffset)) + after);
}

// A volume of a Phoenix hash file that states the size of its table as its own, so the last 18h bytes of the table
// lie after it. The table has an entry for the 10h bytes of the data file at 60h, and one holding the hash given
// for as many bytes at the offset given
static std::string phoenixShortFileVolume(const bool sha384Entries, const std::string & secondHash,
                                          const UINT32 secondOffset = 0x60)
{
    std::vector<std::pair<UINT32, UINT32>> areas(1, std::make_pair(0u, 0x10000u));
    std::vector<std::string> files = phoenixFiles(phoenixFlashMap(areas), sha384Entries);
    std::string & file = files[2];
    put(file, sizeof(EFI_FFS_FILE_HEADER) + 8, 2, 4);
    file += hashEntry(secondHash, secondOffset, 0x10);
    const UINT32 tableSize = (UINT32)(file.size() - sizeof(EFI_FFS_FILE_HEADER));
    put(file, 0x14, tableSize, 3);
    file[0x10] = 0;
    UINT8 sum = 0;
    for (size_t i = 0; i < 0x17; i++) {
        const int summedByte = i == 0x11 ? 0 : (UINT8)file[i];
        sum = (UINT8)(sum + summedByte);
    }
    file[0x10] = (char)(0x100 - sum);
    return ffsVolume(files, 0x10000);
}

TEST_CASE("Phoenix hash file ranges count from the flash image the flash map sizes")
{
    // A stray signature with no entries is no map
    std::vector<std::pair<UINT32, UINT32>> areas(1, std::make_pair(0u, 0x10000u));
    const UByteArray image =
        phoenixImage(phoenixFlashMap(areas) + std::string("_FLASH_MAP") + std::string(6, '\0'));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex hashFile = model.index(2, 0, firstItem(model, Types::Volume));
    const std::vector<INTEGRITY_RECORD> integrity = integrityOf(model, hashFile);
    REQUIRE(integrity.size() == 1);
    CHECK(integrity[0].offset == 0x1060);
    CHECK(integrity[0].result == IntegrityResults::Valid);
    CHECK_FALSE(hasMessage(parser, "Phoenix protected range"));
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("A Phoenix flash image ends with the last VTF of its container, whatever follows it")
{
    std::vector<std::pair<UINT32, UINT32>> areas(1, std::make_pair(0u, 0x10000u));
    const UByteArray image = phoenixImage(phoenixFlashMap(areas), std::string(0x1000, 'p'));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const std::vector<INTEGRITY_RECORD> integrity =
        integrityOf(model, model.index(2, 0, firstItem(model, Types::Volume)));
    REQUIRE(integrity.size() == 1);
    CHECK(integrity[0].offset == 0x1060);
    CHECK(integrity[0].result == IntegrityResults::Valid);
    CHECK_FALSE(hasMessage(parser, "Phoenix protected range"));
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("A Phoenix flash image whose start is cut off has its ranges counted from before the image")
{
    // The flash image of 12000h ends with the VTF at 11000h, so its first 1000h bytes are not in the image
    std::vector<std::pair<UINT32, UINT32>> areas(1, std::make_pair(0u, 0x12000u));
    const std::string after(0x2000, 'p');
    const UByteArray image = phoenixImage(phoenixFlashMap(areas), after, false, 0x2060);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const std::vector<INTEGRITY_RECORD> integrity =
        integrityOf(model, model.index(2, 0, firstItem(model, Types::Volume)));
    REQUIRE(integrity.size() == 1);
    CHECK(integrity[0].offset == 0x1060);
    CHECK(integrity[0].result == IntegrityResults::Valid);
    CHECK_FALSE(hasMessage(parser, "Phoenix protected range"));
    CHECK(ParserInvariants(&model).verify(image).empty());

    // A range in the part cut off has no bytes to check
    const UByteArray cutImage = phoenixImage(phoenixFlashMap(areas), after, false, 0x60);
    TreeModel cutModel;
    FfsParser cutParser(&cutModel);
    REQUIRE(cutParser.parse(cutImage) == U_SUCCESS);
    CHECK(integrityOf(cutModel, cutModel.index(2, 0, firstItem(cutModel, Types::Volume))).empty());
    CHECK(hasMessage(cutParser, "is outside of the opened image, its hash can't be verified"));
    CHECK_FALSE(hasMessage(cutParser, "hash mismatch"));
}

// A chip with a volume at 0, a smaller one with a Phoenix hash file, a copy of the first one, other data and a
// top volume. The flash map has the first two at its end, another entry of the size of the smaller one at the
// offset given, and one of a third size, which would lead to the copy. The only entry of the hash file has the
// hash of the data given
static const UINT32 LARGE_SIZE = 0x10000;
static const UINT32 SMALL_SIZE = 0x8000;
static const UINT32 CHIP_SIZE = 0x40000;
static const UINT32 MAP_OFFSET = 0x28000; // Of the first volume
static std::string firstVolume()
{
    return ffsVolume({ ffsFile(0x41, EFI_FV_FILETYPE_RAW, "covered") }, LARGE_SIZE);
}

static std::string reorderedImage(const std::string & hashed, const UINT32 offset, const UINT32 size,
                                  const UINT32 otherOffset = 0)
{
    const std::vector<std::pair<UINT32, UINT32>> areas = {
        std::make_pair(otherOffset, SMALL_SIZE),
        std::make_pair(MAP_OFFSET - SMALL_SIZE, 0x1000u),
        std::make_pair(MAP_OFFSET, LARGE_SIZE),
        std::make_pair(MAP_OFFSET + LARGE_SIZE, SMALL_SIZE),
    };
    std::string table = std::string("$HASHTBL") + std::string(4, '\0');
    put(table, 8, 1, 4);
    table += hashEntry(byteString(hashOf(TCG_HASH_ALGORITHM_ID_SHA256, toBytes(hashed))), offset, size);
    const std::string guid(PHOENIX_HASH_FILE_GUID.constData(), PHOENIX_HASH_FILE_GUID.size());
    const std::vector<std::string> files = { ffsFile(0x42, EFI_FV_FILETYPE_RAW, phoenixFlashMap(areas)),
                                             ffsFileWithGuid(guid, EFI_FV_FILETYPE_RAW, table) };
    const std::string top = topVolume(std::vector<std::string>());
    std::string image = firstVolume() + ffsVolume(files, SMALL_SIZE) + firstVolume();
    image.resize(CHIP_SIZE - top.size(), 'd');
    return image + top;
}

// Where the range of such an image was verified, and with which result
static std::pair<UINT32, UINT8> resultOf(const std::string & image, const std::string & message)
{
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(image)) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(toBytes(image)).empty());
    const std::vector<UModelIndex> volumes = outermostVolumes(&model);
    REQUIRE(volumes.size() == 4);
    const std::vector<INTEGRITY_RECORD> integrity = integrityOf(model, model.index(1, 0, volumes[1]));
    REQUIRE(integrity.size() == 1);
    const size_t wanted = message.empty() ? 0 : 1;
    CHECK(messageCount(parser, "Phoenix protected range") == wanted);
    if (!message.empty())
        CHECK(hasMessage(parser, message.c_str()));
    return std::make_pair(integrity[0].offset, integrity[0].result);
}

static std::pair<UINT32, UINT8> validAt(const UINT32 offset)
{
    return std::make_pair(offset, (UINT8)IntegrityResults::Valid);
}

static std::pair<UINT32, UINT8> invalidAt(const UINT32 offset)
{
    return std::make_pair(offset, (UINT8)IntegrityResults::Invalid);
}

TEST_CASE("Phoenix protected ranges are hashed up to a limit, and the rest isn't verified")
{
    const UINT32 rangeCount = 40;
    std::string table = std::string("$HASHTBL") + std::string(4, '\0');
    put(table, 8, rangeCount, 4);
    for (UINT32 i = 0; i < rangeCount; i++)
        table += hashEntry(std::string(SHA256_HASH_SIZE, '\x5A'), i, 0xF000);
    std::vector<std::string> files;
    files.push_back(
        ffsFileWithGuid(std::string(PHOENIX_HASH_FILE_GUID.constData(), 16), EFI_FV_FILETYPE_RAW, table));
    const UByteArray image = toBytes(topVolume(files));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(messageCount(parser, "Protected ranges are too much to hash, the rest isn't verified") == 1);
    const std::vector<INTEGRITY_RECORD> records =
        integrityOf(model, model.index(0, 0, firstItem(model, Types::Volume)));
    REQUIRE(records.size() == rangeCount);
    CHECK(records.front().result == IntegrityResults::Invalid);
    CHECK(records.back().result == IntegrityResults::NotVerified);
    CHECK(records.back().offset == rangeCount - 1);
    CHECK_FALSE(hasMessage(parser, str(usprintf("Phoenix protected range [%Xh:", rangeCount - 1))));
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("Phoenix hash file ranges count from the volume of the file where the flash has another order")
{
    CHECK(resultOf(reorderedImage(firstVolume(), MAP_OFFSET, LARGE_SIZE), "") == validAt(0));
}

TEST_CASE("A changed Phoenix protected range in a flash with another order is reported where it is")
{
    std::string image = reorderedImage(firstVolume(), MAP_OFFSET, LARGE_SIZE);
    image[LARGE_SIZE - 1] = 'x';
    CHECK(resultOf(image, "Phoenix protected range [0h:10000h] hash mismatch") == invalidAt(0));
}

TEST_CASE("Phoenix protected ranges stay where the flash map puts them unless one other place is clear")
{
    // A part of a volume, with the hash that is right at the place the other order gives
    const UINT32 partSize = 0x40;
    const std::string part = firstVolume().substr(0, partSize);
    CHECK(resultOf(reorderedImage(part, MAP_OFFSET, partSize), "Phoenix protected range [28000h:28040h]")
          == invalidAt(MAP_OFFSET));
    // The other entry of the map leads to the top volume, which has the size of the range too
    const UINT32 leadsToTop = MAP_OFFSET - 2 * LARGE_SIZE;
    CHECK(resultOf(reorderedImage(firstVolume(), MAP_OFFSET, LARGE_SIZE, leadsToTop),
                   "Phoenix protected range [28000h:38000h]")
          == invalidAt(MAP_OFFSET));
    // The range is a volume where the flash map puts it, and the other entry leads to the copy of the first one
    const UINT32 topOffset = CHIP_SIZE - LARGE_SIZE;
    const std::string top = topVolume(std::vector<std::string>());
    CHECK(resultOf(reorderedImage(top, topOffset, LARGE_SIZE, MAP_OFFSET), "") == validAt(topOffset));
}

TEST_CASE("Phoenix hash file entries hold SHA-384 hashes when only that layout puts their ranges in the image")
{
    std::vector<std::pair<UINT32, UINT32>> areas(1, std::make_pair(0u, 0x10000u));
    const UByteArray image = phoenixImage(phoenixFlashMap(areas), std::string(), true);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const std::vector<INTEGRITY_RECORD> integrity =
        integrityOf(model, model.index(2, 0, firstItem(model, Types::Volume)));
    REQUIRE(integrity.size() == 1);
    CHECK(integrity[0].offset == 0x1060);
    CHECK(integrity[0].algorithm == TCG_HASH_ALGORITHM_ID_SHA384);
    CHECK(integrity[0].result == IntegrityResults::Valid);
    CHECK_FALSE(hasMessage(parser, "Phoenix protected range"));
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("Zeros between the table of a Phoenix hash file with a short size and the free space belong to the file")
{
    const std::string volume = phoenixShortFileVolume(false, std::string(SHA256_HASH_SIZE, 'h'));
    const size_t tableEnd = volume.find_last_not_of('\xFF') + 1;
    const int tableSize = 12 + 2 * (SHA256_HASH_SIZE + 8);
    const std::string room(0x54, '\0');
    const std::string toTheEnd(volume.size() - tableEnd, '\0');
    const struct {
        std::string behind;
        int unused;
        bool isFreeSpace; // What follows the file
    } cases[] = {
        { room, 0x54, true },
        // Other data behind the zeros can be the next file, and zeros up to the end aren't free space here
        { room + "x", 0, false },
        { toTheEnd, 0, false },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string changed = volume;
        changed.replace(tableEnd, cases[i].behind.size(), cases[i].behind);
        const UByteArray image = toBytes(changed);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        const UModelIndex parent = firstItem(model, Types::Volume);
        const UModelIndex hashFile = model.index(2, 0, parent);
        CHECK(model.body(hashFile).size() == tableSize + cases[i].unused);
        REQUIRE(model.rowCount(parent) == 4);
        CHECK((model.type(model.index(3, 0, parent)) == Types::FreeSpace) == cases[i].isFreeSpace);
        CHECK(hasMessage(parser, "File header parsing failed") == !cases[i].isFreeSpace);
        CHECK(hasMessage(parser, "but its header states only the size of its table, 5Ch"));
    }
}

TEST_CASE("A Phoenix hash file that states the size of its table as its own holds the whole table")
{
    for (int sha384Entries = 0; sha384Entries < 2; sha384Entries++) {
        CAPTURE(sha384Entries);
        // The second entry holds the hash of 10h bytes of FFh, which its range isn't
        const std::string empty(0x10, '\xFF');
        UINT8 hash[SHA384_HASH_SIZE];
        if (sha384Entries)
            sha384(empty.data(), (unsigned long)empty.size(), hash);
        else
            sha256(empty.data(), (unsigned long)empty.size(), hash);
        const size_t hashSize = sha384Entries ? SHA384_HASH_SIZE : SHA256_HASH_SIZE;
        const std::string emptyHash(reinterpret_cast<const char*>(hash), hashSize);
        const UINT32 tableSize = (UINT32)(12 + 2 * (hashSize + 8));

        const UByteArray image = toBytes(phoenixShortFileVolume(sha384Entries != 0, emptyHash, 0x50));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        const UModelIndex volume = firstItem(model, Types::Volume);
        const UModelIndex hashFile = model.index(2, 0, volume);
        CHECK(model.body(hashFile).size() == (int)tableSize);
        CHECK(hasMessage(parser,
                         str(usprintf("Phoenix protected ranges hash file has %Xh bytes, but its header "
                                      "states only the size of its table, %Xh",
                                      tableSize + 0x18, tableSize))
                             .c_str()));
        CHECK_FALSE(hasMessage(parser, "File header parsing failed"));
        CHECK_FALSE(hasMessage(parser, "Unknown or corrupted Phoenix"));
        REQUIRE(model.rowCount(volume) == 4);
        CHECK(model.type(model.index(3, 0, volume)) == Types::FreeSpace);

        const std::vector<INTEGRITY_RECORD> integrity = integrityOf(model, hashFile);
        REQUIRE(integrity.size() == 2);
        CHECK(integrity[0].result == IntegrityResults::Valid);
        CHECK(integrity[1].result == IntegrityResults::Invalid);
        std::string first = "SHA-256 at 24h over 60h+10h: right\n";
        std::string second = "SHA-256 at 4Ch over 50h+10h: wrong\n";
        if (sha384Entries) {
            first = "SHA-384 at 24h over 60h+10h: right\n";
            second = "SHA-384 at 5Ch over 50h+10h: wrong\n";
        }
        CHECK(storedHashes(model, hashFile, image) == first + second);
        CHECK(hasMessage(parser,
                         "Phoenix protected range [50h:60h] isn't empty, but its hash is the one of an "
                         "empty range"));
        CHECK_FALSE(hasMessage(parser, "hash mismatch"));
        CHECK(ParserInvariants(&model).verify(image).empty());

        // Any other hash is a mismatch
        TreeModel otherModel;
        FfsParser otherParser(&otherModel);
        REQUIRE(otherParser.parse(toBytes(phoenixShortFileVolume(sha384Entries != 0, std::string(hashSize, 'h'))))
                == U_SUCCESS);
        CHECK(hasMessage(otherParser, "Phoenix protected range [60h:70h] hash mismatch"));
        CHECK_FALSE(hasMessage(otherParser, "empty range"));

        // The entry before this one proves the range, so it counts for nothing
        TreeModel twiceModel;
        FfsParser twiceParser(&twiceModel);
        const UByteArray twiceImage = toBytes(phoenixShortFileVolume(sha384Entries != 0, emptyHash));
        REQUIRE(twiceParser.parse(twiceImage) == U_SUCCESS);
        CHECK_FALSE(hasMessage(twiceParser, "Phoenix protected range ["));
        const UModelIndex twiceVolume = firstItem(twiceModel, Types::Volume);
        const std::vector<INTEGRITY_RECORD> once = integrityOf(twiceModel, twiceModel.index(2, 0, twiceVolume));
        REQUIRE(once.size() == 1);
        CHECK(once[0].result == IntegrityResults::Valid);
        CHECK(storedHashes(twiceModel, twiceModel.index(2, 0, twiceVolume), twiceImage) == first);
        CHECK(twiceModel.coverageResult(twiceVolume) == IntegrityResults::Valid);
    }
}

TEST_CASE("Phoenix hash file entries whose ranges fit no layout are checked in none")
{
    std::string table = std::string("$HASHTBL") + std::string(4, '\0');
    put(table, 8, 1, 4);
    table += hashEntry(std::string(SHA256_HASH_SIZE, 'h'), 0x7FFFFFF0, 0x10);
    std::vector<std::string> files;
    files.push_back(
        ffsFileWithGuid(std::string(PHOENIX_HASH_FILE_GUID.constData(), 16), EFI_FV_FILETYPE_RAW, table));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(topVolume(files))) == U_SUCCESS);
    CHECK(hasMessage(parser,
                     "Phoenix protected ranges hash file entries fit neither the SHA-256 nor the SHA-384 layout, "
                     "no hash is checked"));
    CHECK(integrityOf(model, model.index(0, 0, firstItem(model, Types::Volume))).empty());
    CHECK_FALSE(hasMessage(parser, "hash mismatch"));

    // A table whose count runs past the end of the file holds no whole layout
    put(table, 8, 3, 4);
    files[0] = ffsFileWithGuid(std::string(PHOENIX_HASH_FILE_GUID.constData(), 16), EFI_FV_FILETYPE_RAW, table);
    TreeModel longModel;
    FfsParser longParser(&longModel);
    REQUIRE(longParser.parse(toBytes(topVolume(files))) == U_SUCCESS);
    CHECK(hasMessage(longParser, "Unknown or corrupted Phoenix protected ranges hash file"));
}

TEST_CASE("Phoenix hash file ranges count from the first volume if the flash maps disagree on the size")
{
    std::vector<std::pair<UINT32, UINT32>> whole(1, std::make_pair(0u, 0x10000u));
    std::vector<std::pair<UINT32, UINT32>> half(1, std::make_pair(0u, 0x8000u));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(phoenixImage(phoenixFlashMap(whole) + phoenixFlashMap(half))) == U_SUCCESS);
    const std::vector<INTEGRITY_RECORD> integrity =
        integrityOf(model, model.index(2, 0, firstItem(model, Types::Volume)));
    REQUIRE(integrity.size() == 1);
    CHECK(integrity[0].offset == 0x1060);
    CHECK(integrity[0].result == IntegrityResults::Valid);
    CHECK_FALSE(hasMessage(parser, "Phoenix protected range"));
}

TEST_CASE("Phoenix hash file ranges count from the first volume without a flash map")
{
    const UByteArray image = phoenixImage("no map");
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const std::vector<INTEGRITY_RECORD> integrity =
        integrityOf(model, model.index(2, 0, firstItem(model, Types::Volume)));
    REQUIRE(integrity.size() == 1);
    CHECK(integrity[0].offset == 0x1060);
    CHECK(integrity[0].result == IntegrityResults::Valid);
    CHECK_FALSE(hasMessage(parser, "Phoenix protected range"));
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("Phoenix hash file ranges count from the first volume in a raw file if no flash map gives the size")
{
    std::vector<std::pair<UINT32, UINT32>> whole(1, std::make_pair(0u, 0x10000u));
    std::vector<std::pair<UINT32, UINT32>> half(1, std::make_pair(0u, 0x8000u));
    const std::string maps[] = { std::string("no map"), phoenixFlashMap(whole) + phoenixFlashMap(half) };
    for (size_t i = 0; i < sizeof(maps) / sizeof(maps[0]); i++) {
        CAPTURE(i);
        const std::string flash = topVolume(phoenixFiles(maps[i]));
        const std::vector<std::string> files(1, ffsFile(0x44, EFI_FV_FILETYPE_RAW, flash));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(ffsVolume(files, 0x20000))) == U_SUCCESS);
        const UModelIndex rawFile = model.index(0, 0, firstItem(model, Types::Volume));
        const UModelIndex volume = model.index(0, 0, rawFile);
        REQUIRE(model.type(volume) == Types::Volume);
        const std::vector<INTEGRITY_RECORD> integrity = integrityOf(model, model.index(2, 0, volume));
        REQUIRE(integrity.size() == 1);
        CHECK(integrity[0].offset == model.base(volume) + 0x60);
        CHECK(integrity[0].result == IntegrityResults::Valid);
        CHECK_FALSE(hasMessage(parser, "Phoenix protected range"));
    }
}

TEST_CASE("Phoenix hash file ranges are checked without a volume top file, or with one in compressed data only")
{
    const std::vector<std::pair<UINT32, UINT32>> areas(1, std::make_pair(0u, 0x10000u));
    const std::string compressed =
        zlibSection(ffsSection(EFI_SECTION_FIRMWARE_VOLUME_IMAGE, topVolume(std::vector<std::string>())));
    REQUIRE(!compressed.empty());
    for (int withVtf = 0; withVtf < 2; withVtf++) {
        CAPTURE(withVtf);
        std::vector<std::string> files = phoenixFiles(phoenixFlashMap(areas));
        if (withVtf)
            files.push_back(ffsFile(0x43, EFI_FV_FILETYPE_FREEFORM, compressed));
        const UByteArray image = toBytes(std::string(0x1000, '\xFF') + ffsVolume(files, 0x10000));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(hasMessage(parser, "The last VTF appears inside compressed item") == (withVtf != 0));
        const std::vector<INTEGRITY_RECORD> integrity =
            integrityOf(model, model.index(2, 0, firstItem(model, Types::Volume)));
        REQUIRE(integrity.size() == 1);
        CHECK(integrity[0].offset == 0x1060);
        CHECK(integrity[0].result == IntegrityResults::Valid);
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_SUITE_END();

}
