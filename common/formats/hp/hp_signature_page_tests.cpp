/* hp_signature_page_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the parser of HP's signature pages.
 */

#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffsparser.h"
#include "../../parserinvariants.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "hp_signature_page.h"

namespace {

TEST_SUITE_BEGIN("hp_signature_page");

TEST_CASE("HP's page with the signatures of the main volume is found")
{
    std::string page("$FVMNSIG\0\0\0\0\0\0\0\0", 16);
    page += std::string(0x100, '\x5A');
    std::string second = page + "SECURE_HP_SIGNATURE";
    second.resize(0x131, '\0');
    second += std::string(0x100, '\x5B') + std::string("\0SIG_END", 8);
    page.resize(0x1000, '\xFF');
    second.resize(0x1000, '\xFF');
    std::string other = page;
    other[0x800] = '\0';
    const std::string pages[] = { page, second, other };
    for (int i = 0; i < 3; i++) {
        CAPTURE(i);
        TreeModel model;
        FfsParser parser(&model);
        const UByteArray image = toBytes(ffsVolume(std::vector<std::string>())
                                         + std::string(0x20, '\x11')
                                         + pages[i]
                                         + std::string(0x40, '\x22'));
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        const UModelIndex item = firstItem(model, Types::HpSignaturePage);
        REQUIRE(item.isValid() == (i != 2));
        if (i == 2)
            continue;
        CHECK(str(model.name(item)) == "HP $FVMNSIG page");
        CHECK(model.fullSize(item) == 0x1000);
        const char* signaturesLine = i == 0 ? "Signatures: 1" : "Signatures: 2";
        CHECK(str(model.info(item)).find(signaturesLine) != std::string::npos);
    }
}

TEST_SUITE_END();

}
