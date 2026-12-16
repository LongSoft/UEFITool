/* pictures_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the parser of pictures.
 */

#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffs.h"
#include "../../ffsparser.h"
#include "../../parserinvariants.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "pictures.h"

TEST_SUITE_BEGIN("pictures");

TEST_CASE("A JPEG picture in a raw area is an item that ends with its last marker")
{
    const std::string picture = jpegPicture();
    const std::string cut = picture.substr(0, picture.size() - 2);
    const struct {
        std::string area;
        UINT32 base; // of the picture
    } cases[] = { { "data" + picture + "data", 4 },
                  { cut + picture, (UINT32)cut.size() }, // The first one has no end
                  { cut + std::string(0x10, '\0') + std::string("\xFF\xF0"), 0 },
                  { std::string("\xFF\xD8\xFF\xE0\x00\x02\xFF\xD9", 8), 0 } }; // Nothing in it
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const UByteArray image = imageWithControllerFirmware(cases[i].area);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        REQUIRE(countItems(model, Types::Picture) == (i < 2 ? 1 : 0));
        if (i >= 2)
            continue;
        const UModelIndex index = firstItem(model, Types::Picture);
        CHECK(model.subtype(index) == Subtypes::JpegPicture);
        CHECK(model.name(index) == UString("JPEG picture"));
        CHECK(model.text(index) == UString("300 x 200"));
        CHECK(model.base(index) == cases[i].base);
        CHECK(model.fullSize(index) == picture.size());
        CHECK(str(model.info(index)).find("Dimensions: 300 x 200\n") != std::string::npos);
    }
}

TEST_CASE("A JPEG picture that ends right behind a short segment is found and described alike")
{
    const std::string picture = jpegPicture().substr(0, 33) + std::string("\xFF\xDA\x00\x02x\xFF\xD9", 7);
    const UByteArray image = imageWithControllerFirmware("data" + picture + "data");
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    REQUIRE(countItems(model, Types::Picture) == 1);
    CHECK(model.fullSize(firstItem(model, Types::Picture)) == picture.size());
    CHECK(model.name(firstItem(model, Types::Picture)) == UString("JPEG picture"));
}

TEST_CASE("A BMP picture in a raw area is an item when its size is that of its pixels")
{
    for (int i = 0; i < 4; i++) {
        CAPTURE(i);
        // 17 pixels of 4 bits are 9 bytes, which a row of 12 bytes holds
        std::string picture("BM\0\0\0\0\0\0\0\0\x76\0\0\0\x28\0\0\0\x11\0\0\0\x05\0\0\0\x01\0\x04\0", 30);
        picture.resize(0x76 + 5 * 12, '\0');
        put(picture, 2, (UINT32)picture.size(), 4);
        if (i == 1) // Rows from the top to the bottom
            put(picture, 22, (UINT32)-5, 4);
        if (i == 2) // More rows than there is data
            picture[22] = 6;
        if (i == 3) // A compression that doesn't tell the size
            picture[30] = 2;
        const UByteArray image = imageWithControllerFirmware("data" + picture + "data");
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        REQUIRE(countItems(model, Types::Picture) == (i < 2 ? 1 : 0));
        if (i >= 2)
            continue;
        const UModelIndex index = firstItem(model, Types::Picture);
        CHECK(model.subtype(index) == Subtypes::BmpPicture);
        CHECK(model.name(index) == UString("BMP picture"));
        CHECK(model.text(index) == UString("17 x 5"));
        CHECK(model.fullSize(index) == picture.size());
        CHECK(str(model.info(index)).find("Dimensions: 17 x 5\nBits per pixel: 4\n") != std::string::npos);
    }
}

TEST_CASE("A BMP picture with IMA in place of parts of its bit count and compression is read without them")
{
    for (int i = 0; i < 2; i++) {
        CAPTURE(i);
        std::string picture("BM\0\0\0\0\0\0\0\0\x76\0\0\0\x28\0\0\0\x11\0\0\0\x05\0\0\0\x01\0\x04IMA\0\0", 34);
        picture.resize(0x76 + 5 * 12, '\0');
        put(picture, 2, (UINT32)picture.size(), 4);
        if (i == 1) // A compression behind the marker
            picture[0x20] = 2;
        const UByteArray image = imageWithControllerFirmware("data" + picture + "data");
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        const size_t expectedCount = i == 0 ? 1 : 0;
        REQUIRE(countItems(model, Types::Picture) == expectedCount);
        if (expectedCount == 0)
            continue;
        const UModelIndex index = firstItem(model, Types::Picture);
        CHECK(model.name(index) == UString("BMP picture"));
        CHECK(model.fullSize(index) == picture.size());
        CHECK(str(model.info(index))
                  .find("Dimensions: 17 x 5\nBits per pixel: 4\n"
                        "Marker: IMA, in the bit count and compression fields\n")
              != std::string::npos);
    }
}

TEST_CASE("A PE32 section that is a picture says so, and one with more behind the picture doesn't")
{
    // One more segment, as a section smaller than a DOS header isn't looked at
    std::string picture = jpegPicture();
    picture.insert(2, std::string("\xFF\xE1\x00\x12", 4) + std::string(0x10, 'a'));
    const std::string contents[] = { picture, picture + "data" };
    for (int i = 0; i < 2; i++) {
        CAPTURE(i);
        const std::string file =
            ffsFile(0x51, EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_PE32, contents[i]));
        const UByteArray image = toBytes(ffsVolume(std::vector<std::string>(1, file)));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        const UModelIndex section = firstItem(model, Types::Section);
        REQUIRE(section.isValid());
        const std::string info = str(model.info(section)) + "\n";
        const bool isPictureSection = i == 0;
        CHECK((str(model.text(section)) == "JPEG picture") == isPictureSection);
        CHECK((info.find("\nDimensions: 300 x 200\n") != std::string::npos) == isPictureSection);
        CHECK(hasMessage(parser, "PE32 image with invalid DOS signature") == !isPictureSection);
    }
}

TEST_SUITE_END();
