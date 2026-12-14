/* insyde_blocks_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the parser of Insyde's blocks.
 */

#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffsparser.h"
#include "../../parserinvariants.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "insyde_blocks.h"

TEST_SUITE_BEGIN("insyde_blocks");

TEST_CASE("Insyde's blocks at the end of a volume are items of the volume")
{
    const std::string random = std::string(0x80, '\xA5') + std::string(0x80, '\x5A');
    const std::string hs2 = std::string("$HS2")
        + std::string(12, '\0')
        + std::string("\xEE\x8C\xF1\x9E\xF2\xD6\x56\x41\xB6\xC6\xEE\x98\x92\x76\x83\xC8", 16)
        + random;
    const std::string hcs = std::string("$HCS\x35\xA2\x29\xB2", 8) + std::string(8, '\0');
    const std::string hss = std::string("$HSS") + std::string(28, '\0') + random;
    const UByteArray image = volumeEndingWith(hs2 + hcs + hss, 0);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK_FALSE(unknownVolumeData(parser));
    CHECK(ParserInvariants(&model).verify(image).empty());
    CHECK(countItems(model, Types::Padding) == 0);
    REQUIRE(countItems(model, Types::VendorData) == 3);
    const UModelIndex first = firstItem(model, Types::VendorData);
    const UModelIndex volume = model.parent(first);
    REQUIRE(model.type(volume) == Types::Volume);
    const struct {
        const char* name;
        UINT32 size;
    } expected[] = { { "Insyde $HS2 block", 0x120 },
                     { "Insyde $HCS block", 0x10 },
                     { "Insyde $HSS block", 0x120 } };
    for (int i = 0; i < 3; i++) {
        CAPTURE(i);
        const UModelIndex index = model.index(model.rowCount(volume) - 3 + i, 0, volume);
        CHECK(model.subtype(index) == Subtypes::InsydeVendorData);
        CHECK(model.name(index) == UString(expected[i].name));
        CHECK(model.fullSize(index) == expected[i].size);
    }
    CHECK(str(model.info(first)).find("GUID: 9EF18CEE-D6F2-4156-B6C6-EE98927683C8\n") != std::string::npos);
}


TEST_SUITE_END();
