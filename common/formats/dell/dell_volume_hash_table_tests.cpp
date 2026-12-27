/* dell_volume_hash_table_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Tests of Dell's tables of volume hashes.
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
#include "../../utility.h"
#include "../uefi/uefi_file.h"
#include "../uefi/uefi_section.h"
#include "dell_volume_hash_table.h"

namespace {

TEST_SUITE_BEGIN("dell_volume_hash_table");

static std::string hashesOf(const std::string & volume)
{
    const UByteArray data = toBytes(volume);
    const UByteArray hashes = hashOf(TCG_HASH_ALGORITHM_ID_SHA1, data)
        + hashOf(TCG_HASH_ALGORITHM_ID_SHA256, data)
        + hashOf(TCG_HASH_ALGORITHM_ID_SHA384, data)
        + hashOf(TCG_HASH_ALGORITHM_ID_SHA512, data);
    return std::string(hashes.constData(), hashes.size());
}

// The volume the machine starts from, with the table in a raw file
static std::string topVolumeWith(const std::string & entries)
{
    const std::string table = "__MHTS__" + entries + std::string(0x100, '\xFF');
    return topVolume({ ffsFile(0x85, EFI_FV_FILETYPE_RAW, table) });
}

static std::string info(const TreeModel & model, const UModelIndex & table, const int row)
{
    return str(model.info(model.index(row, 0, table)));
}

TEST_CASE("The entries of Dell's volume hash table are matched with the volumes of the image")
{
    const std::string first = ffsVolume({ ffsFile(0x11, EFI_FV_FILETYPE_FREEFORM, "first") }, 0x1000);
    const std::string second = ffsVolume({ ffsFile(0x22, EFI_FV_FILETYPE_FREEFORM, "second") }, 0x2000);
    std::string damaged = hashesOf(first);
    damaged[offsetof(DELL_VOLUME_HASHES, Sha512)] ^= 1; // The other hashes are still those of the volume
    const std::string entries = hashesOf(second) + hashesOf(first) + damaged;
    // The second volume is there twice
    const UByteArray image = toBytes(first + second + second + topVolumeWith(entries));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(image).empty());

    REQUIRE(countItems(model, Types::DellVolumeHashTable) == 1);
    const UModelIndex table = firstItem(model, Types::DellVolumeHashTable);
    CHECK(model.name(table) == UString("Dell volume hash table"));
    CHECK(itemTypeToUString(Types::DellVolumeHashTable) == UString("Dell volume hash table"));
    CHECK(model.fullSize(table) == 8 + entries.size());
    CHECK(str(model.info(table)).find("Volume count: 3") != std::string::npos);
    REQUIRE(model.rowCount(table) == 3);
    const UModelIndex entry = model.index(0, 0, table);
    CHECK(model.name(entry) == UString("Volume hashes"));
    CHECK(itemTypeToUString(Types::DellVolumeHashTableEntry) == UString("Dell volume hash table entry"));
    CHECK(info(model, table, 0).find(" at 1000h\nVolume: ") != std::string::npos);
    CHECK(info(model, table, 0).find(" at 3000h\nHashes: valid") != std::string::npos);
    CHECK(info(model, table, 1).find(" at 0h\nHashes: valid") != std::string::npos);
    CHECK(info(model, table, 2).find("Hashes: not verified, no volume has them") != std::string::npos);
    // The text is the name of the volume, which the info gives too
    const std::string volume = str(model.text(entry));
    CHECK(volume == str(model.name(firstItem(model, Types::Volume))));
    CHECK(info(model, table, 0).find("Volume: " + volume + " at 1000h\n") != std::string::npos);
    CHECK(str(model.text(model.index(1, 0, table))) == volume);
    CHECK(model.text(model.index(2, 0, table)).isEmpty());
    CHECK(messageCount(parser, "Dell volume hash table has the hashes of a volume that isn't there") == 1);
    const std::string hash = str(hexBytes(hashesOf(first).substr(offsetof(DELL_VOLUME_HASHES, Sha256), 32)));
    CHECK(str(parser.getSecurityInfo()).find(hash.substr(0, 32)) != std::string::npos);

    const std::vector<INTEGRITY_RECORD> records = integrityOf(model, table, IntegrityMechanisms::DellVolumeHash);
    // The last entry fits no volume, and its record has no range
    const UINT32 offsets[] = { 0x1000, 0x3000, 0, 0 };
    const UINT32 sizes[] = { 0x2000, 0x2000, 0x1000, 0 };
    REQUIRE(records.size() == 4);
    for (size_t i = 0; i < 4; i++) {
        CAPTURE(i);
        CHECK(records[i].offset == offsets[i]);
        CHECK(records[i].size == sizes[i]);
        CHECK((records[i].result == IntegrityResults::Valid) == (i != 3));
    }
    CHECK(records[3].result == IntegrityResults::NotVerified);
    CHECK(records[0].group != records[1].group);

    // Each volume of an entry has all four hashes in it, and those of no volume are nowhere
    CHECK(storedHashes(model, entry, image)
          == "SHA-1 at 0h over 1000h+2000h: right\n"
             "SHA-256 at 14h over 1000h+2000h: right\n"
             "SHA-384 at 34h over 1000h+2000h: right\n"
             "SHA-512 at 64h over 1000h+2000h: right\n"
             "SHA-1 at 0h over 3000h+2000h: right\n"
             "SHA-256 at 14h over 3000h+2000h: right\n"
             "SHA-384 at 34h over 3000h+2000h: right\n"
             "SHA-512 at 64h over 3000h+2000h: right\n");
    CHECK(storedHashes(model, model.index(1, 0, table), image)
          == "SHA-1 at 0h over 0h+1000h: right\n"
             "SHA-256 at 14h over 0h+1000h: right\n"
             "SHA-384 at 34h over 0h+1000h: right\n"
             "SHA-512 at 64h over 0h+1000h: right\n");
    CHECK(storedHashes(model, model.index(2, 0, table), image).empty());
}

TEST_CASE("A Dell volume hash table ends at the first blank entry and has one entry at least")
{
    const std::string entry = hashesOf("volume");
    const std::string blank(sizeof(DELL_VOLUME_HASHES), '\xFF');
    std::string almostOther = entry;
    almostOther.replace(40, 9, "\x01" + std::string(7, '\0') + "\x01");
    std::string other = entry;
    other.replace(40, 10, "\x01" + std::string(8, '\0') + "\x01"); // No hash has so many equal bytes
    std::string nextTable = entry;
    nextTable.replace(40, 8, "__MHTS__"); // Or the signature of another table
    const std::string lastBytes = entry.substr(0, entry.size() - 4) + "__MH";
    const struct {
        std::string data;
        int count;
    } cases[] = {
        { "__MHTS__" + entry + entry + blank + entry, 2 },
        { "__MHTS__" + entry + entry.substr(1), 1 },
        { "__MHTS__" + blank + entry, 0 },
        { "__MHTS__" + entry.substr(1), 0 },
        { "__MHTX__" + entry, 0 },
        { "__MHTS__" + entry + almostOther, 2 },
        { "__MHTS__" + other, 0 },
        { "__MHTS__" + entry + other, 0 },
        { "__MHTS__" + entry + nextTable, 0 },
        { "__MHTS__" + entry + lastBytes + "TS__" + entry.substr(4), 0 },
        { "__MHTS__" + entry + lastBytes + entry, 3 },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const UByteArray image = toBytes(topVolume({ ffsFile(0x85, EFI_FV_FILETYPE_RAW, cases[i].data) }));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        const bool isFound = countItems(model, Types::DellVolumeHashTable) == 1;
        CHECK(isFound == (cases[i].count > 0));
        CHECK(countItems(model, Types::DellVolumeHashTableEntry) == cases[i].count);
    }
}

TEST_CASE("A packed Dell volume hash table is matched with the volumes of the flash, but not with packed ones")
{
    const std::string inFlash = ffsVolume({ ffsFile(0x11, EFI_FV_FILETYPE_FREEFORM, "in the flash") }, 0x1000);
    const std::string packed = ffsVolume({ ffsFile(0x22, EFI_FV_FILETYPE_FREEFORM, "packed") }, 0x1000);
    const std::string table = "__MHTS__" + hashesOf(packed) + hashesOf(inFlash);
    const std::string unpacked = ffsSection(EFI_SECTION_RAW, table)
        + std::string(3, '\0') // Sections start at multiples of four
        + ffsSection(EFI_SECTION_FIRMWARE_VOLUME_IMAGE, packed);
    const std::string file = ffsFile(0x33, EFI_FV_FILETYPE_FREEFORM, zlibSection(unpacked));
    const UByteArray image = toBytes(inFlash + topVolume({ file }));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(image).empty());
    REQUIRE(countItems(model, Types::Volume) == 3);
    const UModelIndex found = firstItem(model, Types::DellVolumeHashTable);
    REQUIRE(model.rowCount(found) == 2);
    CHECK(model.compressed(found));
    CHECK(info(model, found, 0).find("Hashes: not verified, no volume has them") != std::string::npos);
    CHECK(info(model, found, 1).find(" at 0h\nHashes: valid") != std::string::npos);
    const std::vector<INTEGRITY_RECORD> integrity = integrityOf(model, found);
    REQUIRE(integrity.size() == 2);
    CHECK(integrity[0].result == IntegrityResults::NotVerified);
    CHECK(integrity[0].size == 0);
    CHECK(integrity[1].mechanism == IntegrityMechanisms::DellVolumeHash);
    CHECK(integrity[1].result == IntegrityResults::Valid);
    CHECK(integrity[1].offset == 0);
    CHECK(integrity[1].size == inFlash.size());
    CHECK(model.coverage(model.index(0, 0, model.index(0, 0))) == ItemCoverage::Full);
    CHECK(str(parser.getSecurityInfo()).find("Dell volume hash table found\n") != std::string::npos);
}

TEST_CASE("A volume that the PSP of an AMD image unpacks isn't taken for one in the flash")
{
    const std::string packed = ffsVolume(std::vector<std::string>(
        1, ffsFile(0x51, EFI_FV_FILETYPE_RAW, std::string(0x1000, 'x'), FFS_ATTRIB_FIXED)));
    const std::string volume = ffsVolume({ ffsFile(0x85, EFI_FV_FILETYPE_RAW, "__MHTS__" + hashesOf(packed)) });
    std::string image = amdImageWithCompressedBios(0x9BFFFE0, false);
    image.replace(0x30000, volume.size(), volume);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(image)) == U_SUCCESS);
    REQUIRE(countItems(model, Types::Volume) == 2);
    const UModelIndex table = firstItem(model, Types::DellVolumeHashTable);
    REQUIRE(model.rowCount(table) == 1);
    CHECK(info(model, table, 0).find("Hashes: not verified, no volume has them") != std::string::npos);
    CHECK(hasUnplacedHash(model, table, IntegrityMechanisms::DellVolumeHash));
}

TEST_CASE("A Dell volume hash table stays with its file outside a volume, which the brute-force search finds")
{
    const std::string file = ffsFile(0x85, EFI_FV_FILETYPE_RAW, "__MHTS__" + hashesOf("volume"));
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
    REQUIRE(countItems(normalModel, Types::DellVolumeHashTable) == 1);
    // The item of the normal parse is marked for removal, and the one in the file follows it
    CHECK(countItems(model, Types::DellVolumeHashTable) == 2);
    CHECK(countItems(model, Types::File) == countItems(normalModel, Types::File) + 1);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_SUITE_END();

}
