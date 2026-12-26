/* hp_hash_table_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Tests of HP's tables of flash hashes.
 */

#include <string>
#include <utility>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffsparser.h"
#include "../../parserinvariants.h"
#include "../../records.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "../../utility.h"
#include "../uefi/uefi_file.h"
#include "../uefi/uefi_section.h"
#include "hp_hash_table.h"

namespace {

TEST_SUITE_BEGIN("hp_hash_table");

static const std::string firstGuid("\xB7\x3F\xE4\x97\xB9\x2E\x41\x6E\x83\x26\x45\xAD\x0D\x27\x00\x91", 16);
static const std::string otherGuid("\xA8\x81\xD5\x67\x6C\xB0\x4E\xEE\x84\x35\x2E\x72\xD3\x3E\x45\xB5", 16);

static std::string tableEntry(const UINT32 address, const UINT32 size, const std::string & covered,
                              const std::string & guid)
{
    std::string entry(sizeof(HP_HASH_TABLE_ENTRY), '\0');
    put(entry, offsetof(HP_HASH_TABLE_ENTRY, Address), address, 4);
    put(entry, offsetof(HP_HASH_TABLE_ENTRY, Size), size, 4);
    entry.replace(offsetof(HP_HASH_TABLE_ENTRY, Hash), SHA512_HASH_SIZE,
                  byteString(hashOf(TCG_HASH_ALGORITHM_ID_SHA512, toBytes(covered))));
    entry.replace(offsetof(HP_HASH_TABLE_ENTRY, Guid), guid.size(), guid);
    entry[offsetof(HP_HASH_TABLE_ENTRY, Used)] = HP_HASH_TABLE_ENTRY_USED;
    return entry;
}

static std::string hashTable(const std::string & entries)
{
    return std::string("\0\0\0\0\4\0\0\0\0\0\0\0", sizeof(HP_HASH_TABLE_HEADER)) + entries;
}

static std::string entryInfo(const TreeModel & model, const int row)
{
    return str(model.info(model.index(row, 0, firstItem(model, Types::HpHashTable))));
}

// A volume, a page with the table in it, and the volume the machine starts from
static const UINT32 tableOffset = 0x1000;
static const UINT32 topOffset = 0x2000;
static std::string imageWith(const std::string & table, const std::string & volume)
{
    return volume + padTo(table, topOffset - tableOffset, '\0') + topVolume(std::vector<std::string>());
}

TEST_CASE("HP's flash hash table is verified in an image whose IBB loader alone has addresses")
{
    const std::string volume = ffsVolume({ ffsFile(0x11, EFI_FV_FILETYPE_FREEFORM, "covered") }, 0x1000);
    const std::string table = hashTable(tableEntry(0x1000, 0x1000, volume, firstGuid));
    const std::vector<std::vector<UINT16>> regions = { region(0, 0, 0), region(1, 1, 8) };
    const UByteArray image = toBytes(intelDescriptor(regions)
                                     + volume
                                     + padTo(table, 0x1000, '\0')
                                     + splitBootPartition(bootPartition({ "IBBL" }), 0));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(image).empty());
    REQUIRE(parser.getIndexesAddressDiffs().size() == 1);
    REQUIRE(countItems(model, Types::HpHashTable) == 1);
    CHECK(entryInfo(model, 0).find("Hash: valid") != std::string::npos);
    CHECK(integrityOf(model, firstItem(model, Types::HpHashTable)).size() == 1);
}

