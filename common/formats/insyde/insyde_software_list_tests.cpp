/* insyde_software_list_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the parser of Insyde's software list.
 */

#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffsparser.h"
#include "../../parsercontext.h"
#include "../../parserinvariants.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "insyde_software_list.h"

namespace {

TEST_SUITE_BEGIN("insyde_software_list");

TEST_CASE("Insyde's software list shows its product and has the unpacked list in it")
{
    // "software list " eight times
    const std::string packed("\x5D\x00\x00\x80\x00\x70\x00\x00\x00\x00\x00\x00\x00\x00\x39\x9B\xC8\xF7\xBA"
                             "\xD8\xE1\xBC\xE2\x13\x95\xC4\xE8\xA3\xB1\x46\x80\x2E\xC9\x50\xFF\xFF\xFC\xA8"
                             "\xF0\x00",
                             40);
    std::string header("H2O_SBOM\0\0\x01\0", 12);
    header += std::string("\xAE\xDB\x68\xEB\xEF\x3A\x77\x50\x92\xAE\x90\x16\xD1\xF0\xC8\x56", 16);
    header += std::string("\x07Insyde\0\x05"
                          "Dell\0\x07"
                          "1.13.1\0",
                          22);
    header += std::string("\x53\x42\x4F\x4D\xD6\xBA\x2E\xAC\xA3\xE6\x7A\x52\xAA\xEE\x3B\xAF", 16);
    header += std::string("\x03\x19\0\0\0\0\0\x01\x02", 9);
    put(header, 8, header.size(), 2);
    put(header, header.size() - 6, packed.size(), 4);

    // It isn't unpacked once an image has unpacked to too much
    TreeModel fullModel;
    ParserContext context(&fullModel);
    context.reset(UByteArray(0x100, '\xFF'));
    context.unpackingStopped = true;
    REQUIRE(parseInsydeSoftwareList(context, toBytes(header + packed), 0, UModelIndex()) == U_SUCCESS);
    CHECK(str(fullModel.info(fullModel.index(0, 0))).find("Uncompressed size") == std::string::npos);
    CHECK_FALSE(fullModel.compressed(fullModel.index(0, 0)));
    CHECK(context.getMessages().empty());

    for (int i = 0; i < 4; i++) {
        CAPTURE(i);
        std::string list = header + packed;
        if (i == 1) // Damaged data
            list.replace(header.size() + 13, 8, std::string(8, '\xFF'));
        if (i == 2) // The header's size isn't that of its fields
            list[8] = (char)(header.size() + 1);
        if (i == 3) // No uSWID header behind the texts
            list[header.size() - 25] = 'x';
        const UByteArray image = imageWithControllerFirmware("data" + list + "data");
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        const int lists = i < 2 ? 1 : 0;
        REQUIRE(countItems(model, Types::InsydeSoftwareList) == lists);
        CHECK(hasMessage(parser, "Insyde software list can't be unpacked") == (i == 1));
        if (i >= 2)
            continue;
        const UModelIndex index = firstItem(model, Types::InsydeSoftwareList);
        CHECK(model.name(index) == UString("Insyde software list"));
        CHECK(model.text(index) == UString("1.13.1"));
        CHECK(model.header(index).size() == (int)header.size());
        CHECK(model.fullSize(index) == list.size());
        CHECK(str(model.info(index))
                  .find("Vendor: Insyde\nProduct: Dell\nVersion: 1.13.1\n"
                        "GUID: EB68DBAE-3AEF-5077-92AE-9016D1F0C856\nuSWID version: 3\n"
                        "Compression algorithm: LZMA\n")
              != std::string::npos);
        if (i == 1) {
            CHECK(model.uncompressedData(index).size() == 0);
            CHECK(model.rowCount(index) == 0);
            continue;
        }
        CHECK(model.uncompressedData(index).size() == 112);
        REQUIRE(model.rowCount(index) == 1);
        const UModelIndex child = model.index(0, 0, index);
        CHECK(model.type(child) == Types::Padding);
        CHECK(model.body(child) == model.uncompressedData(index));
        CHECK(model.body(child).left(14) == toBytes("software list "));
    }
}

TEST_SUITE_END();

}
