/* intel_fpt_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the parser of ME partition tables (FPT).
 */

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffsparser.h"
#include "../../messages.h"
#include "../../parserinvariants.h"
#include "../../third-party/zlib/zlib.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "intel_cse_extension.h"
#include "intel_fpt.h"

namespace {

TEST_SUITE_BEGIN("intel_fpt");

TEST_CASE("Code partitions behind the last one of an ME partition table are found by their manifests")
{
    // Each is as long as its manifest says, in either of two extensions, and the next one starts at the next
    // 1000h boundary counted from the first
    const std::string file = meUpdateFileWith(
        padTo(codePartition("LOCL", 1, CPD_EXT_TYPE_PARTITION_INFO, 0x1234, 0x1234), 0x2000, '\xFF')
        + codePartition("WCOD", 2, CPD_EXT_TYPE_IFWI_PARTITION_MANIFEST, 0x1000, 0x1000)
        + std::string(0x100, '\xFF'));
    TreeModel model;
    const std::vector<std::string> items = regionItems(file, model);
    REQUIRE(items.size() == 7);
    CHECK(items[2] == "FTPR 1000h F40h");
    CHECK(items[3] == "LOCL 1F40h 1234h");
    CHECK(items[4] == "Padding 3174h DCCh");
    CHECK(items[5] == "WCOD 3F40h 1000h");
    CHECK(items[6] == "Padding 4F40h 100h");

    // They are code partitions like the listed ones, and their info says that no entry leads to them
    const UModelIndex root = model.index(0, 0);
    const UModelIndex locl = model.index(3, 0, root);
    CHECK(model.type(locl) == Types::FptPartition);
    CHECK(model.subtype(locl) == Subtypes::CodeFptPartition);
    CHECK(str(model.info(locl)).find("FPT entry: absent") != std::string::npos);
    CHECK(str(model.info(model.index(2, 0, root))).find("FPT entry: absent") == std::string::npos);
    REQUIRE(model.rowCount(locl) > 0);
    CHECK(model.type(model.index(0, 0, locl)) == Types::CpdStore);
    CHECK(countItems(model, Types::CpdPartition) == 2);
}

TEST_CASE(
    "Older code partitions behind the last one of an ME partition table take the size of their listed namesake")
{
    // The table lists FTPR with 1000h bytes, so each partition behind it with that name takes as much. One with a
    // name the table doesn't list has no size, and what follows it stays padding
    const std::string ftpr = padTo(meManifest("FTPR", std::string()), 0x1000, 'f');
    std::string file = meRegionFile(std::string(0x10, '\xFF'), 0x20);
    file += ftpr + ftpr + padTo(meManifest("LOCL", std::string()), 0x1000, 'l');
    TreeModel model;
    const std::vector<std::string> items = regionItems(file, model);
    REQUIRE(items.size() == 6);
    CHECK(items[2] == "FTPR 1000h 1000h");
    CHECK(items[3] == "FTPR 2000h 1000h");
    CHECK(items[4] == "FTPR 3000h 1000h");
    CHECK(items[5] == "Padding 4000h 1000h");
    CHECK(str(model.info(model.index(4, 0, model.index(0, 0)))).find("FPT entry: absent") != std::string::npos);

    // A partition that would run past the end of the file stays padding too
    TreeModel cutModel;
    const std::vector<std::string> cut = regionItems(file.substr(0, 0x2800), cutModel);
    REQUIRE(cut.size() == 4);
    CHECK(cut[3] == "Padding 2000h 800h");
}

TEST_CASE("An ME region without a version in FTPR and RBEP takes the one of its CODE partition")
{
    std::string file = meRegionFile(std::string(0x10, '\xFF'), 0x20);
    file.replace(0x30, 4, "CODE");
    file.replace(0x1000, 0x290, meManifest("CODE", std::string()));
    file.replace(0x101C, 4, "$MAN");
    TreeModel model;
    (void)regionItems(file, model);
    CHECK(str(model.info(model.index(0, 0))).find("Version: 6.2.50.1062") != std::string::npos);
}

TEST_CASE("A code partition of an ME partition table that starts with a BPDT shows the partitions of that table")
{
    const std::string code = codePartition("NFTP", 2, CPD_EXT_TYPE_PARTITION_INFO, 0x1000, 0x1000);
    std::string file = meRegionFile(std::string(0x10, '\xFF'), 0x20).substr(0, 0x1000) + bpdtPartition(code);
    file.replace(0x30, 4, "EPP1");
    put(file, 0x3C, 0x2000, 4);
    TreeModel model;
    const std::vector<std::string> items = regionItems(file, model);
    REQUIRE(items.size() == 3);
    CHECK(items[2] == "EPP1 1000h 2000h");
    const UModelIndex epp = model.index(2, 0, model.index(0, 0));
    REQUIRE(model.rowCount(epp) == 3);
    CHECK(model.type(model.index(0, 0, epp)) == Types::BpdtStore);
    CHECK(model.type(model.index(1, 0, epp)) == Types::Padding);
    CHECK(model.type(model.index(2, 0, epp)) == Types::BpdtPartition);
    CHECK(countItems(model, Types::CpdStore) == 1);

    // Only a code partition is searched for one, and only a header of a known version is taken
    std::string data = file;
    data[0x30 + 0x1C] = 1;
    TreeModel dataModel;
    (void)regionItems(data, dataModel);
    CHECK(countItems(dataModel, Types::BpdtStore) == 0);
    std::string version = file;
    version[0x1006] = 3;
    TreeModel versionModel;
    (void)regionItems(version, versionModel);
    CHECK(countItems(versionModel, Types::BpdtStore) == 0);
}

TEST_CASE("A partition table whose tool version was never written says so")
{
    const UINT8 headerVersions[] = { 0x20, FPT_HEADER_VERSION_21 };
    for (int i = 0; i < 4; i++) {
        CAPTURE(i);
        std::string file = meRegionFile(std::string(0x10, '\xFF'), 0x20);
        file[0x10 + offsetof(FPT_HEADER, HeaderVersion)] = (char)headerVersions[i / 2];
        const size_t version = 0x10 + offsetof(FPT_HEADER, FitcMajor);
        file.replace(version, 8, std::string("\x0F\0\0\0\x0A\0\xA7\x05", 8));
        // One number of FFFFh alone is a value like any other
        const int erasedSize = i % 2 == 0 ? 8 : 2;
        file.replace(version, erasedSize, std::string(erasedSize, '\xFF'));
        TreeModel model;
        (void)regionItems(file, model);
        const std::string info = str(model.info(firstItem(model, Types::FptStore)));
        const char* versionLine;
        if (i % 2 == 0)
            versionLine = "\nFITC version: not set, all FFh\n";
        else
            versionLine = "\nFITC version: 65535.0.10.1447\n";
        CHECK(info.find(versionLine) != std::string::npos);
    }
}

TEST_CASE(
    "The checksum of an ME partition table is verified in every version, and a wrong one is only in the info")
{
    // Bytes of the ROM bypass vector, the header and the entry, and a header length that leaves nothing to check
    const struct {
        UINT8 version;
        UINT8 headerLength;
        size_t changed;
        const char* info;
    } cases[] = {
        { 0x20, 0x20, 0x2000, "\nChecksum: %02Xh, valid" },
        { 0x20, 0x20, 0x10 + offsetof(FPT_HEADER, UmaSize), "\nChecksum: %02Xh, invalid, should be " },
        { 0x20, 0x20, 0x0F, "\nChecksum: %02Xh, valid" },
        { 0x20, 0x30, 0x2000, "\nChecksum: %02Xh, valid" }, // With the ROM bypass vector in the sum
        { 0x20, 0x30, 0x10 + offsetof(FPT_HEADER, UmaSize), "\nChecksum: %02Xh, invalid, should be " },
        { 0x20, 0x1F, 0x2000, "\nChecksum: %02Xh\n" },
        { 0x20, 0x31, 0x2000, "\nChecksum: %02Xh\n" },
        { FPT_HEADER_VERSION_21, 0x20, 0x2000, "\nCRC32 checksum: %08Xh, valid" },
        { FPT_HEADER_VERSION_21, 0x20, 0x30 + 0x1F, "\nCRC32 checksum: %08Xh, invalid, should be " },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const UINT8 usualLength = cases[i].headerLength == 0x30 ? 0x30 : 0x20;
        std::string file = meRegionFile(std::string(0x10, '\xFF'), usualLength) + '\0';
        file[0x10 + offsetof(FPT_HEADER, HeaderLength)] = (char)cases[i].headerLength;
        UINT32 checksum = (UINT8)file[0x10 + offsetof(FPT_HEADER, HeaderChecksum)];
        if (cases[i].version == FPT_HEADER_VERSION_21) {
            const size_t place = 0x10 + offsetof(FPT_HEADER_21, HeaderCrc32);
            file[0x10 + offsetof(FPT_HEADER, HeaderVersion)] = (char)cases[i].version;
            put(file, place, 0, 4);
            checksum = (UINT32)crc32(0, reinterpret_cast<const UINT8*>(file.data()) + 0x10,
                                     sizeof(FPT_HEADER) + sizeof(FPT_HEADER_ENTRY));
            put(file, place, checksum, 4);
        }
        file[cases[i].changed] ^= 1; // The byte behind the region stands for no change
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(file.substr(0, 0x2000))) == U_SUCCESS);
        const UModelIndex table = firstItem(model, Types::FptStore);
        REQUIRE(table.isValid());
        CHECK((str(model.info(table)) + "\n").find(str(usprintf(cases[i].info, checksum))) != std::string::npos);
        CHECK(messageCount(parser, "hecksum") == 0);
    }
}

