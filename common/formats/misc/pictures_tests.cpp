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

#include <cstddef>
#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffsparser.h"
#include "../../parserinvariants.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "../../utility.h"
#include "../intel/intel_cpd.h"
#include "../intel/intel_cse_extension.h"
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

// A picture of 4 x 2 pixels with four colors for the whole file, and one of its rows as a second picture with two
// colors of its own
static std::string gifPicture()
{
    const std::string header("GIF89a\x04\x00\x02\x00\x81\x00\x00", sizeof(GIF_HEADER));
    const std::string control("\x21\xF9\x04\x00\x0A\x00\x00\x00", 8);
    const std::string first("\x2C\x00\x00\x00\x00\x04\x00\x02\x00\x00\x02\x03\x84\x8F\x05\x00", 16);
    const std::string second("\x2C\x00\x00\x00\x00\x04\x00\x01\x00\x80", 10);
    const std::string secondData("\x02\x02\x84\x51\x00", 5);
    return header + std::string(12, 'c') + control + first + second + std::string(6, 'c') + secondData + "\x3B";
}

TEST_CASE("A GIF picture in a raw area is an item that ends behind its last block")
{
    const std::string picture = gifPicture();
    std::string otherVersion = picture;
    otherVersion[4] = '8';
    const std::string noPicture = picture.substr(0, sizeof(GIF_HEADER) + 12) + "\x3B";
    const std::string cut = picture.substr(0, picture.size() - 1);
    const struct {
        std::string area;
        UINT32 base; // Of the picture
        bool found;
    } cases[] = {
        { "data" + picture + "data", 4, true },
        { cut + picture, (UINT32)cut.size(), true }, // The first one has no end
        { otherVersion, 0, false },
        { noPicture, 0, false },
        { cut, 0, false },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const UByteArray image = imageWithControllerFirmware(cases[i].area);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        const size_t expectedCount = cases[i].found ? 1 : 0;
        REQUIRE(countItems(model, Types::Picture) == expectedCount);
        if (!cases[i].found)
            continue;
        const UModelIndex index = firstItem(model, Types::Picture);
        CHECK(model.subtype(index) == Subtypes::GifPicture);
        CHECK(model.name(index) == UString("GIF picture"));
        CHECK(model.text(index) == UString("4 x 2"));
        CHECK(model.base(index) == cases[i].base);
        CHECK(model.fullSize(index) == picture.size());
        CHECK(str(model.info(index)).find("Dimensions: 4 x 2\nBits per pixel: 2\nPictures: 2")
              != std::string::npos);
    }
}

// A chunk of a WebP picture, which ends at an even offset
static std::string webpChunk(const std::string & name, const std::string & data)
{
    std::string size(4, '\0');
    put(size, 0, data.size(), 4);
    return name + size + data + std::string(data.size() % 2, '\0');
}

static std::string webpPicture(const std::string & chunks)
{
    std::string size(4, '\0');
    put(size, 0, chunks.size() + 4, 4);
    return "RIFF" + size + "WEBP" + chunks;
}

// The headers of pictures of 300 x 200 pixels, with a few bytes where the coded ones would be
static const std::string lossyWebp("\x30\x01\x00\x9D\x01\x2A\x2C\x41\xC8\x80pixels!", 17);
static const std::string losslessWebp("\x2F\x2B\xC1\x31\x10pixels", 11);
static const std::string extendedWebp("\x10\x00\x00\x00\x2B\x01\x00\xC7\x00\x00", 10);
static const std::string animatedWebp("\x02\x00\x00\x00\x2B\x01\x00\xC7\x00\x00", 10);

