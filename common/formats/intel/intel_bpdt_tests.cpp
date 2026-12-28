/* intel_bpdt_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the parser of boot partition descriptor tables (BPDT).
 */

#include <cstddef>
#include <cstring>
#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffsparser.h"
#include "../../messages.h"
#include "../../parserinvariants.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "intel_bpdt.h"
#include "intel_cse_extension.h"
#include "intel_me_manifest.h"

namespace {

TEST_SUITE_BEGIN("intel_bpdt");

TEST_CASE("The instance ID of a PCOD or DCOD partition of a BPDT is its Text, others have none")
{
    const struct {
        UINT32 type;
        const char* code;
        const char* name;
        const char* text;
    } cases[] = {
        { BPDT_ENTRY_TYPE_PCOD, "PCOD", "PCOD", "Instance 8102h" },
        { BPDT_ENTRY_TYPE_DCOD, "DCOD", "DCOD", "Instance 8102h" },
        { BPDT_ENTRY_TYPE_NFTP, "NFTP", "Main", "" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string code = codePartition(cases[i].code, 2, CPD_EXT_TYPE_IFWI_PARTITION_MANIFEST, 0x1000, 0x1000);
        put(code,
            0x40 + sizeof(CPD_MANIFEST_HEADER) + 0x10 + offsetof(CPD_EXT_IFWI_PARTITION_MANIFEST, InstanceId),
            0x8102, 4);
        std::string file = meRegionFile(std::string(0x10, '\xFF'), 0x20).substr(0, 0x1000) + bpdtPartition(code);
        file.replace(0x30, 4, "EPP1");
        put(file, 0x3C, 0x2000, 4);
        put(file, 0x1018, cases[i].type, 4);
        TreeModel model;
        REQUIRE(regionItems(file, model).size() == 3);
        const UModelIndex epp = model.index(2, 0, model.index(0, 0));
        REQUIRE(model.rowCount(epp) == 3);
        const UModelIndex partition = model.index(2, 0, epp);
        CHECK(str(model.name(partition)) == cases[i].name);
        CHECK(str(model.text(partition)) == cases[i].text);
        CHECK((str(model.info(partition)).find("\nInstance ID: 8102h") != std::string::npos) == (i < 2));
    }
}

TEST_CASE("A partition of a BPDT ends with its contents, and the blank rest of its space is a padding behind it")
{
    const std::string code = codePartition("NFTP", 2, CPD_EXT_TYPE_IFWI_PARTITION_MANIFEST, 0x800, 0x800);
    for (int i = 0; i < 3; i++) {
        CAPTURE(i);
        std::string file = meRegionFile(std::string(0x10, '\xFF'), 0x20).substr(0, 0x1000)
            + bpdtPartition(padTo(code, 0x1000, '\xFF'));
        file.replace(0x30, 4, "EPP1");
        put(file, 0x3C, 0x2000, 4);
        // Each part of a split partition keeps its size, as its contents go on in the other one
        file[0x101A] = (char)i;
        TreeModel model;
        REQUIRE(regionItems(file, model).size() == 3);
        const UModelIndex epp = model.index(2, 0, model.index(0, 0));
        const bool isSplit = i > 0;
        const int children = isSplit ? 3 : 4;
        const UINT32 size = isSplit ? 0x1000 : 0x800;
        REQUIRE(model.rowCount(epp) == children);
        const UModelIndex partition = model.index(2, 0, epp);
        CHECK(model.type(partition) == Types::BpdtPartition);
        CHECK(model.fullSize(partition) == size);
        const std::string info = str(model.info(partition));
        CHECK((info.find("\nReserved size: 1000h (4096)") != std::string::npos) == !isSplit);
        if (isSplit)
            continue;
        const UModelIndex padding = model.index(3, 0, epp);
        CHECK(model.type(padding) == Types::Padding);
        CHECK(model.subtype(padding) == Subtypes::OnePadding);
        CHECK(model.offset(padding) == 0x1800);
        CHECK(model.fullSize(padding) == 0x800);
    }
}

TEST_CASE("A wrong checksum of a BPDT of version 2 is an error, and the one of version 1 is only shown")
{
    const std::string code = codePartition("NFTP", 2, CPD_EXT_TYPE_IFWI_PARTITION_MANIFEST, 0x1000, 0x1000);
    const struct {
        UINT8 version;
        UINT32 change;
        const char* info;
        bool isError;
    } cases[] = {
        { BPDT_HEADER_VERSION_2, 0, "h, valid\n", false },
        { BPDT_HEADER_VERSION_2, 1, "h, invalid, should be ", true },
        { BPDT_HEADER_VERSION_1, 1, "h\n", false },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string table = bpdtPartition(code);
        table[offsetof(BPDT_HEADER, HeaderVersion)] = (char)cases[i].version;
        table[offsetof(BPDT_HEADER, Checksum)] ^= (char)cases[i].change;
        std::string file = meRegionFile(std::string(0x10, '\xFF'), 0x20).substr(0, 0x1000) + table;
        file.replace(0x30, 4, "EPP1");
        put(file, 0x3C, table.size(), 4);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(file)) == U_SUCCESS);
        const UModelIndex index = firstItem(model, Types::BpdtStore);
        const std::string info = str(model.info(index));
        const size_t checksum = info.find("\nChecksum: ");
        REQUIRE(checksum != std::string::npos);
        // Behind the label and the 8 digits
        CHECK(info.compare(checksum + 11 + 8, strlen(cases[i].info), cases[i].info) == 0);
        const std::string text = "BPDT partition table checksum is invalid";
        CHECK(countMessages(parser, text, index) == (size_t)cases[i].isError);
        if (cases[i].isError)
            CHECK(messageLevel(parser, text) == MessageLevels::Error);
    }
}

