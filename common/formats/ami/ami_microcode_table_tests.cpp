/* ami_microcode_table_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the parser of the table at the end of AMI's microcode files.
 */

#include <string>
#include <utility>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffsparser.h"
#include "../../parserinvariants.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "../uefi/uefi_file.h"
#include "ami_microcode_table.h"

namespace {

TEST_SUITE_BEGIN("ami_microcode_table");

static std::string microcodeTable(const UINT8 flags, const UINT32 alignment)
{
    std::string table = std::string("MPDT") + std::string(12, '\0');
    table[5] = (char)flags;
    put(table, 8, alignment, 4);
    put(table, 14, table.size(), 2);
    return table;
}

TEST_CASE("The table at the end of AMI's microcode file is an item behind the updates and the free space")
{
    const struct {
        std::string table;
        const char* info;
    } cases[] = {
        { microcodeTable(1, 0x10),
          "\nRevision: 0\nFlags: 01h (boot block)\nCPU vendor: 0h (Intel)\nMicrocode alignment: 10h" },
        { microcodeTable(0, 0x3A000),
          "\nRevision: 0\nFlags: 00h (none)\nCPU vendor: 0h (Intel)\nMicrocode alignment: 3A000h" },
    };
    for (size_t i = 0; i < 2; i++) {
        CAPTURE(i);
        const std::string body = microcodeUpdate(0x3D0, 0x400) + std::string(0x100, '\xFF') + cases[i].table;
        const std::vector<std::string> files(1, ffsFile(0x47, EFI_FV_FILETYPE_RAW, body));
        const UByteArray image = toBytes(topVolume(files));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        REQUIRE(countItems(model, Types::AmiMicrocodeTable) == 1);
        const UModelIndex item = firstItem(model, Types::AmiMicrocodeTable);
        CHECK(str(model.name(item)) == "Microcode patch description table");
        CHECK(str(model.info(item)).find(cases[i].info) != std::string::npos);
        CHECK(model.headerSize(item) == 0x10);
        CHECK(model.fullSize(item) == 0x10);
        REQUIRE(model.rowCount(item.parent()) == 3);
        CHECK(model.type(model.index(0, 0, item.parent())) == Types::IntelMicrocode);
        CHECK(model.type(model.index(1, 0, item.parent())) == Types::Padding);
        CHECK(item.row() == 2);
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("Other data with the signature of AMI's microcode table is none")
{
    // The revision, the reserved bytes and the size, then a table that is cut short
    const size_t offsets[] = { 4, 7, 12, 13, 14, 15 };
    std::vector<std::string> others;
    for (size_t i = 0; i < sizeof(offsets) / sizeof(offsets[0]); i++) {
        std::string other = microcodeTable(0, 0x10);
        other[offsets[i]] = (char)(other[offsets[i]] + 1);
        others.push_back(other);
    }
    for (size_t i = 0; i < others.size(); i++) {
        CAPTURE(i);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(componentImage(others[i])) == U_SUCCESS);
        CHECK(countItems(model, Types::AmiMicrocodeTable) == 0);
    }
    const std::string cut = std::string(16, '\x3C') + microcodeTable(0, 0x10).substr(0, 15);
    TreeModel model;
    FfsParser parser(&model);
    const std::vector<std::string> files(1, ffsFile(0x47, EFI_FV_FILETYPE_RAW, cut));
    REQUIRE(parser.parse(toBytes(topVolume(files))) == U_SUCCESS);
    CHECK(countItems(model, Types::AmiMicrocodeTable) == 0);
}

TEST_SUITE_END();

}