TEST_CASE("The hashes of HP's flash hash table are verified with the ranges at their addresses")
{
    const std::string volume = ffsVolume({ ffsFile(0x11, EFI_FV_FILETYPE_FREEFORM, "covered") }, tableOffset);
    const std::string top = topVolume(std::vector<std::string>());
    const UINT32 imageSize = topOffset + (UINT32)top.size();
    const UINT32 volumeAddress = topAddress(imageSize, 0);
    const std::string table =
        hashTable(tableEntry(topAddress(imageSize, topOffset), (UINT32)top.size(), top, firstGuid)
                  + tableEntry(volumeAddress, tableOffset, volume, otherGuid)
                  + tableEntry(volumeAddress, tableOffset, "other data", otherGuid)
                  + tableEntry(volumeAddress - 0x1000, tableOffset, volume, otherGuid)
                  + tableEntry(0, tableOffset, volume, otherGuid)
                  + tableEntry(0x800, 0x800, "other data", otherGuid)
                  + tableEntry(volumeAddress, 0, std::string(), otherGuid));
    const UByteArray image = toBytes(imageWith(table, volume));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(image).empty());

    REQUIRE(countItems(model, Types::HpHashTable) == 1);
    const UModelIndex item = firstItem(model, Types::HpHashTable);
    CHECK(model.name(item) == UString("HP flash hash table"));
    CHECK(itemTypeToUString(Types::HpHashTable) == UString("HP flash hash table"));
    CHECK(model.base(item) == tableOffset);
    CHECK(model.fullSize(item) == table.size());
    CHECK(str(model.info(item)).find("Range count: 7") != std::string::npos);
    REQUIRE(model.rowCount(item) == 7);
    const UModelIndex entry = model.index(0, 0, item);
    CHECK(model.name(entry) == UString("Flash range"));
    CHECK(model.text(entry) == UString("B73FE497-B92E-416E-8326-45AD0D270091"));
    CHECK(itemTypeToUString(Types::HpHashTableEntry) == UString("HP flash hash table entry"));
    CHECK(entryInfo(model, 1).find(str(usprintf("Range address: %08Xh\nRange size: 1000h (4096)\n"
                                                "Range GUID: A881D567-6CB0-4EEE-8435-2E72D33E45B5\n",
                                                volumeAddress)))
          != std::string::npos);
    CHECK(entryInfo(model, 4).find("Range flash offset: 00000000h\n") != std::string::npos);
    const char* const results[] = { "Hash: valid",
                                    "Hash: valid",
                                    "Hash: invalid",
                                    "Hash: not verified, the image doesn't hold the range",
                                    "Hash: valid",
                                    "Hash: not verified",
                                    "Hash: not verified, the image doesn't hold the range" };
    for (int i = 0; i < 7; i++) {
        CAPTURE(i);
        CHECK(entryInfo(model, i).find(results[i]) != std::string::npos);
    }
    CHECK(entryInfo(model, 5).find("the image may not start where the flash does") != std::string::npos);
    CHECK(messageCount(parser, "HP flash hash table has an invalid hash of the range at 0h") == 1);
    CHECK(messageCount(parser, "HP flash hash table has an invalid hash") == 1);
    const std::string hash = str(hexBytes(byteString(hashOf(TCG_HASH_ALGORITHM_ID_SHA512, toBytes(volume)))));
    CHECK(str(parser.getSecurityInfo()).find(hash.substr(0, 64)) != std::string::npos);

    const std::vector<INTEGRITY_RECORD> records = integrityOf(model, item, IntegrityMechanisms::HpHashTable);
    const std::vector<std::pair<UINT32, UINT8>> expected = { { topOffset, IntegrityResults::Valid },
                                                             { 0, IntegrityResults::Valid },
                                                             { 0, IntegrityResults::Invalid },
                                                             { 0, IntegrityResults::Valid } };
    REQUIRE(records.size() == expected.size());
    for (size_t i = 0; i < records.size(); i++) {
        CAPTURE(i);
        CHECK(records[i].offset == expected[i].first);
        CHECK(records[i].result == expected[i].second);
        CHECK(records[i].group == records[0].group + i);
    }
    CHECK(records[0].size == top.size());
}

static const UINT32 movedSize = 0x1000;
static const UINT32 insideTop = 0x2000; // Of the top volume, where no volume begins
static std::string volumeOf(const std::string & data, const UINT32 size)
{
    return ffsVolume({ ffsFile(0x11, EFI_FV_FILETYPE_FREEFORM, data) }, size);
}

