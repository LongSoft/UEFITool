/* dell_sist_block_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the parser of Dell's SIST blocks.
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
#include "dell_signature.h"
#include "dell_sist_block.h"

namespace {

TEST_SUITE_BEGIN("dell_sist_block");

TEST_CASE("Dell's SIST block is an item of its volume, and only version 1 of it has a signature that is verified")
{
    std::string block("SIST\x02\0\0\0\x10\x08\0\0", 12);
    block += std::string(0x804, '\x77');
    block = std::string(0x40, '\xA5') + block + std::string(0x1000 - block.size(), '\0');
    std::string first = block;
    put(first, 0x44, 1, 4);
    std::string third = block;
    put(third, 0x44, 3, 4);
    const std::string notBlank = block.substr(0, block.size() - 1) + "x";

    const struct {
        std::string block;
        const char* info; // NULL when there is no item
    } cases[] = {
        { block,
          "Version: 2\nData size: 810h (2064)\nSignature: not verified, how version 2 is signed isn't known\n" },
        { third,
          "Version: 3\nData size: 810h (2064)\nSignature: not verified, how version 3 is signed isn't known\n" },
        { first, "Version: 1\nData size: 810h (2064)\nSignature: invalid\n" },
        { notBlank, NULL },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const std::vector<std::pair<UINT32, std::string>> blocks(1, std::make_pair(0xFC0, cases[i].block));
        const UByteArray image = toBytes(dellVolume(blocks));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        const bool found = cases[i].info != NULL;
        CHECK(unknownVolumeData(parser) == !found);
        const UModelIndex index = firstItem(model, Types::DellSistBlock);
        REQUIRE(index.isValid() == found);
        if (!found)
            continue;
        CHECK_FALSE(hasMessage(parser, "File header parsing failed"));
        CHECK(hasMessage(parser, "Signature of the Dell SIST block is invalid") == (cases[i].block == first));
        CHECK(model.name(index) == UString("Dell SIST block"));
        CHECK(model.base(index) == 0xFC0);
        CHECK(model.fullSize(index) == cases[i].block.size());
        CHECK(str(model.info(index)).find(cases[i].info) != std::string::npos);
        const std::vector<INTEGRITY_RECORD> integrity = integrityOf(model, index);
        REQUIRE(integrity.empty() == (cases[i].block != first));
        if (integrity.empty())
            continue;
        CHECK(integrity[0].mechanism == IntegrityMechanisms::DellSignature);
        CHECK(integrity[0].offset == 0xFC0 + DELL_SIGNATURE_SIZE);
        CHECK(integrity[0].size == first.size() - DELL_SIGNATURE_SIZE);
        CHECK(isCoveredBySignature(model, index, 0, DELL_SIGNATURE_SIZE, IntegrityResults::Invalid));
    }
}

TEST_SUITE_END();

}