TEST_CASE("A WebP picture in a raw area is an item that ends with its last chunk")
{
    const std::string frame = webpChunk("ANMF", std::string(16, '\0') + webpChunk("VP8L", losslessWebp));
    const struct {
        std::string picture;
        std::string info;
    } cases[] = {
        { webpPicture(webpChunk("VP8 ", lossyWebp)), "Compression: lossy" },
        { webpPicture(webpChunk("VP8L", losslessWebp)), "Compression: lossless" },
        { webpPicture(webpChunk("VP8X", extendedWebp) + webpChunk("ALPH", "alpha") + webpChunk("VP8 ", lossyWebp)),
          "Compression: lossy" },
        { webpPicture(
              webpChunk("VP8X", extendedWebp) + webpChunk("VP8L", losslessWebp) + webpChunk("EXIF", "text")),
          "Compression: lossless" },
        { webpPicture(webpChunk("VP8X", animatedWebp) + webpChunk("ANIM", "colors") + frame + frame + frame),
          "Pictures: 3" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const UByteArray image = imageWithControllerFirmware("data" + cases[i].picture + "data");
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        CHECK(countItems(model, Types::Sound) == 0);
        REQUIRE(countItems(model, Types::Picture) == 1);
        const UModelIndex index = firstItem(model, Types::Picture);
        CHECK(model.subtype(index) == Subtypes::WebpPicture);
        CHECK(itemSubtypeToUString(Types::Picture, Subtypes::WebpPicture) == UString("WebP"));
        CHECK(model.name(index) == UString("WebP picture"));
        CHECK(model.text(index) == UString("300 x 200"));
        CHECK(model.base(index) == 4);
        CHECK(model.fullSize(index) == cases[i].picture.size());
        const std::string expected = "\nDimensions: 300 x 200\n" + cases[i].info + "\n";
        const std::string info = str(model.info(index));
        REQUIRE(info.size() > expected.size());
        CHECK(info.substr(info.size() - expected.size()) == expected);
    }
}

TEST_CASE("Data that only begin like a WebP picture are none")
{
    const std::string lossy = webpChunk("VP8 ", lossyWebp);
    const std::string extended = webpChunk("VP8X", extendedWebp);
    std::string otherForm = webpPicture(lossy);
    otherForm.replace(8, 4, "WAVE");
    std::string longer = webpPicture(lossy);
    longer[4] = (char)(longer[4] + 2); // The size is 2 more than the chunks have
    std::string shorter = webpPicture(lossy + lossy);
    shorter[4] = (char)(shorter[4] - 2);
    std::string beyondData = webpPicture(lossy);
    put(beyondData, 4, 0xFFFFFFFF, 4);
    std::string chunkBeyondData = webpPicture(lossy);
    put(chunkBeyondData, 4, 0x100000, 4);
    put(chunkBeyondData, 16, 0x100000 - 12, 4); // It ends with the picture
    std::string largeChunk = webpPicture(lossy);
    put(largeChunk, 16, 0xFFFFFFFF, 4);
    const std::string cases[] = {
        otherForm,
        longer,
        shorter,
        beyondData,
        chunkBeyondData,
        largeChunk,
        webpPicture(""),
        webpPicture(webpChunk("VP8 ", std::string(lossyWebp).replace(3, 1, "x"))),       // Another start code
        webpPicture(webpChunk("VP8 ", std::string(lossyWebp).replace(0, 1, "\x31"))),    // No key frame
        webpPicture(webpChunk("VP8 ", std::string(lossyWebp).replace(6, 2, 2, '\0'))),   // No columns
        webpPicture(webpChunk("VP8 ", std::string(lossyWebp).replace(8, 2, 2, '\0'))),   // No rows
        webpPicture(webpChunk("VP8 ", lossyWebp.substr(0, 9))),                          // A header cut short
        webpPicture(webpChunk("VP8L", std::string(losslessWebp).replace(0, 1, "x"))),    // Another signature
        webpPicture(webpChunk("VP8L", std::string(losslessWebp).replace(4, 1, "\x30"))), // Another version
        webpPicture(webpChunk("VP8L", losslessWebp.substr(0, 4))),                       // A header cut short
        webpPicture(webpChunk("VP8X", extendedWebp.substr(0, 9)) + lossy),               // A header cut short
        webpPicture(extended + webpChunk("ALPH", "alpha")),                              // Nothing to show
        webpPicture(webpChunk("ALPH", "alpha") + lossy),                                 // Without a header
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const UByteArray image = imageWithControllerFirmware("data" + cases[i] + "dataxx");
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        CHECK(countItems(model, Types::Picture) == 0);
        CHECK_FALSE(hasMessage(parser, "overlaps the end of data"));
    }
}

TEST_CASE("A WebP picture is found behind one that turned out to be none")
{
    const std::string picture = webpPicture(webpChunk("VP8 ", lossyWebp));
    std::string damaged = webpPicture(webpChunk("VP8 ", lossyWebp) + webpChunk("EXIF", "text"));
    put(damaged, damaged.size() - 8, 0x100, 4); // The last chunk is larger than the picture
    const UByteArray image = imageWithControllerFirmware(damaged + picture);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    REQUIRE(countItems(model, Types::Picture) == 1);
    CHECK(model.offset(firstItem(model, Types::Picture)) == damaged.size());
}

TEST_CASE("A picture inside one that turned out to be none is found when it has another format")
{
    // The PNG picture lacks its last chunk, and the WebP picture is the data of one in front of it
    const std::string webp = webpPicture(webpChunk("VP8 ", lossyWebp));
    std::string damaged = pngPicture();
    damaged = damaged.substr(0, damaged.size() - 12) + pngChunk("teXt", webp);
    const std::string picture = pngPicture();
    const UByteArray image = imageWithControllerFirmware(damaged + picture);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(image).empty());
    REQUIRE(countItems(model, Types::Picture) == 2);
    const UModelIndex inside = firstItem(model, Types::Picture);
    CHECK(model.subtype(inside) == Subtypes::WebpPicture);
    CHECK(model.offset(inside) == damaged.size() - 4 - webp.size());
    // The checksum of the chunk is a padding between them
    const UModelIndex behind = model.index(inside.row() + 2, 0, model.parent(inside));
    CHECK(model.subtype(behind) == Subtypes::PngPicture);
    CHECK(model.offset(behind) == damaged.size());
}

