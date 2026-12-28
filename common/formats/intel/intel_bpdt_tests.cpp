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
        CHECK(messagePosition(parser, BpdtMessages::StoreSizeInvalid) >= 0);
    }
}

TEST_SUITE_END();

}