TEST_CASE("The blank rest of a BPDT partition and the gap up to the next one are one padding")
{
    const std::string code = codePartition("NFTP", 2, CPD_EXT_TYPE_IFWI_PARTITION_MANIFEST, 0x800, 0x800);
    std::string table = bpdtPartition(padTo(code, 0x1000, '\xFF'));
    const size_t entry = sizeof(BPDT_HEADER) + sizeof(BPDT_ENTRY);
    put(table, offsetof(BPDT_HEADER, NumEntries), 2, 2);
    put(table, entry, BPDT_ENTRY_TYPE_ISHC, 4);
    put(table, entry + 4, 0x3000, 4);
    put(table, entry + 8, 0x800, 4);
    table +=
        std::string(0x1000, '\xFF') + codePartition("ISHC", 2, CPD_EXT_TYPE_IFWI_PARTITION_MANIFEST, 0x800, 0x800);
    std::string file = meRegionFile(std::string(0x10, '\xFF'), 0x20).substr(0, 0x1000) + table;
    file.replace(0x30, 4, "EPP1");
    put(file, 0x3C, table.size(), 4);
    TreeModel model;
    REQUIRE(regionItems(file, model).size() == 3);
    const std::vector<std::string> items = childItems(model, model.index(2, 0, model.index(0, 0)));
    REQUIRE(items.size() == 5);
    CHECK(items[2] == "Main 1000h 800h");
    CHECK(items[3] == "Padding 1800h 1800h");
    CHECK(items[4].find(" 3000h 800h") != std::string::npos);
}

TEST_CASE("A table in a raw area whose partition ends past the data is no BPDT there, also when its end wraps")
{
    // The one partition of the table runs past the 2000h bytes of data, at 1000h and at FFFFF000h, where its end
    // fits only when the offset and the size are added in 32 bits
    const UINT32 offsets[] = { 0x1000, 0xFFFFF000 };
    const char* const ends[] = { "3000h", "100001000h" };
    for (size_t i = 0; i < 2; i++) {
        CAPTURE(i);
        std::string data = splitBootPartition(std::string(0x1000, 'x'), 0);
        put(data, 0x1C, offsets[i], 4);
        put(data, 0x20, 0x2000, 4);
        TreeModel model;
        FfsParser parser(&model);
        // Data with nothing in it is not found to be an image
        (void)parser.parse(toBytes(data));
        CHECK(countItems(model, Types::BpdtStore) == 0);
        const int position = messagePosition(parser, BpdtMessages::StoreSizeInvalid);
        REQUIRE(position >= 0);
        CHECK(str(parser.getMessages()[position].text)
              == std::string("BPDT has an invalid size: its partitions end at ")
                  + ends[i]
                  + ", and 2000h bytes are left");
    }
}