TEST_CASE("An ME partition table of too many entries, or that its region has no room for, gives no partitions")
{
    // The table ends at 2010h with FFh entries, and at 50h with one
    const struct {
        UINT32 entries;
        size_t size; // Of the region
        const char* messages;
        int tables;
    } cases[] = {
        { 0x100, 0x2031, "FPT-002 error\n", 0 }, { 0xFF, 0x2031, "", 1 }, { 0xFF, 0x200F, "FPT-003 error\n", 0 },
        { 0xFF, 0x2010, "FPT-004 error\n", 1 },  { 0xFF, 0x2011, "", 1 }, { 1, 0x4F, "FPT-003 error\n", 0 },
        { 1, 0x50, "FPT-004 error\n", 1 },       { 1, 0x51, "", 1 },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string file = meRegionFile(std::string(0x10, '\xFF'), 0x20);
        put(file, 0x10 + offsetof(FPT_HEADER, NumEntries), cases[i].entries, 4);
        // The entry leads to no partition, as all the others of FFh bytes do
        put(file, 0x30 + offsetof(FPT_HEADER_ENTRY, Offset), FPT_ENTRY_OFFSET_ERASED, 4);
        file.resize(cases[i].size, '\xFF');
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(file)) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(toBytes(file)).empty());
        const UModelIndex root = model.index(0, 0);
        REQUIRE(model.subtype(root) == Subtypes::MeRegion);
        CHECK(messagesAbout(parser, root) == cases[i].messages);
        CHECK(countItems(model, Types::FptStore) == cases[i].tables);
        const bool isWhole = cases[i].messages[0] == '\0';
        const int entries = isWhole ? (int)cases[i].entries : 0;
        CHECK(countItems(model, Types::FptEntry) == entries);
        CHECK(countItems(model, Types::Padding) == (int)isWhole);
    }
}