TEST_CASE("A range of HP's flash hash table is the only volume of its size when none begins at its address")
{
    const std::string moved = volumeOf("covered", movedSize);
    const std::string other = volumeOf("other", 2 * movedSize);
    const std::string top = topVolume(std::vector<std::string>());
    const UINT32 topStart = 4 * movedSize;
    const UINT32 imageSize = topStart + (UINT32)top.size();
    const UINT32 statedOffset = topStart + insideTop;
    const UINT32 statedAddress = topAddress(imageSize, statedOffset);
    const std::string table =
        hashTable(tableEntry(statedAddress, movedSize, moved, firstGuid)
                  + tableEntry(statedAddress, movedSize, "before a change", otherGuid)
                  + tableEntry(topAddress(imageSize, 0), 2 * movedSize, other, otherGuid)
                  + tableEntry(statedAddress, movedSize / 2, moved.substr(0, movedSize / 2), otherGuid)
                  + tableEntry(statedOffset, movedSize, moved, otherGuid)
                  + tableEntry(statedOffset, movedSize, "before a change", otherGuid)
                  + tableEntry(statedAddress, movedSize, moved, std::string(16, 'g')));
    const UByteArray image = toBytes(moved + other + padTo(table, movedSize, '\0') + top);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(image).empty());
    const struct {
        const char* hash;
        bool isMoved;
    } expected[] = { { "Hash: valid", true },    { "Hash: invalid", true }, { "Hash: invalid", false },
                     { "Hash: invalid", false }, { "Hash: valid", true },   { "Hash: not verified", false },
                     { "Hash: invalid", false } };
    for (int row = 0; row < 7; row++) {
        CAPTURE(row);
        const std::string info = entryInfo(model, row);
        CHECK(info.find(expected[row].hash) != std::string::npos);
        const bool isMoved = info.find("\nRange found at base: 0h") != std::string::npos;
        CHECK(isMoved == expected[row].isMoved);
    }
    CHECK(messageCount(parser, "HP flash hash table has an invalid hash of the range at 0h") == 2);
    CHECK(messageCount(parser, "HP flash hash table has an invalid hash of the range at 6000h") == 2);

    const std::vector<INTEGRITY_RECORD> records =
        integrityOf(model, firstItem(model, Types::HpHashTable), IntegrityMechanisms::HpHashTable);
    const std::vector<UINT32> offsets = { 0, 0, 0, statedOffset, 0, statedOffset };
    REQUIRE(records.size() == offsets.size());
    for (size_t i = 0; i < records.size(); i++) {
        CAPTURE(i);
        CHECK(records[i].offset == offsets[i]);
    }
}

TEST_CASE("A range of HP's flash hash table stays at its address when several volumes have its size")
{
    const std::string intact = volumeOf("covered", movedSize);
    const std::string changed = volumeOf("changed", movedSize);
    const std::string top = topVolume(std::vector<std::string>());
    const UINT32 topStart = 3 * movedSize;
    const UINT32 imageSize = topStart + (UINT32)top.size();
    const std::string table =
        hashTable(tableEntry(topAddress(imageSize, topStart + insideTop), movedSize, intact, firstGuid)
                  + tableEntry(topAddress(imageSize, movedSize), movedSize, intact, otherGuid));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(intact + changed + padTo(table, movedSize, '\0') + top)) == U_SUCCESS);
    CHECK(messageCount(parser, "HP flash hash table has an invalid hash of the range at 5000h") == 1);
    CHECK(messageCount(parser, "HP flash hash table has an invalid hash of the range at 1000h") == 1);
    CHECK(entryInfo(model, 0).find("Range found") == std::string::npos);
}

