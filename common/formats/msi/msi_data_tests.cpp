/* msi_data_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of MSI's data in PE32 sections.
 */

#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffsparser.h"
#include "../../parserinvariants.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "../uefi/uefi_file.h"
#include "../uefi/uefi_section.h"
#include "msi_data.h"

namespace {

TEST_SUITE_BEGIN("msi_data");

TEST_CASE("A PE32 section with MSI's data or a picture says what it holds")
{
    // A 2 x 2 picture of 24 bits per pixel
    std::string bmp = std::string("BM\x46\0\0\0\0\0\0\0\x36\0\0\0\x28\0\0\0\x02\0\0\0\x02\0\0\0\x01\0\x18\0", 30);
    bmp += std::string(4, '\0') + std::string("\x10\0\0\0", 4) + std::string(16, '\0') + std::string(16, '\x55');
    REQUIRE(bmp.size() == 0x46);
    std::string pack("$MsI$\x02\0", 7);
    for (int i = 1; i <= 2; i++)
        pack += std::string(1, (char)i) + std::string("\0\x46\0\0\0", 5) + bmp;
    const std::string board =
        std::string("$MsI$\x13\x03\x29\x22\x59\x51\x36\0ms7788-0A\0", 23) + std::string(0x40, '\xFF');
    const struct {
        std::string body;
        const char* text;
        const char* info;
    } cases[] = { { pack, "MSI picture pack", "\nPictures: 2\n" },
                  { board, "MSI board data", "\nBoard: ms7788-0A\n" },
                  { bmp, "BMP picture", "\nDimensions: 2 x 2\nBits per pixel: 24\n" },
                  // A pack with bytes behind its last picture, one that ends early, and a board without a name
                  { pack + "x", "", "\nDOS signature: 4D24h, invalid\n" },
                  { pack.substr(0, pack.size() - 1), "", "\nDOS signature: 4D24h, invalid\n" },
                  { std::string("$MsI$\x13\x03\x29\x22\x59\x51\x36\0", 13) + std::string(0x40, '\xFF'), "",
                    "\nDOS signature: 4D24h, invalid\n" },
                  { bmp + "x", "", "\nDOS signature: 4D42h, invalid\n" } };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const bool known = cases[i].text[0] != '\0';
        std::vector<std::string> files(
            1, ffsFile(0x41, EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_PE32, cases[i].body)));
        const UByteArray image = toBytes(ffsVolume(files));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        const UModelIndex section = firstItem(model, Types::Section);
        REQUIRE(section.isValid());
        CHECK(model.text(section) == UString(cases[i].text));
        CHECK((str(model.info(section)) + "\n").find(cases[i].info) != std::string::npos);
        CHECK(hasMessage(parser, "PE32 image with invalid DOS signature") == !known);
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_SUITE_END();

}