// The header of a PCX picture of 4 x 2 pixels
static std::string pcxHeader(const UINT8 planes)
{
    PCX_HEADER header = { };
    header.Manufacturer = 0x0A;
    header.Version = 5;
    header.Encoding = 1;
    header.BitsPerPixel = 8;
    header.Right = 3;
    header.Bottom = 1;
    header.Planes = planes;
    header.BytesPerRow = 4;
    return std::string(reinterpret_cast<const char*>(&header), sizeof(header));
}

// The header of a TGA picture of 4 x 2 pixels
static std::string tgaHeader(const UINT8 type, const UINT8 bitsPerPixel)
{
    TGA_HEADER header = { };
    header.ImageType = type;
    header.Width = 4;
    header.Height = 2;
    header.BitsPerPixel = bitsPerPixel;
    return std::string(reinterpret_cast<const char*>(&header), sizeof(header));
}

static std::string rawSectionVolume(const std::string & body)
{
    const std::string file = ffsFile(0x51, EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, body));
    return ffsVolume(std::vector<std::string>(1, file));
}

TEST_CASE("A PCX or TGA picture that fills its section is an item")
{
    const std::string palette = "\x0C" + std::string(0x300, 'c');
    const std::string runs("\xC4\x01\xC3\x02\x03", 5); // Four pixels, three and one
    const std::string footer = std::string(8, '\0') + std::string("TRUEVISION-XFILE.", 18);
    std::string unusedPalette = tgaHeader(TGA_PACKED_COLORS, 24);
    unusedPalette[offsetof(TGA_HEADER, ColorMapSize) + 1] = 1; // 100h colors, though it has no palette
    const std::string packets = "\x83"
                                "abc"
                                "\x03"
        + std::string(12, 'd');
    const struct {
        std::string body;
        UINT8 subtype;
        const char* bitsPerPixel;
    } cases[] = {
        { pcxHeader(1) + runs + palette, Subtypes::PcxPicture, "8" },
        { pcxHeader(3) + runs + runs + runs, Subtypes::PcxPicture, "24" },
        { pcxHeader(3) + runs + runs + runs + palette, Subtypes::PcxPicture, "24" },
        { tgaHeader(TGA_COLORS, 24) + std::string(24, 'd'), Subtypes::TgaPicture, "24" },
        { tgaHeader(TGA_COLORS, 32) + std::string(32, 'd') + footer, Subtypes::TgaPicture, "32" },
        { tgaHeader(TGA_PACKED_COLORS, 24) + packets, Subtypes::TgaPicture, "24" },
        { unusedPalette + packets, Subtypes::TgaPicture, "24" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const UByteArray image = toBytes(rawSectionVolume(cases[i].body));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        REQUIRE(countItems(model, Types::Picture) == 1);
        const UModelIndex index = firstItem(model, Types::Picture);
        CHECK(model.subtype(index) == cases[i].subtype);
        CHECK(model.type(model.parent(index)) == Types::Section);
        CHECK(model.text(index) == UString("4 x 2"));
        CHECK(model.fullSize(index) == cases[i].body.size());
        const std::string info = std::string("Dimensions: 4 x 2\nBits per pixel: ") + cases[i].bitsPerPixel;
        CHECK(str(model.info(index)).find(info) != std::string::npos);
    }
}

TEST_CASE("Data that only begin like a PCX or TGA picture stay as they were")
{
    const std::string palette = "\x0C" + std::string(0x300, 'c');
    const std::string runs("\xC4\x01\xC3\x02\x03", 5);
    const std::string bodies[] = {
        pcxHeader(1) + runs,                                         // No palette
        pcxHeader(1) + runs + palette + "data",                      // More behind the picture
        pcxHeader(1) + std::string("\xC4\x01\xC5\x02", 4) + palette, // A run over the last pixel
        pcxHeader(3) + runs,                                         // Not all planes
        pcxHeader(2) + runs + runs,                                  // Another count of planes
        tgaHeader(TGA_COLORS, 24) + std::string(23, 'd'),            // A pixel is cut
        tgaHeader(TGA_COLORS, 24) + std::string(25, 'd'),            // More behind the picture
        tgaHeader(TGA_COLORS, 8) + std::string(8, 'd'),              // Pixels without colors
        tgaHeader(1, 24) + std::string(24, 'd'),                     // Of a type with a palette
        tgaHeader(TGA_PACKED_COLORS, 24)
            + "\x88"
              "abc",                                        // A packet over the last pixel
        tgaHeader(TGA_COLORS, 24).replace(0xE, 1, 1, '\0'), // Without rows
    };
    for (size_t i = 0; i < sizeof(bodies) / sizeof(bodies[0]); i++) {
        CAPTURE(i);
        const UByteArray image = toBytes(rawSectionVolume(bodies[i]));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        CHECK(countItems(model, Types::Section) == 1);
        CHECK(countItems(model, Types::Picture) == 0);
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

TEST_CASE("A picture in an ME image doesn't keep the brute-force search from finding the whole image")
{
    static const size_t PICTURE_OFFSET = 0x1800; // In the partition that the table lists, and in the other image
    const std::string picture = gifPicture();
    std::string images[] = { meRegionFile(std::string(0x10, '\xFF'), 0x20),
                             codePartition("FTPR", 1, CPD_EXT_TYPE_PARTITION_INFO, 0x2000, 0x2000) };
    static const UINT8 types[] = { Types::FptPartition, Types::CpdPartition };
    // The only entry of the directory reaches over the picture
    put(images[1], sizeof(CPD_REV1_HEADER) + offsetof(CPD_ENTRY, Length), 0x1C00, sizeof(UINT32));
    for (size_t i = 0; i < sizeof(images) / sizeof(images[0]); i++) {
        CAPTURE(i);
        images[i].resize(0x2000, '\xFF');
        images[i].replace(PICTURE_OFFSET, picture.size(), picture);
        const std::string data = std::string(8, 'x') + images[i] + std::string(8, 'x');
        const UByteArray image = toBytes(topVolume({ ffsFile(0xFF, EFI_FV_FILETYPE_PAD, data) }));
        TreeModel normalModel;
        TreeModel model;
        FfsParser normal(&normalModel);
        FfsParser parser(&model);
        REQUIRE(normal.parse(image) == U_SUCCESS);
        REQUIRE(countItems(normalModel, Types::Picture) == 1);
        CHECK(countItems(normalModel, types[i]) == 0);
        parser.setBruteForce(true);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        const UModelIndex partition = firstItem(model, types[i]);
        REQUIRE(partition.isValid());
        CHECK(model.offset(partition) + model.fullSize(partition) > PICTURE_OFFSET + picture.size());
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_SUITE_END();

}