// An ME region file of 3000h bytes with a table of two partitions: FTPR at 1000h, and NFTP as given
static std::string fileOfTwoPartitions(const UINT32 ftprSize, const UINT32 nftpOffset, const UINT32 nftpSize)
{
    std::string file = meRegionFile(std::string(0x10, '\xFF'), 0x20) + std::string(0x1000, 'n');
    const size_t table = ME_ROM_BYPASS_VECTOR_SIZE;
    const size_t ftpr = table + sizeof(FPT_HEADER);
    const size_t nftp = ftpr + sizeof(FPT_HEADER_ENTRY);
    put(file, table + offsetof(FPT_HEADER, NumEntries), 2, 4);
    file.replace(nftp, sizeof(FPT_HEADER_ENTRY), file.substr(ftpr, sizeof(FPT_HEADER_ENTRY)));
    file.replace(nftp, 4, "NFTP");
    put(file, ftpr + offsetof(FPT_HEADER_ENTRY, Size), ftprSize, 4);
    put(file, nftp + offsetof(FPT_HEADER_ENTRY, Offset), nftpOffset, 4);
    put(file, nftp + offsetof(FPT_HEADER_ENTRY, Size), nftpSize, 4);
    return file;
}

TEST_CASE("A partition where the ME partition table, another one or no data is, is left out with a message")
{
    // The table ends at 70h, FTPR is at 1000h to 2000h, and the region ends at 3000h
    const struct {
        UINT32 offset;
        UINT32 size;
        const char* messages; // About the entry
    } cases[] = {
        { 0x6F, 0x100, "FPT-005 error\n" },
        { 0x70, 0x100, "" },
        { 0x3000, 1, "FPT-006 error\n" },
        { 0x2FFF, 1, "" },
        { 0x1800, 0x800, "FPT-009 info\n" },
        { 0x1800, 0x801, "FPT-010 error\n" },
        { 0x2000, 0x801, "" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const UByteArray file = toBytes(fileOfTwoPartitions(0x1000, cases[i].offset, cases[i].size));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(file) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(file).empty());
        const UModelIndex table = firstItem(model, Types::FptStore);
        REQUIRE(model.rowCount(table) == 2);
        CHECK(messagesAbout(parser, model.index(0, 0, table)) == "");
        CHECK(messagesAbout(parser, model.index(1, 0, table)) == cases[i].messages);
        const int partitions = cases[i].messages[0] == '\0' ? 2 : 1;
        CHECK(countItems(model, Types::FptPartition) == partitions);
        // The other partition stays as it is
        const UModelIndex ftpr = model.findByBase(0x1000);
        CHECK(model.type(ftpr) == Types::FptPartition);
        CHECK(str(model.name(ftpr)) == "FTPR");
        CHECK(model.fullSize(ftpr) == 0x1000);
    }
}