TEST_CASE("A flash offset in HP's flash hash table is certain in an AMD image")
{
    std::string image = amdImageWithCompressedBios(0x9BFFFE0, false);
    const std::string covered = image.substr(0x20000, 0x1000);
    const std::string table =
        hashTable(tableEntry(0x20000, 0x1000, covered, firstGuid)
                  + tableEntry(0x20000, 0x1000, "other data", otherGuid)
                  + tableEntry(topAddress(image.size(), 0x20000), 0x1000, covered, otherGuid));
    image.replace(0x30000, table.size(), table);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(image)) == U_SUCCESS);
    REQUIRE(countItems(model, Types::HpHashTableEntry) == 3);
    CHECK(entryInfo(model, 0).find("Hash: valid") != std::string::npos);
    CHECK(entryInfo(model, 1).find("Hash: invalid") != std::string::npos);
    CHECK(entryInfo(model, 2).find("Hash: valid") != std::string::npos);
    CHECK(messageCount(parser, "HP flash hash table has an invalid hash of the range at 20000h") == 1);
}

TEST_CASE("The ranges of HP's flash hash table aren't verified where their place isn't known")
{
    const std::string volume = ffsVolume({ ffsFile(0x11, EFI_FV_FILETYPE_FREEFORM, "covered") }, tableOffset);
    const std::string table = hashTable(tableEntry(0xFFFFE000, tableOffset, volume, firstGuid));
    const std::string packed =
        ffsFile(0x22, EFI_FV_FILETYPE_FREEFORM, zlibSection(ffsSection(EFI_SECTION_RAW, table)));
    const struct {
        std::string image;
        std::string info;
    } cases[] = {
        // No volume top file tells where the image lies
        { volume + padTo(table, 0x1000, '\0'), "Hash: not verified, the image doesn't hold the range" },
        { topVolume({ packed }), "Range GUID: B73FE497-B92E-416E-8326-45AD0D270091" },
    };
    for (size_t i = 0; i < 2; i++) {
        CAPTURE(i);
        const UByteArray image = toBytes(cases[i].image);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        REQUIRE(countItems(model, Types::HpHashTable) == 1);
        const std::string info = entryInfo(model, 0);
        CHECK(info.find(cases[i].info) != std::string::npos);
        CHECK((info.find("Hash: ") != std::string::npos) == (i == 0));
        CHECK(messageCount(parser, "HP flash hash table") == 0);
        CHECK(integrityOf(model, firstItem(model, Types::HpHashTable)).empty());
    }
}

TEST_CASE("HP's flash hash table needs its header and the GUID of its first range")
{
    const std::string entry = tableEntry(0, 0x1000, "other data", firstGuid);
    std::string unused = entry;
    unused[offsetof(HP_HASH_TABLE_ENTRY, Used)] = 0;
    std::string version = hashTable(entry);
    version[4] = 5;
    std::string reserved = hashTable(entry);
    reserved[0] = 1;
    std::string reserved2 = hashTable(entry);
    reserved2[8] = 1;
    const std::string otherFirst = hashTable(tableEntry(0, 0x1000, "other data", firstGuid.substr(0, 15) + "x"));
    std::string many;
    for (int i = 0; i < 20; i++)
        many += entry;
    const struct {
        std::string table;
        int count;
    } cases[] = {
        { hashTable(entry + entry + unused + entry), 2 },
        { hashTable(many.substr(0, 0x1000 - sizeof(HP_HASH_TABLE_HEADER))), HP_HASH_TABLE_MAX_ENTRIES },
        { hashTable(unused + entry), 0 },
        { version, 0 },
        { reserved, 0 },
        { reserved2, 0 },
        { otherFirst, 0 },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const UByteArray image = toBytes(imageWith(cases[i].table, std::string(tableOffset, '\x3C')));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        CHECK(countItems(model, Types::HpHashTableEntry) == cases[i].count);
        const bool isFound = countItems(model, Types::HpHashTable) == 1;
        CHECK(isFound == (cases[i].count > 0));
    }
}

TEST_SUITE_END();

}