// An ME region file whose partition EPP1 has a BPDT with one entry of a type
static std::string bpdtFile(const std::string & partition, const UINT32 type)
{
    std::string file = meRegionFile(std::string(0x10, '\xFF'), 0x20).substr(0, 0x1000) + bpdtPartition(partition);
    file.replace(0x30, 4, "EPP1");
    put(file, 0x3C, 0x1000 + partition.size(), 4);
    put(file, 0x1018, type, 4);
    putBpdtChecksum(file, 0x1000);
    return file;
}

TEST_CASE("A secondary BPDT is parsed as what its signature says")
{
    // The offsets of a secondary BPDT count from the table that lists it
    std::string secondary = bpdtPartition(std::string(0x1000, 's'));
    put(secondary, sizeof(BPDT_HEADER) + offsetof(BPDT_ENTRY, Offset), 0x2000, 4);
    putBpdtChecksum(secondary, 0);
    const std::string code = codePartition("NFTP", 2, CPD_EXT_TYPE_USER_INFO, 0x1000, 0x1000);
    const struct {
        std::string partition;
        int tables;
        int directories;
    } cases[] = {
        { secondary, 2, 0 },
        { code, 1, 1 },
        { std::string(0x1000, 'x'), 1, 0 },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const UByteArray image = toBytes(bpdtFile(cases[i].partition, BPDT_ENTRY_TYPE_S_BPDT));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(countItems(model, Types::BpdtStore) == cases[i].tables);
        CHECK(countItems(model, Types::CpdStore) == cases[i].directories);
        CHECK(ParserInvariants(&model).verify(image).empty());
        CHECK_FALSE(hasMessage(parser, "BPDT"));
    }
}

TEST_CASE("A partition with a BPDT of too many entries, or that ends in the table, has no items")
{
    // The table ends at C18h with 100h entries, and at 24h with one
    const struct {
        UINT32 entries;
        size_t size; // Of the partition
        const char* messages;
    } cases[] = {
        { BPDT_MAX_ENTRIES, 0xC18, "" },
        { BPDT_MAX_ENTRIES, 0xC17, "BPDT-004 error\n" },
        { 1, 0x24, "" },
        { 1, 0x23, "BPDT-004 error\n" },
        { 0, 0x24, "" },
        { BPDT_MAX_ENTRIES + 1, 0xC24, "BPDT-003 error\n" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        // No entry leads to a partition
        std::string table(cases[i].size, '\0');
        put(table, offsetof(BPDT_HEADER, Signature), BPDT_GREEN_SIGNATURE, 4);
        put(table, offsetof(BPDT_HEADER, NumEntries), cases[i].entries, 2);
        put(table, offsetof(BPDT_HEADER, HeaderVersion), BPDT_HEADER_VERSION_1, 1);
        std::string file = meRegionFile(std::string(0x10, '\xFF'), 0x20);
        file.replace(0x30, 4, "EPP1");
        put(file, 0x3C, table.size(), 4);
        file.replace(0x1000, table.size(), table);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(file)) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(toBytes(file)).empty());
        const UModelIndex partition = firstItem(model, Types::FptPartition);
        REQUIRE(partition.isValid());
        CHECK(model.fullSize(partition) == table.size());
        CHECK(messagesAbout(parser, partition) == cases[i].messages);
        const bool isRead = cases[i].messages[0] == '\0';
        CHECK((model.rowCount(partition) > 0) == isRead);
        const int entries = isRead ? (int)cases[i].entries : 0;
        CHECK(countItems(model, Types::BpdtEntry) == entries);
    }
}