TEST_CASE("The last partition of an ME partition table takes the rest of the region when its size isn't set")
{
    // FTPR at 1000h, and NFTP behind it or in front of it
    const struct {
        UINT32 ftprSize;
        UINT32 nftpOffset;
        UINT32 nftpSize;
        const char* notFitting; // The entry with a message
    } cases[] = {
        { 0x1000, 0x2000, FPT_ENTRY_SIZE_NOT_SET, "" },
        { 0x1000, 0x2000, 0xFFFFFFFE, "NFTP" },
        { 0x1000, 0x2000, 0x1800, "NFTP" },
        { 0x1000, 0x2000, 0x1000, "" },
        { FPT_ENTRY_SIZE_NOT_SET, 0x2000, 0x1000, "FTPR" },
        { FPT_ENTRY_SIZE_NOT_SET, 0x800, 0x800, "" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const std::string file = fileOfTwoPartitions(cases[i].ftprSize, cases[i].nftpOffset, cases[i].nftpSize);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(file)) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(toBytes(file)).empty());

        const UModelIndex root = model.index(0, 0);
        const char* names[] = { "FTPR", "NFTP" };
        const UINT32 sizes[] = { cases[i].ftprSize, cases[i].nftpSize };
        for (int j = 0; j < 2; j++) {
            CAPTURE(j);
            const UModelIndex entry = itemNamed(model, UString(names[j]), firstItem(model, Types::FptStore));
            REQUIRE(model.type(entry) == Types::FptEntry);
            const size_t messages = countMessages(parser, "FPT partition can't fit into the region", entry);
            const size_t expected = std::string(cases[i].notFitting) == names[j] ? 1 : 0;
            CHECK(messages == expected);
            const bool notSet =
                str(model.info(entry)).find("Partition length: FFFFFFFFh (not set)") != std::string::npos;
            CHECK(notSet == (sizes[j] == FPT_ENTRY_SIZE_NOT_SET));
        }
        // The one that is last ends with the region
        const UModelIndex last = model.index(model.rowCount(root) - 1, 0, root);
        const UINT32 end = model.base(last) + model.fullSize(last);
        CHECK(end == file.size());
    }
}

