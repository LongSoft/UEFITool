/* dell_hash_table_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the parser of Dell's hash tables.
 */

#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../crypto/sha2.h"
#include "../../ffsparser.h"
#include "../../parsercontext.h"
#include "../../parserinvariants.h"
#include "../../records.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "dell_hash_table.h"
#include "dell_signature.h"
#include "../intel/intel_fit.h"
#include "../uefi/uefi_file.h"

namespace {

TEST_SUITE_BEGIN("dell_hash_table");

// A record of Dell's hash table: a running page number, the offset in the flash and the number of pages, then the
// version of the ME for one of its ranges, how much of the last page is hashed, and the hash
static std::string dellHashRecord(const UINT32 page, const UINT32 offset, const std::string & range,
                                  const bool me = false, const UINT32 lastPageSize = 0x1000)
{
    const std::string hashed = range.substr(0, range.size() - 0x1000 + lastPageSize);
    std::string record(0x18, '\xFF');
    put(record, 0, page, 4);
    put(record, 4, offset, 4);
    put(record, 8, range.size() / 0x1000, 4);
    put(record, 20, 0U - (lastPageSize << 12), 4);
    if (me)
        record.replace(12, 8, std::string("\x0F\0\0\0\x29\0\x6E\x08", 8));
    UINT8 hash[SHA256_HASH_SIZE];
    sha256(hashed.data(), (unsigned long)hashed.size(), hash);
    return record + std::string(reinterpret_cast<const char*>(hash), sizeof(hash));
}

// An entry of Dell's page ECC table for a page with a single byte that isn't zero, which has one set bit: the
// XOR of the blocks of 20h bytes, a parity bit for each of them, and the sum of the 32-bit words
static std::string dellPageEcc(const size_t offset, const UINT8 value)
{
    std::string entry(0x34, '\0');
    entry[offset % 0x20] = (char)value;
    entry[0x20 + offset / 0x20 / 8] = (char)(1 << offset / 0x20 % 8);
    entry[0x30 + offset % 4] = (char)value;
    return entry;
}

TEST_CASE("The ranges of Dell's hash table are checked against the image")
{
    const std::string first = ffsVolume(
        std::vector<std::string>(1, ffsFile(0x41, EFI_FV_FILETYPE_RAW, std::string(0x100, 'a'))), 0x1000);
    const std::string last = topVolume(std::vector<std::string>(), 0, 0x1000);
    const std::string other(0x1000, 'x');
    // An image of 6000h bytes is the end of a 16 MB flash
    const UINT32 start = 0x1000000 - 0x6000;
    const std::string me = dellHashRecord(2, 0x1000, other, true);
    const struct {
        std::string records;
        const char* result;
        bool message;
    } cases[] = {
        { dellHashRecord(0, start, first) + dellHashRecord(1, 0xFFF000, last) + me, "valid", false },
        { dellHashRecord(0, start, other) + dellHashRecord(1, 0xFFF000, last) + me, "invalid", true },
        // The same range at its place in a smaller flash
        { dellHashRecord(0, start, first)
              + dellHashRecord(1, start + 0x1000, first)
              + dellHashRecord(2, 0xFFF000, last),
          "valid", false },
        // Nothing tells where the image lies in the flash
        { dellHashRecord(0, start, other) + dellHashRecord(1, 0xFFF000, other),
          "not verified, no range fits the image", false },
        { me, "not verified, no range fits the image", false },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const std::vector<std::pair<UINT32, std::string>> blocks(
            1, std::make_pair(0xFC0, dellHashTable(cases[i].records)));
        const UByteArray image = toBytes(first + dellVolume(blocks) + last);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        CHECK_FALSE(unknownVolumeData(parser));
        const UModelIndex table = firstItem(model, Types::DellHashTable);
        REQUIRE(table.isValid());
        CHECK(model.name(table) == UString("Dell hash table"));
        CHECK(model.type(model.parent(table)) == Types::Volume);
        CHECK(model.base(table) == 0x1FC0);
        CHECK(model.header(table).size() == 0x60);
        CHECK(model.fullSize(table) == 0x1040);
        const std::string info = str(model.info(table));
        CHECK(info.find("Version: 13\n") != std::string::npos);
        CHECK(info.find(str(usprintf("Range count: %u\n", (UINT32)(cases[i].records.size() / 0x38))))
              != std::string::npos);
        // Dell's key didn't make the signature of this table
        CHECK(info.find("Signature: invalid\n") != std::string::npos);
        CHECK(hasMessage(parser, "Signature of the Dell hash table is invalid"));
        const std::vector<INTEGRITY_RECORD> signature =
            integrityOf(model, table, IntegrityMechanisms::DellSignature);
        REQUIRE(signature.size() == 1);
        CHECK(signature[0].result == IntegrityResults::Invalid);
        CHECK(signature[0].offset == 0x1FC0 + DELL_SIGNATURE_SIZE);
        CHECK(signature[0].size == 0x1040 - DELL_SIGNATURE_SIZE);
        CHECK(model.coverage(table) == ItemCoverage::Full);
        CHECK(model.coverageResult(table) == IntegrityResults::Invalid);
        CHECK((info + "\n").find(std::string("BIOS ranges: ") + cases[i].result + "\n") != std::string::npos);
        CHECK(hasMessage(parser, "Dell hash table has an invalid hash") == cases[i].message);
        // The hash of the first range is the wrong one in the second case, and without a place none has a record
        const UINT8 firstResults[] = { IntegrityResults::Valid, IntegrityResults::Invalid, IntegrityResults::Valid,
                                       0, 0 };
        const std::vector<INTEGRITY_RECORD> ranges = integrityOf(model, table, IntegrityMechanisms::DellRanges);
        CHECK(ranges.empty() == (firstResults[i] == 0));
        for (size_t j = 0; j < ranges.size(); j++) {
            const UINT8 result = j == 0 ? firstResults[i] : (UINT8)IntegrityResults::Valid;
            CHECK(ranges[j].result == result);
        }

        // An item for each record, zeros up to the data that the header leads to, and that data
        const int count = (int)(cases[i].records.size() / 0x38);
        REQUIRE(model.rowCount(table) == count + 2);
        for (int j = 0; j < count; j++) {
            CAPTURE(j);
            const UModelIndex record = model.index(j, 0, table);
            CHECK(model.type(record) == Types::DellHashTableEntry);
            CHECK(str(model.name(record)) == "Flash range");
            CHECK(model.offset(record) == 0x60 + (UINT32)j * 0x38);
            CHECK(model.fullSize(record) == 0x38);
            CHECK(str(model.info(record)).find("Hash: ") != std::string::npos);
        }
        CHECK(model.type(model.index(count, 0, table)) == Types::Padding);
        const UModelIndex tableData = model.index(count + 1, 0, table);
        CHECK(str(model.name(tableData)) == "Dell page ECC table");
        CHECK(str(model.info(tableData)).find(str(usprintf("Page count: %d\nEntry size: 34h (52)", count)))
              != std::string::npos);
        CHECK(model.type(tableData) == Types::DellEccTable);
        CHECK(model.offset(tableData) == 0x610);
        CHECK(model.fullSize(tableData) == 0xA30);
        const std::string firstInfo = str(model.info(model.index(0, 0, table))) + "\n";
        const char* const results[] = { "valid", "invalid", "valid", "not verified, no range fits the image",
                                        "not verified, no range fits the image" };
        CHECK(firstInfo.find(std::string("Hash: ") + results[i] + "\n") != std::string::npos);
        const bool isMeRange = i == 4;
        CHECK((firstInfo.find("ME version: ") != std::string::npos) == isMeRange);
        if (!isMeRange)
            CHECK(firstInfo.find("Range offset: FFA000h\nRange size: 1000h (4096)\nSHA-256 hash: ")
                  != std::string::npos);
    }
}

TEST_CASE("Dell's page ECC table tells which pages of a range with a wrong hash differ")
{
    std::vector<std::vector<UINT16>> regions;
    regions.push_back(region(0, 0, 0));
    regions.push_back(region(1, 1, 8));
    const std::string first = ffsVolume(std::vector<std::string>(), 0x1000);
    const std::string last = topVolume(std::vector<std::string>(), 0, 0x1000);
    std::string pages(0x2000, '\0');
    pages[0x0021] = '\x01';
    pages[0x1FFF] = '\x80';
    const std::string entries = dellPageEcc(0x21, 0x01) + dellPageEcc(0xFFF, 0x80);
    const std::string bios = dellHashRecord(1, 0x6000, pages);
    const std::string me = dellHashRecord(1, 0x6000, std::string(0x1000, 'x'), true, 0x48);
    const struct {
        std::string record;
        std::string entries;
        size_t changed[2]; // Offsets of changed bytes of the pages, or 0
        const char* info;  // The end of the info
    } cases[] = {
        { bios, entries, { 0, 0 }, "\nHash: valid\n" },
        { bios, entries, { 0x1400, 0 }, "\nHash: invalid\nPages that differ: 1 of 2, first at 7000h\n" },
        { bios, entries, { 0x1400, 0x10 }, "\nHash: invalid\nPages that differ: 2 of 2, first at 6000h\n" },
        // A range of a single page
        { me, entries, { 0x47, 0 }, "\nHash: invalid, the image has other ME data\n" },
        // Entries that were made for other data than the hash
        { dellHashRecord(1, 0x6000, std::string(0x2000, 'x')),
          entries,
          { 0, 0 },
          "\nHash: invalid\nPages that differ: 0 of 2\n" },
        // The entry of the last page ends behind the table
        { dellHashRecord(0x31, 0x6000, pages), entries, { 0x1400, 0 }, "\nHash: invalid\n" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string table = dellHashTable(dellHashRecord(0, 0x1000, first) + cases[i].record);
        const size_t entriesOffset = 0x610 + 0x34;
        table.replace(entriesOffset, cases[i].entries.size(), cases[i].entries);
        std::string changed = pages;
        for (size_t j = 0; j < 2; j++) {
            if (cases[i].changed[j] != 0)
                changed[cases[i].changed[j]] ^= 0x10;
        }
        const std::vector<std::pair<UINT32, std::string>> blocks(1, std::make_pair(0xFC0, table));
        const UByteArray image = toBytes(intelDescriptor(regions) + first + dellVolume(blocks) + changed + last);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        const UModelIndex item = firstItem(model, Types::DellHashTable);
        REQUIRE(item.isValid());
        const std::string info = str(model.info(model.index(1, 0, item)));
        const std::string end = cases[i].info;
        CHECK(info.substr(info.size() - std::min(info.size(), end.size())) == end);
        CHECK(str(parser.getSecurityInfo()).find(end) != std::string::npos);
    }
}

TEST_CASE("A signed hash table of Dell's without records has its data below it")
{
    const std::vector<std::pair<UINT32, std::string>> blocks(1, std::make_pair(0xFC0, dellHashTable("")));
    const UByteArray image = toBytes(dellVolume(blocks));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(image).empty());
    const UModelIndex table = firstItem(model, Types::DellHashTable);
    REQUIRE(table.isValid());
    REQUIRE(model.rowCount(table) == 2);
    CHECK(model.type(model.index(0, 0, table)) == Types::Padding);
    CHECK(model.offset(model.index(1, 0, table)) == 0x610);
}

TEST_CASE("The offsets of Dell's hash table count from the Intel descriptor")
{
    // With a descriptor the place of the image is known, so a wrong hash is one even if no other range matches
    std::vector<std::vector<UINT16>> regions;
    regions.push_back(region(0, 0, 0));
    regions.push_back(region(1, 1, 6));
    const std::string first = ffsVolume(std::vector<std::string>(), 0x1000);
    const std::string last = topVolume(std::vector<std::string>(), 0, 0x1000);
    for (int i = 0; i < 2; i++) {
        CAPTURE(i);
        const std::string hashedRange = i == 0 ? first : std::string(0x1000, 'x');
        const std::string records = dellHashRecord(0, 0x1000, hashedRange);
        const std::vector<std::pair<UINT32, std::string>> blocks(1, std::make_pair(0xFC0, dellHashTable(records)));
        const UByteArray image = toBytes(intelDescriptor(regions) + first + dellVolume(blocks) + last);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        const UModelIndex table = firstItem(model, Types::DellHashTable);
        REQUIRE(table.isValid());
        const char* biosRangesInfo = i == 0 ? "BIOS ranges: valid" : "BIOS ranges: invalid";
        CHECK(str(model.info(table)).find(biosRangesInfo) != std::string::npos);
        CHECK(hasMessage(parser, "Dell hash table has an invalid hash") == (i == 1));
    }
}

TEST_CASE("Dell's records of ME ranges tell how much of a page is hashed, and a mismatch is a warning")
{
    std::vector<std::vector<UINT16>> regions;
    regions.push_back(region(0, 0, 0));
    regions.push_back(region(1, 1, 6));
    const std::string first = ffsVolume(std::vector<std::string>(), 0x1000);
    const std::string last = topVolume(std::vector<std::string>(), 0, 0x1000);
    const std::string other(0x1000, 'x');
    const std::string descriptor = intelDescriptor(regions);
    const std::string bios = dellHashRecord(0, 0x1000, first);
    const struct {
        std::string record;
        const char* info;
        UINT32 verifiedSize; // The size of the range with an integrity record, or 0
    } cases[] = {
        { dellHashRecord(1, 0x1000, first, true, 0x48),
          "Range size: 1000h (4096)\nHashed size: 48h (72)\nME version: 15.0.41.2158\nSHA-256 hash: ", 0x48 },
        { dellHashRecord(1, 0x1000, first, true),
          "Range size: 1000h (4096)\nME version: 15.0.41.2158\nSHA-256 hash: ", 0x1000 },
        { dellHashRecord(1, 0, descriptor + first, true), "Range size: 2000h (8192)\nME version: ", 0x2000 },
        { dellHashRecord(1, 0x1000, other, true, 0x48), "\nHash: invalid, the image has other ME data\n", 0 },
        { dellHashRecord(1, 0x100000, other, true), "\nHash: not verified, the image doesn't hold the range\n",
          0 },
        // Only single pages are known to be hashed in part, and a part isn't longer than a page
        { dellHashRecord(1, 0, descriptor + first, true, 0x48),
          "\nHash: not verified, the size of the hashed data isn't known\n", 0 },
        { dellHashRecord(1, 0x1000, first, true, 0x48).replace(20, 4, std::string("\xFF\xFF\xFF\xFF", 4)),
          "\nHash: not verified, the size of the hashed data isn't known\n", 0 },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const std::vector<std::pair<UINT32, std::string>> blocks(
            1, std::make_pair(0xFC0, dellHashTable(bios + cases[i].record)));
        const UByteArray image = toBytes(descriptor + first + dellVolume(blocks) + last);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        const UModelIndex table = firstItem(model, Types::DellHashTable);
        REQUIRE(table.isValid());
        CHECK(str(model.info(table)).find("BIOS ranges: valid") != std::string::npos);
        const UModelIndex entry = model.index(1, 0, table);
        const std::string info = str(model.info(entry)) + "\n";
        CHECK(info.find(cases[i].info) != std::string::npos);
        const bool mismatch = info.find("Hash: invalid") != std::string::npos;
        int warnings = 0;
        const std::vector<Message> messages = parser.getMessages();
        for (size_t j = 0; j < messages.size(); j++) {
            if (str(messages[j].text).find("in the Dell hash table has an invalid hash") == std::string::npos)
                continue;
            warnings++;
            CHECK(messages[j].level == MessageLevels::Warning);
            CHECK(messages[j].index == entry);
            CHECK(str(messages[j].text).find("ME range at flash offset 1000h in") != std::string::npos);
        }
        const int mismatchWarnings = mismatch ? 1 : 0;
        CHECK(warnings == mismatchWarnings);
        CHECK((info.find("Hash: valid\n") != std::string::npos) == (cases[i].verifiedSize != 0));
        const std::vector<INTEGRITY_RECORD> integrity = integrityOf(model, table, IntegrityMechanisms::DellRanges);
        const int integrityRecords = cases[i].verifiedSize != 0 ? 2 : 1;
        REQUIRE(integrity.size() == integrityRecords);
        if (cases[i].verifiedSize != 0)
            CHECK(integrity[1].size == cases[i].verifiedSize);
    }
}

TEST_CASE("A hash table of Dell's without records and signature is only its header")
{
    const std::string empty("ECCMBIST\0\0\0\0\x18\0\0\0\x20\0\0\0\xD0\x05\0\0", 24);
    const std::vector<std::pair<UINT32, std::string>> blocks(1, std::make_pair(0x1000, empty));
    const UByteArray image = toBytes(dellVolume(blocks));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(image).empty());
    CHECK_FALSE(unknownVolumeData(parser));
    CHECK_FALSE(hasMessage(parser, "File header parsing failed"));
    const UModelIndex table = firstItem(model, Types::DellHashTable);
    REQUIRE(table.isValid());
    CHECK(str(model.name(table)) == "Dell hash table");
    CHECK(model.base(table) == 0x1000);
    CHECK(model.fullSize(table) == empty.size());
    CHECK(str(model.info(table)).find("Version: 0\nRange count: 0\n") != std::string::npos);
}

TEST_CASE("The ranges of Dell's hash table aren't called missing when there is too much to hash")
{
    const std::string first = ffsVolume(
        std::vector<std::string>(1, ffsFile(0x41, EFI_FV_FILETYPE_RAW, std::string(0x100, 'a'))), 0x1000);
    const std::string last = topVolume(std::vector<std::string>(), 0, 0x1000);
    const std::string records = dellHashRecord(0, 0x1000000 - 0x6000, first) + dellHashRecord(1, 0xFFF000, last);
    const std::vector<std::pair<UINT32, std::string>> blocks(1, std::make_pair(0xFC0, dellHashTable(records)));
    const UByteArray image = toBytes(first + dellVolume(blocks) + last);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex table = firstItem(model, Types::DellHashTable);
    CHECK(infoWithoutHashing(model, image, ItemLists::DellHashTables, table, verifyDellHashTables)
              .find("\nBIOS ranges: not verified, there is too much to hash\n")
          != std::string::npos);
    const std::string range = str(model.info(model.index(0, 0, table)));
    CHECK(range.find("\nHash: not verified, there is too much to hash") != std::string::npos);
}

TEST_SUITE_END();

}
