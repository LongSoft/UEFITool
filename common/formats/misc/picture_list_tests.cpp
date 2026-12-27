/* picture_list_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the parser of lists of pictures.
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
#include "picture_list.h"

namespace {

TEST_SUITE_BEGIN("picture_list");

// A lossless WebP picture of 300 x 200 pixels, with a few bytes where the coded ones would be
static std::string webpPicture()
{
    return std::string("RIFF\x18\x00\x00\x00WEBPVP8L\x0B\x00\x00\x00\x2F\x2B\xC1\x31\x10pixels\0", 32);
}

static std::string entry(const UINT8 type, const std::string & data)
{
    std::string size(4, '\0');
    put(size, 0, data.size(), 4);
    return std::string(1, (char)type) + size + data;
}

static UByteArray imageWithSection(const std::string & body, const UINT8 sectionType = EFI_SECTION_RAW)
{
    const std::string file = ffsFile(0x51, EFI_FV_FILETYPE_FREEFORM, ffsSection(sectionType, body));
    return toBytes(ffsVolume(std::vector<std::string>(1, file)));
}

TEST_CASE("The pictures of a list that fills a section are items with the header of their entry")
{
    const std::string pictures[] = { webpPicture(), jpegPicture(), webpPicture() };
    static const UINT8 subtypes[] = { Subtypes::WebpPicture, Subtypes::JpegPicture, Subtypes::WebpPicture };
    static const int COUNT = 3;
    std::string entries;
    for (int i = 0; i < COUNT; i++)
        entries += entry(PICTURE_LIST_PICTURE, pictures[i]);
    const UByteArray image = imageWithSection(entries + entry(PICTURE_LIST_END, ""));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(image).empty());
    REQUIRE(countItems(model, Types::PictureList) == 1);
    const UModelIndex list = firstItem(model, Types::PictureList);
    CHECK(model.type(model.parent(list)) == Types::Section);
    CHECK(model.rowCount(model.parent(list)) == 1);
    CHECK(model.name(list) == UString("Picture list"));
    CHECK(itemTypeToUString(Types::PictureList) == UString("Picture list"));
    CHECK(str(model.info(list)).find("Picture count: 3") != std::string::npos);
    CHECK(model.bodySize(list) == entries.size());
    CHECK(model.tail(list) == toBytes(entry(PICTURE_LIST_END, "")));
    REQUIRE(model.rowCount(list) == COUNT);
    for (int i = 0; i < COUNT; i++) {
        CAPTURE(i);
        const UModelIndex picture = model.index(i, 0, list);
        CHECK(model.type(picture) == Types::Picture);
        CHECK(model.subtype(picture) == subtypes[i]);
        CHECK(model.text(picture) == UString("300 x 200"));
        CHECK(model.header(picture) == toBytes(entry(PICTURE_LIST_PICTURE, pictures[i]).substr(0, 5)));
        CHECK(model.body(picture) == toBytes(pictures[i]));
    }
}

TEST_CASE("A section that isn't a whole list of pictures has none")
{
    const std::string first = entry(PICTURE_LIST_PICTURE, webpPicture());
    const std::string end = entry(PICTURE_LIST_END, "");
    std::string cut = first;
    put(cut, 1, webpPicture().size() + 1, 4); // The entry goes on behind the picture
    std::string beyondData = first + first;
    put(beyondData, first.size() + 1, 0xFFFFFFFF, 4);
    const std::string bodies[] = {
        end,
        first,
        first + end + "x",
        first + first.substr(0, 4),
        first + std::string("\x00\x01\x00\x00\x00", 5),
        first + entry(2, webpPicture()) + end,
        first + entry(2, ""),
        first + entry(PICTURE_LIST_PICTURE, "text") + end,
        first + entry(PICTURE_LIST_PICTURE, "") + end,
        cut + end,
        beyondData + end,
    };
    for (size_t i = 0; i < sizeof(bodies) / sizeof(bodies[0]); i++) {
        CAPTURE(i);
        const UByteArray image = imageWithSection(bodies[i]);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        CHECK(countItems(model, Types::PictureList) == 0);
    }
}

TEST_SUITE_END();

}