TEST_CASE("The backup of an ME partition table in a partition of its own is shown as a table")
{
    // FTPR becomes the partition FPTB, which holds a copy of the table without the 16 bytes in front of it
    std::string file = meRegionFile(std::string(0x10, '\xFF'), 0x20);
    file.replace(0x30, 4, "FPTB");
    file[0x30 + 0x1C] = 1;
    file.replace(0x1000, 0x1000, std::string(0x1000, '\xFF'));
    const std::string plain = file;
    file.replace(0x1000, 0x40, file.substr(0x10, 0x40));
    for (int i = 0; i < 2; i++) {
        CAPTURE(i);
        // The second time the copy names another partition. It still is a table, and no partition comes from it
        if (i == 1)
            file.replace(0x1020, 4, "OTHR");
        TreeModel model;
        const std::vector<std::string> items = regionItems(file, model);
        REQUIRE(items.size() == 3);
        const UModelIndex partition = model.index(2, 0, model.index(0, 0));
        REQUIRE(model.rowCount(partition) == 2);
        const UModelIndex backup = model.index(0, 0, partition);
        CHECK(model.type(backup) == Types::FptStore);
        CHECK(model.fullSize(backup) == 0x40);
        CHECK(str(itemSubtypeToUString(Types::FptStore, model.subtype(backup))) == "Backup");
        CHECK(str(model.text(backup)) == "");
        CHECK(model.rowCount(backup) == 1);
        const std::string info = str(model.info(backup));
        CHECK((info.find("Matches the primary table: yes") != std::string::npos) == (i == 0));
        CHECK((info.find("Matches the primary table: no") != std::string::npos) == (i == 1));
        CHECK(model.type(model.index(1, 0, partition)) == Types::Padding);
        CHECK(countItems(model, Types::FptPartition) == 1);
        const UModelIndex primary = model.index(0, 0, model.index(0, 0));
        CHECK(str(itemSubtypeToUString(Types::FptStore, model.subtype(primary))) == "Primary");
        CHECK(str(model.text(primary)) == "");
    }

    // An erased one stays as it is
    TreeModel plainModel;
    (void)regionItems(plain, plainModel);
    CHECK(countItems(plainModel, Types::FptStore) == 1);
}