TEST_CASE("A partition where the BPDT, another one or no data is, is left out with a message")
{
    // The table ends at 30h, the first partition is at 1000h to 2000h, and the region ends at 3000h
    const struct {
        UINT32 offset;
        UINT32 size;
        const char* messages; // About the entry
    } cases[] = {
        { 0x2F, 0x100, "BPDT-005 error\n" },
        { 0x30, 0x100, "" },
        { 0x3000, 1, "BPDT-006 error\n" },
        { 0x2FFF, 1, "" },
        { 0x1800, 0x800, "BPDT-008 warning\n" },
        { 0x1800, 0x801, "BPDT-009 error\n" },
        { 0x2000, 0x801, "" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string file = bpdtFile(std::string(0x1000, 'a') + std::string(0x1000, 'b'), BPDT_ENTRY_TYPE_NFTP);
        const size_t first = 0x1000 + sizeof(BPDT_HEADER);
        const size_t second = first + sizeof(BPDT_ENTRY);
        put(file, 0x1000 + offsetof(BPDT_HEADER, NumEntries), 2, 2);
        put(file, first + offsetof(BPDT_ENTRY, Size), 0x1000, 4);
        put(file, second, BPDT_ENTRY_TYPE_ISHC, 4);
        put(file, second + offsetof(BPDT_ENTRY, Offset), cases[i].offset, 4);
        put(file, second + offsetof(BPDT_ENTRY, Size), cases[i].size, 4);
        putBpdtChecksum(file, 0x1000);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(file)) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(toBytes(file)).empty());
        const UModelIndex table = firstItem(model, Types::BpdtStore);
        REQUIRE(model.rowCount(table) == 2);
        CHECK(messagesAbout(parser, model.index(0, 0, table)) == "");
        CHECK(messagesAbout(parser, model.index(1, 0, table)) == cases[i].messages);
        const int partitions = cases[i].messages[0] == '\0' ? 2 : 1;
        CHECK(countItems(model, Types::BpdtPartition) == partitions);
        // The other partition stays as it is
        const UModelIndex main = model.findByBase(0x2000);
        CHECK(model.type(main) == Types::BpdtPartition);
        CHECK(str(model.name(main)) == "Main");
        CHECK(model.fullSize(main) == 0x1000);
    }
}

TEST_CASE("A BPDT has 100h entries at most, wherever it is")
{
    for (UINT32 count = BPDT_MAX_ENTRIES; count <= BPDT_MAX_ENTRIES + 1; count++) {
        CAPTURE(count);
        // All entries but the first one lead nowhere
        std::string data = splitBootPartition(std::string(0x1000, 'x'), 0);
        const size_t used = sizeof(BPDT_HEADER) + sizeof(BPDT_ENTRY);
        data.insert(used, std::string(0x1000 * 2, '\0'));
        put(data, offsetof(BPDT_HEADER, NumEntries), count, 2);
        put(data, sizeof(BPDT_HEADER) + offsetof(BPDT_ENTRY, Offset), 0x3000, 4);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(data + ffsVolume(std::vector<std::string>()))) == U_SUCCESS);
        // The region that the table and its partitions are in is one, too
        const int stores = count == BPDT_MAX_ENTRIES ? 2 : 0;
        const int entries = count == BPDT_MAX_ENTRIES ? BPDT_MAX_ENTRIES : 0;
        CHECK(countItems(model, Types::BpdtStore) == stores);
        CHECK(countItems(model, Types::BpdtEntry) == entries);
        CHECK_FALSE(hasMessage(parser, "BPDT"));
    }
}

TEST_CASE("A BPDT in a raw area whose partitions end in front of the end of its table is an error")
{
    // The one partition ends in front of the end of the table, or right there
    const UINT32 tableSize = sizeof(BPDT_HEADER) + sizeof(BPDT_ENTRY);
    for (UINT32 size = tableSize - 1; size <= tableSize; size++) {
        CAPTURE(size);
        std::string table = bpdtPartition("").substr(0, tableSize);
        put(table, offsetof(BPDT_HEADER, HeaderVersion), BPDT_HEADER_VERSION_1, 1);
        put(table, sizeof(BPDT_HEADER) + offsetof(BPDT_ENTRY, Offset), 1, 4);
        put(table, sizeof(BPDT_HEADER) + offsetof(BPDT_ENTRY, Size), size - 1, 4);
        const UByteArray image = toBytes(ffsVolume(std::vector<std::string>()) + table + std::string(0x40, 'x'));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        const UModelIndex store = firstItem(model, Types::BpdtStore);
        REQUIRE(store.isValid());
        CHECK(model.fullSize(store) == size);
        const bool isCut = size < tableSize;
        CHECK(itemsWithMessage(parser, RawAreaMessages::BpdtStoreFailed)
              == std::vector<UModelIndex>((size_t)isCut, model.index(0, 0)));
        CHECK((model.rowCount(store) == 0) == isCut);
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_SUITE_END();

}
