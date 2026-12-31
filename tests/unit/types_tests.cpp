/* types_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Tests of what the parser says about types of items.
 */

#include <string>

#include "../../common/types.h"
#include "unit_tests.h"

namespace {

TEST_SUITE_BEGIN("Types");

static std::string extension(const UINT8 type, const UINT8 subtype)
{
    return std::string(itemFileExtension(type, subtype).toLocal8Bit());
}

TEST_CASE("Files with a picture or a sound have the extension of their kind")
{
    CHECK(extension(Types::Picture, Subtypes::JpegPicture) == ".jpg");
    CHECK(extension(Types::Picture, Subtypes::BmpPicture) == ".bmp");
    CHECK(extension(Types::Picture, Subtypes::PngPicture) == ".png");
    CHECK(extension(Types::Picture, Subtypes::GifPicture) == ".gif");
    CHECK(extension(Types::Picture, Subtypes::PcxPicture) == ".pcx");
    CHECK(extension(Types::Picture, Subtypes::TgaPicture) == ".tga");
    CHECK(extension(Types::Picture, Subtypes::WebpPicture) == ".webp");
    CHECK(extension(Types::Sound, 0) == ".wav");
}

TEST_CASE("No other item gets an extension, as other programs open the files that have one")
{
    for (int type = 0; type <= 0xFF; type++) {
        for (int subtype = 0; subtype <= 0xFF; subtype++) {
            const std::string found = extension((UINT8)type, (UINT8)subtype);
            const bool isPicture =
                type == Types::Picture && !itemSubtypeToUString((UINT8)type, (UINT8)subtype).isEmpty();
            const bool isSound = type == Types::Sound;
            CAPTURE(type);
            CAPTURE(subtype);
            CHECK(found.empty() == !(isPicture || isSound));
        }
    }
}

TEST_SUITE_END();

} // namespace