TEST_CASE("The subtype of an FPT partition tells its type, or that it is empty")
{
    const struct {
        UINT8 type;
        char fill; // Of all bytes of the partition but the first one
        char first;
        const char* subtype;
        const char* typeName;
    } cases[] = {
        { 0x00, 'f', 'f', "Code", "00h (code)" },
        { 0x01, 'f', 'f', "Data", "01h (data)" },
        { 0x02, 'f', 'f', "NVRAM", "02h (NVRAM)" },
        { 0x03, 'f', 'f', "Generic", "03h (generic)" },
        { 0x04, 'f', 'f', "EFFS", "04h (EFFS)" },
        { 0x07, 'f', 'f', "Unknown", "07h (unknown)" },
        // The highest type there is doesn't reach the subtypes of other items
        { 0x7F, 'f', 'f', "Unknown", "7Fh (unknown)" },
        { 0x01, '\xFF', '\xFF', "Empty (FFh)", "01h (data)" },
        { 0x03, '\0', '\0', "Empty (00h)", "03h (generic)" },
        // A single byte is enough to make it data
        { 0x01, '\xFF', '\0', "Data", "01h (data)" },
        { 0x03, '\0', '\xFF', "Generic", "03h (generic)" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string file = meRegionFile(std::string(0x10, '\xFF'), 0x20);
        file[0x30 + 0x1C] = (char)cases[i].type;
        file.replace(0x1000, 0x1000, std::string(0x1000, cases[i].fill));
        file[0x1000] = cases[i].first;
        TreeModel model;
        (void)regionItems(file, model);
        const UModelIndex partition = firstItem(model, Types::FptPartition);
        REQUIRE(partition.isValid());
        CHECK(str(itemSubtypeToUString(Types::FptPartition, model.subtype(partition))) == cases[i].subtype);
        const std::string type = std::string("Partition type: ") + cases[i].typeName;
        CHECK(str(model.info(partition)).find(type) != std::string::npos);
        CHECK(str(model.info(firstItem(model, Types::FptEntry))).find(type) != std::string::npos);
    }
}

// The info of the first entry of the partition table of an ME region file
static std::string fptEntryInfo(const std::string & file)
{
    TreeModel model;
    (void)regionItems(file, model);
    const UModelIndex entry = firstItem(model, Types::FptEntry);
    REQUIRE(entry.isValid());
    return str(model.info(entry));
}

TEST_CASE("The info of an FPT entry shows its owner when it has one, and its flags")
{
    const size_t entry = 0x30;
    std::string file = meRegionFile(std::string(0x10, '\xFF'), 0x20);
    CHECK(fptEntryInfo(file).find("Owner") == std::string::npos);
    CHECK(fptEntryInfo(file).find("\nFlags: none") != std::string::npos);

    file.replace(entry + offsetof(FPT_HEADER_ENTRY, Owner), 4, "OSID");
    file[entry + 0x1C] = (char)0x80; // Type 0, copied to the DRAM cache
    file[entry + 0x1E] = 1;          // Built with length 2
    CHECK(fptEntryInfo(file).find("\nOwner: OSID\nFlags: copy to DRAM cache, built with length 2")
          != std::string::npos);
}

TEST_CASE("The second partition table of an IFWI 1.7 layout with the redundancy flag is shown as a backup")
{
    const struct {
        UINT8 flags;
        bool copy;
        size_t tables;
    } cases[] = { { 1, true, 2 }, { 0, true, 1 }, { 1, false, 1 } };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const UByteArray image = toBytes(ifwi17Image(cases[i].flags, cases[i].copy));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        CHECK(countItems(model, Types::FptStore) == cases[i].tables);
        CHECK(countItems(model, Types::FptPartition) == 2);
        // The copy at 2000h of the layout lies between two paddings, and its entries lead to no more partitions
        const UModelIndex dataPartition = model.parent(firstItem(model, Types::FptStore));
        const int partitionRows = cases[i].tables == 2 ? 8 : 6;
        REQUIRE(model.rowCount(dataPartition) == partitionRows);
        const UModelIndex copy = model.index(4, 0, dataPartition);
        CHECK((model.type(copy) == Types::FptStore) == (cases[i].tables == 2));
        if (cases[i].tables == 2) {
            CHECK(model.base(copy) == 0x3000);
            CHECK(str(itemSubtypeToUString(Types::FptStore, model.subtype(copy))) == "Backup");
            CHECK(str(model.info(copy)).find("Matches the primary table: yes") != std::string::npos);
        }
    }
}

// An ME region file whose only partition is a code partition of 1000h bytes with the bytes given
static std::string meRegionFileWith(const std::string & partition)
{
    std::string file = meRegionFile(std::string(0x10, '\xFF'), 0x20);
    file.replace(0x1000, 0x1000, padTo(partition, 0x1000, '\xFF'));
    return file;
}

TEST_CASE("A code partition of an ME partition table ends with its contents, and the blank rest is a padding")
{
    const std::string code = codePartition("FTPR", 2, CPD_EXT_TYPE_PARTITION_INFO, 0x800, 0x800);
    TreeModel model;
    const std::vector<std::string> items = regionItems(meRegionFileWith(code), model);
    REQUIRE(items.size() == 4);
    CHECK(items[2] == "FTPR 1000h 800h");
    CHECK(items[3] == "Padding 1800h 800h");
    const UModelIndex root = model.index(0, 0);
    CHECK(str(model.info(model.index(2, 0, root))).find("\nReserved size: 1000h (4096)") != std::string::npos);
    const std::string entryInfo = str(model.info(firstItem(model, Types::FptEntry)));
    CHECK(entryInfo.find("\nPartition length: 1000h") != std::string::npos);

    // The blank space up to the length that the manifest states belongs to the partition
    const std::string blankEnd = padTo(code.substr(0, 0x400), 0x800, '\xFF');
    TreeModel blankModel;
    const std::vector<std::string> blank = regionItems(meRegionFileWith(blankEnd), blankModel);
    REQUIRE(blank.size() == 4);
    CHECK(blank[2] == "FTPR 1000h 800h");

    // Bytes that aren't blank stay in the partition, and so does everything in front of them
    std::string data = meRegionFileWith(code);
    data[0x1FFF] = 'd';
    TreeModel dataModel;
    const std::vector<std::string> whole = regionItems(data, dataModel);
    REQUIRE(whole.size() == 3);
    CHECK(whole[2] == "FTPR 1000h 1000h");
    CHECK(str(dataModel.info(dataModel.index(2, 0, dataModel.index(0, 0)))).find("Reserved size")
          == std::string::npos);
}

