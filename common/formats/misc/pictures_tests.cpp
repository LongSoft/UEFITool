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
#include "../../ffsparser.h"
#include "../../parserinvariants.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "../../utility.h"
#include "../uefi/uefi_file.h"
#include "../uefi/uefi_section.h"
#include "pictures.h"

namespace {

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
        const int pictureCount = i < 2 ? 1 : 0;
        REQUIRE(countItems(model, Types::Picture) == pictureCount);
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
        const int pictureCount = i < 2 ? 1 : 0;
        REQUIRE(countItems(model, Types::Picture) == pictureCount);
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

// 3 x 2 pixels behind a header of this size
static std::string bmpPicture(const UINT32 infoSize, const UINT16 bitsPerPixel, const UINT32 compression,
                              const UINT32 colorsSize = 0)
{
    static const UINT32 WIDTH = 3;
    static const UINT32 HEIGHT = 2;
    const UINT32 dataOffset = (UINT32)offsetof(BMP_HEADER, InfoSize) + infoSize + colorsSize;
    const UINT32 rowSize = (WIDTH * bitsPerPixel + 31) / 32 * 4;
    std::string picture("BM");
    picture.resize(dataOffset + rowSize * HEIGHT, '\0');
    put(picture, offsetof(BMP_HEADER, FileSize), (UINT32)picture.size(), sizeof(UINT32));
    put(picture, offsetof(BMP_HEADER, DataOffset), dataOffset, sizeof(UINT32));
    put(picture, offsetof(BMP_HEADER, InfoSize), infoSize, sizeof(UINT32));
    put(picture, offsetof(BMP_HEADER, Width), WIDTH, sizeof(UINT32));
    put(picture, offsetof(BMP_HEADER, Height), HEIGHT, sizeof(UINT32));
    put(picture, offsetof(BMP_HEADER, Planes), 1, sizeof(UINT16));
    put(picture, offsetof(BMP_HEADER, BitsPerPixel), bitsPerPixel, sizeof(UINT16));
    put(picture, offsetof(BMP_HEADER, Compression), compression, sizeof(UINT32));
    return picture;
}

TEST_CASE("A BMP picture with a longer header or with masks of its colors is an item like any other")
{
    static const UINT32 MASKS_SIZE = 3 * sizeof(UINT32);
    std::string withReservedBytes = bmpPicture(0x28, 24, BMP_COMPRESSION_NONE);
    put(withReservedBytes, offsetof(BMP_HEADER, Reserved), 0x12345678, sizeof(UINT32));
    struct {
        std::string picture;
        bool isPicture;
    } const cases[] = {
        { withReservedBytes, true },
        { bmpPicture(0x28, 16, BMP_COMPRESSION_MASKS, MASKS_SIZE), true },
        { bmpPicture(0x38, 32, BMP_COMPRESSION_MASKS), true },
        { bmpPicture(0x6C, 32, BMP_COMPRESSION_MASKS), true },
        { bmpPicture(0x7C, 24, BMP_COMPRESSION_NONE), true },
        { bmpPicture(0x30, 24, BMP_COMPRESSION_NONE), false },  // No header is that long
        { bmpPicture(0x6C, 24, BMP_COMPRESSION_MASKS), false }, // Only 16 and 32 bits have masks
        { bmpPicture(0x6C, 32, 1), false },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const UByteArray image = imageWithControllerFirmware("data" + cases[i].picture + "data");
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        const size_t expectedCount = cases[i].isPicture ? 1 : 0;
        REQUIRE(countItems(model, Types::Picture) == expectedCount);
        if (expectedCount == 0)
            continue;
        const UModelIndex index = firstItem(model, Types::Picture);
        CHECK(model.text(index) == UString("3 x 2"));
        CHECK(model.fullSize(index) == cases[i].picture.size());
    }
}

TEST_CASE("A BMP picture that fills its section is an item even if its header states another size")
{
    struct {
        UINT32 stated;
        size_t before;
        size_t behind;
        bool isPicture;
    } const cases[] = {
        { 0, 0, 0, true },
        { 0x1000, 0, 3, true },
        { 0x1000, 0, 4, false },
        { 0x1000, 4, 0, false },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string picture = bmpPicture(0x28, 24, BMP_COMPRESSION_NONE);
        put(picture, offsetof(BMP_HEADER, FileSize), cases[i].stated, sizeof(UINT32));
        const std::string content =
            std::string(cases[i].before, 'a') + picture + std::string(cases[i].behind, 'b');
        const std::string file = ffsFile(0x51, EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, content));
        const UByteArray image = toBytes(ffsVolume(std::vector<std::string>(1, file)));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        const size_t expectedCount = cases[i].isPicture ? 1 : 0;
        REQUIRE(countItems(model, Types::Picture) == expectedCount);
        if (expectedCount == 0)
            continue;
        const UModelIndex index = firstItem(model, Types::Picture);
        CHECK(model.text(index) == UString("3 x 2"));
        CHECK(model.fullSize(index) == content.size());
        const std::string stated = str(usprintf("Stated size: %Xh (%u), wrong", cases[i].stated, cases[i].stated));
        CHECK(str(model.info(index)).find(stated) != std::string::npos);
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

TEST_CASE("A simplified BMP picture has the shortest header and no marker, with everything else in its place")
{
    const std::string plain = bmpPicture(0x28, 32, BMP_COMPRESSION_MASKS, 0x10);
    CHECK(simplifiedBmp(toBytes(plain)) == toBytes(plain));
    CHECK(simplifiedBmp(toBytes(bmpPicture(0x38, 32, BMP_COMPRESSION_MASKS))) == toBytes(plain));
    CHECK(simplifiedBmp(toBytes("BM")) == toBytes("BM"));
    const std::string longer = bmpPicture(0x6C, 32, BMP_COMPRESSION_MASKS);
    CHECK(simplifiedBmp(toBytes(longer)) == toBytes(longer));

    std::string marked = plain;
    marked.replace(offsetof(BMP_HEADER, BitsPerPixel) + 1, 5, std::string("IMA\3\0", 5));
    CHECK(simplifiedBmp(toBytes(marked)) == toBytes(plain));
}

static std::string bigEndianBytes(const UINT32 value)
{
    std::string bytes;
    for (int shift = 24; shift >= 0; shift -= 8)
        bytes += (char)(value >> shift);
    return bytes;
}

// A chunk of a PNG picture: the size of its data and its name, the data, and the CRC32 of name and data
static std::string pngChunk(const std::string & name, const std::string & data)
{
    const std::string covered = name + data;
    const UINT32 crc = (UINT32)crc32(0, reinterpret_cast<const Bytef*>(covered.data()), (uInt)covered.size());
    return bigEndianBytes((UINT32)data.size()) + covered + bigEndianBytes(crc);
}

// 3 x 2 pixels of 8-bit red, green and blue
static std::string pngPicture()
{
    const std::string header = bigEndianBytes(3) + bigEndianBytes(2) + std::string("\x08\x02\0\0\0", 5);
    return std::string("\x89PNG\r\n\x1A\n", 8)
        + pngChunk("IHDR", header)
        + pngChunk("IDAT", "pixels")
        + pngChunk("IEND", "");
}

TEST_CASE("A PNG picture in a raw area is an item that ends with its last chunk, whose checksums are verified")
{
    const std::string picture = pngPicture();
    std::string damaged = picture;
    damaged[0x2D] = 'P'; // In the data of the second chunk
    const std::string firstChunk = std::string(picture, 0, 8) + pngChunk("IDAT", "pixels") + pngChunk("IEND", "");
    const struct {
        std::string picture;
        bool found;
        const char* checksums;
    } cases[] = {
        { picture, true, "Chunk checksums: valid\n" },
        { damaged, true, "Chunk checksums: invalid\n" },
        { picture.substr(0, picture.size() - 12), false, "" }, // Without its last chunk
        { firstChunk, false, "" },                             // Without its header
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const UByteArray image = imageWithControllerFirmware("data" + cases[i].picture + "data");
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        const size_t expectedCount = cases[i].found ? 1 : 0;
        REQUIRE(countItems(model, Types::Picture) == expectedCount);
        if (expectedCount == 0)
            continue;
        const UModelIndex index = firstItem(model, Types::Picture);
        CHECK(model.subtype(index) == Subtypes::PngPicture);
        CHECK(model.name(index) == UString("PNG picture"));
        CHECK(model.text(index) == UString("3 x 2"));
        CHECK(model.fullSize(index) == cases[i].picture.size());
        CHECK(str(model.info(index))
                  .find(std::string("Dimensions: 3 x 2\nBits per pixel: 24\n") + cases[i].checksums)
              != std::string::npos);
        const bool invalid = i == 1;
        CHECK(hasMessage(parser, "PNG picture has a chunk with an invalid checksum") == invalid);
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

}
