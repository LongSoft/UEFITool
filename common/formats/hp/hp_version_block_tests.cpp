/* hp_version_block_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the parser of HP's version block.
 */

#include <cstring>
#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffsparser.h"
#include "../../parserinvariants.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "hp_version_block.h"

namespace {

TEST_SUITE_BEGIN("hp_version_block");

TEST_CASE("HP's block at the end of a volume shows the board and the version")
{
    for (int i = 0; i < 2; i++) {
        CAPTURE(i);
        const std::string block = std::string("$SIG0F.0A68PVI") + std::string(14, '\0') + std::string(4, '\xFF');
        // Some volumes have a signature in front of it
        const size_t signatureSize = i == 0 ? 0 : 0x100;
        const UByteArray image = volumeEndingWith(std::string(signatureSize, '\xA5') + block, 0);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK_FALSE(unknownVolumeData(parser));
        CHECK(ParserInvariants(&model).verify(image).empty());
        CHECK(countItems(model, Types::Padding) == i);
        REQUIRE(countItems(model, Types::HpVersionBlock) == 1);
        const UModelIndex index = firstItem(model, Types::HpVersionBlock);
        CHECK(model.type(model.parent(index)) == Types::Volume);
        CHECK(model.name(index) == UString("HP version block"));
        CHECK(model.text(index) == UString("0F.0A"));
        CHECK(model.fullSize(index) == 0x20);
        CHECK(str(model.info(index)).find("Version: 0F.0A\nBoard ID: 68PVI\n") != std::string::npos);
    }
}

TEST_CASE("HP's version block holds a checksum that makes the words of its volume up to its end sum to zero")
{
    const std::string block = std::string("$SIG0F.0A68PVI") + std::string(18, '\0');
    const UByteArray blank = volumeEndingWith(block, 0);
    std::string volume(blank.constData(), (size_t)blank.size());
    UINT32 sum = 0;
    for (size_t offset = 0; offset < volume.size(); offset += sizeof(UINT32)) {
        LE_UINT32 word = 0;
        memcpy(&word, volume.data() + offset, sizeof(word));
        sum += word;
    }
    const UINT32 checksum = 0U - sum;
    const struct {
        UINT32 stored;
        std::string line;
        bool message;
    } cases[] = {
        { checksum, str(usprintf("Checksum: %08Xh, valid\n", checksum)), false },
        { checksum + 1, str(usprintf("Checksum: %08Xh, invalid, should be %08Xh\n", checksum + 1, checksum)),
          true },
        { 0xFFFFFFFF, "Checksum: not set\n", false },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        put(volume, (UINT32)volume.size() - sizeof(UINT32), cases[i].stored, sizeof(UINT32));
        const UByteArray image = toBytes(volume);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        REQUIRE(countItems(model, Types::HpVersionBlock) == 1);
        const std::string info = str(model.info(firstItem(model, Types::HpVersionBlock))) + "\n";
        CHECK(info.find("Board ID: 68PVI\n" + cases[i].line) != std::string::npos);
        CHECK(hasMessage(parser, "Checksum of the HP version block is invalid") == cases[i].message);
    }
}

TEST_SUITE_END();

}