TEST_CASE("A data partition of an ME partition table keeps its size, whatever it starts with")
{
    std::string file = meRegionFileWith(codePartition("FTPR", 2, CPD_EXT_TYPE_PARTITION_INFO, 0x800, 0x800));
    file[0x30 + 0x1C] = 1;
    TreeModel model;
    const std::vector<std::string> items = regionItems(file, model);
    REQUIRE(items.size() == 3);
    CHECK(items[2] == "FTPR 1000h 1000h");
}

TEST_CASE("Partitions inside another one end with their contents as well")
{
    // The update partition holds two others: one with 400h of its 800h bytes in use, and a full one at A00h
    std::string file = meRegionFile(std::string(0x10, '\xFF'), 0x20);
    file.replace(0x30, 4, "FTUP");
    file.replace(0x50, 2 * sizeof(FPT_HEADER_ENTRY), std::string(2 * sizeof(FPT_HEADER_ENTRY), '\0'));
    const char* const names[] = { "NFTP", "WCOD" };
    const UINT32 offsets[] = { 0x1000, 0x1A00 };
    const UINT32 reserved[] = { 0x800, 0x600 };
    const UINT32 used[] = { 0x400, 0x600 };
    for (size_t i = 0; i < 2; i++) {
        const size_t entry = 0x50 + i * sizeof(FPT_HEADER_ENTRY);
        file.replace(entry, 4, names[i]);
        put(file, entry + offsetof(FPT_HEADER_ENTRY, Offset), offsets[i], 4);
        put(file, entry + offsetof(FPT_HEADER_ENTRY, Size), reserved[i], 4);
        file.replace(offsets[i], used[i],
                     codePartition(names[i], 2, CPD_EXT_TYPE_PARTITION_INFO, used[i], used[i]));
    }
    put(file, 0x14, 3, 4);
    TreeModel model;
    const std::vector<std::string> items = regionItems(file, model);
    REQUIRE(items.size() == 3);
    CHECK(items[2] == "FTUP 1000h 1000h");
    const std::vector<std::string> inside = childItems(model, model.index(2, 0, model.index(0, 0)));
    REQUIRE(inside.size() == 3);
    CHECK(inside[0] == "NFTP 0h 400h");
    CHECK(inside[1] == "Padding 400h 600h");
    CHECK(inside[2] == "WCOD A00h 600h");
}

