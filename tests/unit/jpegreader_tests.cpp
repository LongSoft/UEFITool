/* jpegreader_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the reader of JPEG pictures.
 */

#include <cstdlib>
#include <string>

#include "../../UEFITool/jpegreader.h"
#include "../../common/formats/misc/pictures.h"
#include "../../common/utility.h"
#include "image_helpers.h"
#include "unit_tests.h"

namespace {

TEST_SUITE_BEGIN("jpegreader");

// The same picture of 19 x 13 pixels in the kinds that firmware has: with a color for each 2 x 2 pixels, with
// restarts behind each two blocks, and progressive. The last one is gray
const char baseline[] =
    "FFD8FFE000104A46494600010100000100010000FFDB0043000D090A0B0A080D0B0A0B0E0E0D0F13201513121213271C1E17202E"
    "2931302E292D2C333A4A3E333646372C2D405741464C4E525352323E5A615A50604A51524FFFDB0043010E0E0E13111326151526"
    "4F352D354F4F4F4F4F4F4F4F4F4F4F4F4F4F4F4F4F4F4F4F4F4F4F4F4F4F4F4F4F4F4F4F4F4F4F4F4F4F4F4F4F4F4F4F4F4F4F4F"
    "4F4FFFC0001108000D001303012200021101031101FFC40017000003010000000000000000000000000000050604FFC400201000"
    "01030402030000000000000000000000010204030521221141123151FFC400170100030100000000000000000000000000030405"
    "06FFC4001E110002010305000000000000000000000000010503041102142181C1FFDA000C03010002110311003F009A83038E1A"
    "F4C74BF0791ED7EB537C7874B03BB7C662E8BD2603D8CF6ACAA153A7E0A58C83E1A11B6D7AA6A059361D2F140296FD9A1524F07F"
    "FFD9";
const char withRestarts[] =
    "FFD8FFE000104A46494600010100000100010000FFDB0043000D090A0B0A080D0B0A0B0E0E0D0F13201513121213271C1E17202E"
    "2931302E292D2C333A4A3E333646372C2D405741464C4E525352323E5A615A50604A51524FFFDB0043010E0E0E13111326151526"
    "4F352D354F4F4F4F4F4F4F4F4F4F4F4F4F4F4F4F4F4F4F4F4F4F4F4F4F4F4F4F4F4F4F4F4F4F4F4F4F4F4F4F4F4F4F4F4F4F4F4F"
    "4F4FFFC0001108000D001303011100021101031101FFC40017000003010000000000000000000000000001050603FFC400201000"
    "00050403010000000000000000000000010204220305112112314151FFC400170101010101000000000000000000000000050406"
    "07FFC4002311000104020103050000000000000000000100020304112105123161415171B1D1FFDD00040002FFDA000C03010002"
    "110311003F009A62C3184ACB5E1FC0AD0E6BA3114A75E87DBC1F1F5F1DA6867CEC278DED7D4432FB098AF697FFD0D536B8944698"
    "D85A66DAD22DD9D2D0E72F94AE675E672FFFD1A1B7B641C0FC2D09B8BBF2BC985DB00647E28A294F74D92CE97120A994A49B33B0"
    "BFFFD9";
const char progressive[] =
    "FFD8FFE000104A46494600010100000100010000FFDB0043000D090A0B0A080D0B0A0B0E0E0D0F13201513121213271C1E17202E"
    "2931302E292D2C333A4A3E333646372C2D405741464C4E525352323E5A615A50604A51524FFFDB0043010E0E0E13111326151526"
    "4F352D354F4F4F4F4F4F4F4F4F4F4F4F4F4F4F4F4F4F4F4F4F4F4F4F4F4F4F4F4F4F4F4F4F4F4F4F4F4F4F4F4F4F4F4F4F4F4F4F"
    "4F4FFFC2001108000D001303012100021101031101FFC4001800000203000000000000000000000000000004010305FFC4001701"
    "0100030000000000000000000000000005010206FFDA000C03010002100310000001CC7919BCB252E859F6C410FFC40019100002"
    "0301000000000000000000000000000201031213FFDA00080101000105024416A390A9056A620FFFC40019110003000300000000"
    "0000000000000000000103021213FFDA0008010301013F01850EA43266ECFFC4001B110002020301000000000000000000000000"
    "03021201041371FFDA0008010201013F0146C5E1E1D0437316163FFFC40014100100000000000000000000000000000020FFDA00"
    "08010100063F025FFFC4001B10000201050000000000000000000000000001311011214161FFDA0008010100013F21D6CE02C228"
    "1102B07FFFDA000C03010002000300000010DC4CFFC40017110101010100000000000000000000000001001121FFDA0008010301"
    "013F10C5238944617FFFC4001A1100020203000000000000000000000000012100101131D1FFDA0008010201013F10484B4E5010"
    "0D15339FFFC4001A100002030101000000000000000000000000210111413151FFDA0008010100013F10A6A1593E1C0201125BE4"
    "2288FFD9";
const char gray[] =
    "FFD8FFE000104A46494600010100000100010000FFDB0043000D090A0B0A080D0B0A0B0E0E0D0F13201513121213271C1E17202E"
    "2931302E292D2C333A4A3E333646372C2D405741464C4E525352323E5A615A50604A51524FFFC0000B08000D001301011100FFC4"
    "00160001010100000000000000000000000000060405FFC400231000000405040300000000000000000000000405120102032231"
    "06132151141523FFDA0008010100003F002E452F16844452F168DB912EC85A23224E9F01191274F807B50EBAA682B66133D46FEC"
    "37E9E435CE961361B1EFB1FFD9";

const int pictureWidth = 19;
const int pictureHeight = 13;

std::string bytesOf(const char* const hex)
{
    std::string bytes;
    for (size_t i = 0; hex[i] != 0; i += 2)
        bytes += (char)std::stoi(std::string(hex + i, 2), NULL, 16);
    return bytes;
}

struct Point {
    int x;
    int y;
    int colors[3];
};

// Readers may round the last steps of the calculation in different ways
void checkPoint(const PicturePixels & pixels, const Point & point)
{
    CAPTURE(point.x);
    CAPTURE(point.y);
    for (int i = 0; i < 3; i++) {
        CAPTURE(i);
        const size_t pixel = (size_t)(point.y * pictureWidth + point.x) * PICTURE_BYTES_PER_PIXEL;
        const int found = pixels.colors[pixel + i];
        CHECK(std::abs(found - point.colors[i]) <= 2);
    }
}

TEST_CASE("Baseline and progressive JPEG pictures give their pixels")
{
    const struct {
        const char* hex;
        Point points[7];
    } cases[] = {
        { baseline,
          { { 0, 0, { 0, 11, 60 } },
            { 18, 0, { 215, 13, 247 } },
            { 7, 5, { 111, 89, 255 } },
            { 8, 8, { 86, 150, 90 } },
            { 16, 9, { 217, 162, 246 } },
            { 0, 12, { 1, 223, 42 } },
            { 18, 12, { 231, 228, 255 } } } },
        { withRestarts,
          { { 0, 0, { 0, 13, 23 } },
            { 18, 0, { 225, 7, 254 } },
            { 7, 5, { 99, 94, 255 } },
            { 8, 8, { 103, 150, 48 } },
            { 16, 9, { 210, 165, 250 } },
            { 0, 12, { 3, 222, 40 } },
            { 18, 12, { 229, 228, 255 } } } },
        { progressive,
          { { 0, 0, { 0, 4, 83 } },
            { 18, 0, { 222, 8, 252 } },
            { 7, 5, { 99, 106, 222 } },
            { 8, 8, { 99, 141, 105 } },
            { 16, 9, { 216, 162, 246 } },
            { 0, 12, { 7, 217, 56 } },
            { 18, 12, { 229, 228, 255 } } } },
        { gray,
          { { 0, 0, { 1, 1, 1 } },
            { 18, 0, { 125, 125, 125 } },
            { 7, 5, { 103, 103, 103 } },
            { 8, 8, { 148, 148, 148 } },
            { 16, 9, { 205, 205, 205 } },
            { 0, 12, { 130, 130, 130 } },
            { 18, 12, { 35, 35, 35 } } } },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        PicturePixels pixels;
        REQUIRE(readJpegPixels(toBytes(bytesOf(cases[i].hex)), pixels) == U_SUCCESS);
        CHECK(pixels.width == pictureWidth);
        CHECK(pixels.height == pictureHeight);
        REQUIRE(pixels.colors.size() == (size_t)(pictureWidth * pictureHeight * PICTURE_BYTES_PER_PIXEL));
        for (size_t j = 0; j < sizeof(cases[i].points) / sizeof(cases[i].points[0]); j++)
            checkPoint(pixels, cases[i].points[j]);
    }
}

TEST_CASE("A JPEG picture that ends early or holds other bytes doesn't give pixels, or gives all of them")
{
    for (const char* const hex : { baseline, withRestarts, progressive, gray }) {
        const std::string whole = bytesOf(hex);
        for (size_t size = 0; size < whole.size(); size++) {
            CAPTURE(size);
            PicturePixels pixels;
            CHECK(readJpegPixels(toBytes(whole.substr(0, size)), pixels) == U_INVALID_IMAGE);
            CHECK(pixels.colors.empty());
        }
        for (size_t i = 0; i < whole.size() * 8; i++) {
            CAPTURE(i);
            std::string changed = whole;
            changed[i / 8] = (char)(changed[i / 8] ^ 1 << i % 8);
            PicturePixels pixels;
            const USTATUS status = readJpegPixels(toBytes(changed), pixels);
            CHECK(pixels.colors.size() == (size_t)pixels.width * pixels.height * PICTURE_BYTES_PER_PIXEL);
            CHECK(pixels.colors.empty() == (status != U_SUCCESS));
        }
    }
}

// The baseline picture with other bytes at an offset of its frame segment, from the marker on
std::string withFrame(const size_t offset, const std::string & bytes)
{
    std::string picture = bytesOf(baseline);
    const size_t frame = picture.find("\xFF\xC0");
    return picture.replace(frame + offset, bytes.size(), bytes);
}

TEST_CASE("JPEG pictures of a kind that firmware doesn't have are told from damaged ones")
{
    static const size_t precision = 4;
    static const size_t height = 5;
    static const size_t componentCount = 9;
    PicturePixels pixels;
    CHECK(readJpegPixels(toBytes(withFrame(precision, "\x0C")), pixels) == U_NOT_IMPLEMENTED);
    CHECK(readJpegPixels(toBytes(withFrame(componentCount, "\x04")), pixels) == U_NOT_IMPLEMENTED);
    // The dimensions are not more than numbers, and no memory is taken for what the data can't hold
    CHECK(readJpegPixels(toBytes(withFrame(height, "\xFF\xFF\xFF\xFF")), pixels) == U_OUT_OF_MEMORY);
    CHECK(readJpegPixels(toBytes(withFrame(height, "\x0F\xFF\x0F\xFF")), pixels) == U_INVALID_IMAGE);
    CHECK(readJpegPixels(toBytes(withFrame(height, std::string(4, '\0'))), pixels) == U_INVALID_IMAGE);
    CHECK(pixels.colors.empty());
}

TEST_SUITE_END();

} // namespace