TEST_CASE("A partition inside another one is only cut at its end when its contents cross it")
{
    // The table reserves 1600h bytes for DLMP, 600h of them in FTPR, and the rest are those of MFS
    const UINT32 offsets[] = { 0x1A00, 0x2000 };
    const UINT32 reserved[] = { 0x1600, 0x1000 };
    const char* const names[] = { "DLMP", "MFS" };
    const struct {
        UINT32 used;
        const char* item;
        bool cut;
    } cases[] = { { 0x400, "DLMP A00h 400h", false }, { 0x800, "DLMP A00h 600h", true } };
    for (size_t i = 0; i < 2; i++) {
        CAPTURE(i);
        std::string file = meRegionFile(std::string(0x10, '\xFF'), 0x20).substr(0, 0x2000);
        file += std::string(0x1000, 'm');
        const std::string outer = codePartition("FTPR", 2, CPD_EXT_TYPE_PARTITION_INFO, 0x800, 0x800);
        const std::string inner =
            codePartition("DLMP", 2, CPD_EXT_TYPE_PARTITION_INFO, cases[i].used, cases[i].used);
        file.replace(0x1000, 0x1000, padTo(outer, 0x1000, '\xFF'));
        file.replace(offsets[0], 0x600, padTo(inner, 0x600, '\xFF').substr(0, 0x600));
        for (size_t k = 0; k < 2; k++) {
            const size_t entry = 0x50 + k * sizeof(FPT_HEADER_ENTRY);
            file.replace(entry, sizeof(FPT_HEADER_ENTRY), std::string(sizeof(FPT_HEADER_ENTRY), '\0'));
            file.replace(entry, strlen(names[k]), names[k]);
            put(file, entry + offsetof(FPT_HEADER_ENTRY, Offset), offsets[k], 4);
            put(file, entry + offsetof(FPT_HEADER_ENTRY, Size), reserved[k], 4);
        }
        file[0x70 + 0x1C] = 1;
        put(file, 0x14, 3, 4);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(file)) == U_SUCCESS);
        CHECK(hasMessage(parser, "FPT partition crosses the end of the one it starts in, truncated")
              == cases[i].cut);
        const UModelIndex root = model.index(0, 0);
        REQUIRE(model.rowCount(root) == 4);
        const UModelIndex ftpr = model.index(2, 0, root);
        const std::vector<std::string> inside = childItems(model, ftpr);
        REQUIRE(inside.size() >= 2);
        CHECK(std::count(inside.begin(), inside.end(), cases[i].item) == 1);
        CHECK(ParserInvariants(&model).verify(toBytes(file)).empty());

        // The size in the table is stated, also where it goes on behind the outer partition
        const UModelIndex dlmp = model.findByBase(offsets[0]);
        const UModelIndex partition = model.findParentOfType(dlmp, Types::FptPartition);
        REQUIRE(partition.isValid());
        CHECK(str(model.info(partition)).find("Reserved size: 1600h (5632)") != std::string::npos);
    }
}

TEST_CASE("The blank rest of a partition and the gap behind it are one padding only when they are blank alike")
{
    const std::string code = codePartition("FTPR", 2, CPD_EXT_TYPE_PARTITION_INFO, 0x800, 0x800);
    const struct {
        char gap;
        std::vector<std::string> paddings;
    } cases[] = { { '\xFF', { "Padding 1800h 1800h" } },
                  { '\0', { "Padding 1800h 800h", "Padding 2000h 1000h" } } };
    for (size_t i = 0; i < 2; i++) {
        CAPTURE(i);
        TreeModel model;
        const std::vector<std::string> items =
            regionItems(meRegionFileWith(code) + std::string(0x1000, cases[i].gap), model);
        REQUIRE(items.size() == 3 + cases[i].paddings.size());
        CHECK(std::vector<std::string>(items.begin() + 3, items.end()) == cases[i].paddings);
    }
}

TEST_CASE("Bytes behind the last partition of an ME partition table without a size that fits stay padding")
{
    // A partition running past the end of the file, one whose manifest gives no size, and one shorter than its
    // own manifest. What was found before such a partition stays
    const std::string tooLong = codePartition("LOCL", 2, CPD_EXT_TYPE_PARTITION_INFO, 0x1001, 0x1000);
    const std::string unsized = codePartition("LOCL", 2, CPD_EXT_TYPE_USER_INFO, 0x1000, 0x1000);
    const std::string tooShort = codePartition("LOCL", 2, CPD_EXT_TYPE_PARTITION_INFO, 0x80, 0x1000);
    const std::string found = codePartition("WCOD", 2, CPD_EXT_TYPE_PARTITION_INFO, 0x1000, 0x1000);
    const std::string unfit[] = { tooLong, unsized, tooShort };
    for (size_t i = 0; i < 3; i++) {
        TreeModel model;
        const std::vector<std::string> items = regionItems(meUpdateFileWith(unfit[i]), model);
        REQUIRE(items.size() == 4);
        CHECK(items[3] == "Padding 1F40h 1000h");
        TreeModel secondModel;
        const std::vector<std::string> second = regionItems(meUpdateFileWith(found + unfit[i]), secondModel);
        REQUIRE(second.size() == 5);
        CHECK(second[3] == "WCOD 1F40h 1000h");
        CHECK(second[4] == "Padding 2F40h 1000h");
    }
}

TEST_SUITE_END();

}
