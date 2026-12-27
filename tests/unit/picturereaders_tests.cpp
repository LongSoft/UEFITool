/* picturereaders_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the readers of GIF, PCX, TGA and WebP pictures.
 */

#include <string>

#include "../../UEFITool/gifreader.h"
#include "../../UEFITool/pcxreader.h"
#include "../../UEFITool/tgareader.h"
#include "../../UEFITool/webpreader.h"
#include "../../common/utility.h"
#include "image_helpers.h"
#include "unit_tests.h"

namespace {

TEST_SUITE_BEGIN("picturereaders");

typedef USTATUS (*PixelReader)(const UByteArray & data, PicturePixels & pixels);

const UINT32 transparent = 0;

// The color of a pixel as a number of 8 digits: red, green, blue and the opacity
UINT32 colorAt(const PicturePixels & pixels, const UINT32 x, const UINT32 y)
{
    UINT32 color = 0;
    for (UINT32 i = 0; i < PICTURE_BYTES_PER_PIXEL; i++)
        color = color << 8 | pixels.colors[((size_t)y * pixels.width + x) * PICTURE_BYTES_PER_PIXEL + i];
    return color;
}

// Reads the picture and checks each of its pixels
template <typename ColorOf>
void checkPicture(const PixelReader read, const std::string & picture, const UINT32 width, const UINT32 height,
                  const ColorOf & colorOf)
{
    PicturePixels pixels;
    REQUIRE(read(toBytes(picture), pixels) == U_SUCCESS);
    REQUIRE(pixels.width == width);
    REQUIRE(pixels.height == height);
    REQUIRE(pixels.colors.size() == (size_t)width * height * PICTURE_BYTES_PER_PIXEL);
    for (UINT32 i = 0; i < width * height; i++) {
        CAPTURE(i);
        CHECK(colorAt(pixels, i % width, i / width) == colorOf(i % width, i / width));
    }
}

USTATUS statusOf(const PixelReader read, const std::string & picture)
{
    PicturePixels pixels;
    const USTATUS status = read(toBytes(picture), pixels);
    const bool isEmpty = pixels.colors.empty() && pixels.width == 0 && pixels.height == 0;
    CHECK(isEmpty == (status != U_SUCCESS));
    return status;
}

std::string with(std::string picture, const size_t offset, const std::string & bytes)
{
    return picture.replace(offset, bytes.size(), bytes);
}

// A picture that is cut off or has another bit gives no pixels, or all of them
void checkDamaged(const PixelReader read, const std::string & picture, const size_t neededSize)
{
    for (size_t size = 0; size < neededSize; size++) {
        CAPTURE(size);
        CHECK(statusOf(read, picture.substr(0, size)) != U_SUCCESS);
    }
    for (size_t i = 0; i < picture.size() * 8; i++) {
        CAPTURE(i);
        std::string changed = picture;
        changed[i / 8] = (char)(changed[i / 8] ^ 1 << i % 8);
        PicturePixels pixels;
        const USTATUS status = read(toBytes(changed), pixels);
        CHECK(pixels.colors.size() == (size_t)pixels.width * pixels.height * PICTURE_BYTES_PER_PIXEL);
        CHECK(pixels.colors.empty() == (status != U_SUCCESS));
    }
}

std::string bytesOf(const char* const hex)
{
    std::string bytes;
    for (size_t i = 0; hex[i] != 0; i += 2)
        bytes += (char)std::stoi(std::string(hex + i, 2), NULL, 16);
    return bytes;
}

// The same 19 x 13 pixels with their rows in order and interlaced
const char gif[] =
    "47494638376113000D009100000014283C5064788CA0B4C8DC2C0000000013000D000002148483A2C3E81F9460C3009816B3F851"
    "9E091D18691443E748DF81A91B8BAE5738C2EE8996D33B4337D90891A514B5DEAD5300003B";
const char interlacedGif[] =
    "47494638376113000D009100000014283C5064788CA0B4C8DC2C0000000013000D004002328483A2C3E8688053828DE7E25C0D07"
    "9D70974759A01756CC8996EB8162EEC03A261C50717A4B5EBF11EC72A21A0298421500003B";
// A comment, a picture of 5 x 4 pixels at 3, 2 with a palette of its own and a transparent color, and a second one
const char gifWithPart[] =
    "47494638396113000D009100000014283C5064788CA0B4C8DC21FE036162630021F90401000002002C030002000500040081FF00"
    "0000FF000000FFFFFFFF02064434869AD758002C00000000010001000002025C01003B";

const UINT32 gifWidth = 19;
const UINT32 gifHeight = 13;

UINT32 gifColor(const UINT32 x, const UINT32 y)
{
    static const UINT32 colors[] = { 0x001428FF, 0x3C5064FF, 0x788CA0FF, 0xB4C8DCFF };
    return x < 12 ? colors[(x / 3 + y) % 4] : colors[1];
}

UINT32 partColor(const UINT32 x, const UINT32 y)
{
    static const UINT32 colors[] = { 0xFF0000FF, 0x00FF00FF, transparent, 0xFFFFFFFF };
    const bool isInside = x >= 3 && x < 8 && y >= 2 && y < 6;
    return isInside ? colors[(x - 3 + y - 2) % 4] : transparent;
}

TEST_CASE("GIF pictures give their pixels")
{
    checkPicture(readGifPixels, bytesOf(gif), gifWidth, gifHeight, gifColor);
    checkPicture(readGifPixels, bytesOf(interlacedGif), gifWidth, gifHeight, gifColor);
}

TEST_CASE("Of an animated GIF picture the first one is read, and what it doesn't cover is transparent")
{
    checkPicture(readGifPixels, bytesOf(gifWithPart), gifWidth, gifHeight, partColor);
}

// Data with a code for every single value. The codes get longer as if they made use of the strings they create
std::string gifCodes(const std::string & values)
{
    static const UINT32 clearCode = 0x100;
    static const UINT32 maxCodes = 0x1000;
    std::string packed;
    UINT32 bits = 0;
    UINT32 bitCount = 0;
    UINT32 codeBits = 9;
    UINT32 nextString = clearCode + 1;
    const auto put = [&](const UINT32 code) {
        bits |= code << bitCount;
        for (bitCount += codeBits; bitCount >= 8; bitCount -= 8) {
            packed += (char)(bits & 0xFF);
            bits >>= 8;
        }
    };
    put(clearCode);
    for (const char value : values) {
        put((UINT8)value);
        nextString++;
        if (nextString == 1U << codeBits && nextString < maxCodes)
            codeBits++;
    }
    put(clearCode + 1);
    packed += (char)(bits & 0xFF);
    std::string blocks;
    for (size_t i = 0; i < packed.size(); i += 0xFF) {
        const std::string block = packed.substr(i, 0xFF);
        blocks += (char)block.size() + block;
    }
    return blocks + '\0';
}

TEST_CASE("A GIF picture can go on with codes of 12 bits when there is no room for more strings")
{
    static const UINT32 side = 80;
    std::string values;
    std::string palette;
    for (UINT32 i = 0; i < side * side; i++)
        values += (char)(i * 7 + i / side);
    for (UINT32 i = 0; i < 0x100; i++)
        palette += std::string(1, (char)i) + (char)(0xFF - i) + '\x11';
    const std::string size = { (char)side, 0, (char)side, 0 };
    const std::string picture = "GIF89a"
        + size
        + std::string("\xF7\0\0", 3)
        + palette
        + ","
        + std::string(4, '\0')
        + size
        + std::string("\0\x08", 2)
        + gifCodes(values)
        + ";";
    checkPicture(readGifPixels, picture, side, side, [&](const UINT32 x, const UINT32 y) {
        const UINT32 value = (UINT8)values[y * side + x];
        return value << 24 | (0xFF - value) << 16 | 0x11FF;
    });
}

TEST_CASE("Damaged GIF pictures don't give pixels, or give all of them")
{
    static const size_t dimensions = 6;
    static const size_t left = 26; // Behind a palette of 4 colors and the start of the picture
    const std::string picture = bytesOf(gif);
    checkDamaged(readGifPixels, picture, picture.size() - 1);
    checkDamaged(readGifPixels, bytesOf(gifWithPart), 0);
    CHECK(statusOf(readGifPixels, with(picture, 0, "GIF7")) == U_INVALID_IMAGE);
    CHECK(statusOf(readGifPixels, with(picture, dimensions, "\xFF\xFF\xFF\xFF")) == U_OUT_OF_MEMORY);
    CHECK(statusOf(readGifPixels, with(picture, left, "\x01")) == U_INVALID_IMAGE);
}

// A PCX picture of 5 x 2 pixels, whose rows have one byte more
std::string pcx(const char planes, const std::string & rows)
{
    std::string header("\x0A\x05\x01\x08\x02\0\x01\0\x06\0\x02\0", 12);
    header += std::string(53, '\0') + planes + std::string("\x06\0", 2) + std::string(60, '\0');
    return header + rows;
}

std::string pcxPalette()
{
    std::string palette = "\x0C";
    for (UINT32 i = 0; i < 0x100; i++)
        palette += std::string(1, (char)i) + (char)(0xFF - i) + '\x22';
    return palette;
}

TEST_CASE("PCX pictures with a palette and with three planes give their pixels")
{
    // Values from C0h on need a run also when they are single. A run can go over the planes of a row
    const std::string withPalette = pcx(1, std::string("\x01\xC4\x05\x00\xC1\xFE\xC5\x02", 8)) + pcxPalette();
    static const UINT8 values[2][5] = { { 0x01, 0x05, 0x05, 0x05, 0x05 }, { 0xFE, 0x02, 0x02, 0x02, 0x02 } };
    checkPicture(readPcxPixels, withPalette, 5, 2, [](const UINT32 x, const UINT32 y) {
        const UINT32 value = values[y][x];
        return value << 24 | (0xFF - value) << 16 | 0x22FF;
    });
    const std::string withPlanes = pcx(3,
                                       "\x11\xC8\x22\xC9\x33"
                                       "\xC6\x44\xC6\x55\xC5\x66\x77");
    checkPicture(readPcxPixels, withPlanes, 5, 2, [](const UINT32 x, const UINT32 y) {
        if (y == 1)
            return 0x445566FFU;
        if (x == 0)
            return 0x112233FFU;
        return x < 3 ? 0x222233FFU : 0x223333FFU;
    });
}

TEST_CASE("Damaged PCX pictures don't give pixels, or give all of them")
{
    static const size_t bitsPerPixel = 3;
    static const size_t right = 8;
    static const size_t planes = 65;
    static const size_t bytesPerRow = 66;
    const std::string picture = pcx(3, "\xCC\x11\xCC\x22\xCC\x33");
    const std::string withPalette = pcx(1, "\xC6\x11\xC6\x22") + pcxPalette();
    checkDamaged(readPcxPixels, picture, picture.size());
    checkDamaged(readPcxPixels, withPalette, withPalette.size());
    CHECK(statusOf(readPcxPixels, with(picture, bitsPerPixel, "\x01")) == U_NOT_IMPLEMENTED);
    CHECK(statusOf(readPcxPixels, with(picture, planes, "\x04")) == U_NOT_IMPLEMENTED);
    CHECK(statusOf(readPcxPixels, with(picture, bytesPerRow, "\x04")) == U_INVALID_IMAGE);
    CHECK(statusOf(readPcxPixels, with(picture, right, "\x01")) == U_INVALID_IMAGE);
    CHECK(statusOf(readPcxPixels, with(picture, right, "\xFF\xFE\xFF\xFE" + picture.substr(12, 54) + "\xFF\xFF"))
          == U_OUT_OF_MEMORY);
    // The palette is no part of the pixels
    CHECK(statusOf(readPcxPixels, pcx(1, "\xC6\x11") + pcxPalette()) == U_INVALID_IMAGE);
}

// A TGA picture of 3 x 2 pixels with an ID of two bytes
std::string tga(const char imageType, const char bitsPerPixel, const char flags, const std::string & values)
{
    std::string header("\x02\0", 2);
    header += imageType + std::string(9, '\0') + std::string("\x03\0\x02\0", 4) + bitsPerPixel + flags;
    return header + "ID" + values;
}

const char colors = 2;
const char packedColors = 10;
const char topToBottom = 0x20;
const std::string tgaPixels = "BGRbgr123"
                              "456789XYZ"; // Two rows

UINT32 tgaColor(const UINT32 x, const UINT32 y)
{
    static const UINT32 rows[2][3] = { { 0x524742FF, 0x726762FF, 0x333231FF },
                                       { 0x363534FF, 0x393837FF, 0x5A5958FF } };
    return rows[y][x];
}

TEST_CASE("TGA pictures give their pixels from the top, whichever row is the first")
{
    checkPicture(readTgaPixels, tga(colors, 24, topToBottom, tgaPixels), 3, 2, tgaColor);
    checkPicture(readTgaPixels, tga(colors, 24, 0, tgaPixels), 3, 2,
                 [](const UINT32 x, const UINT32 y) { return tgaColor(x, 1 - y); });
    // Two single pixels, a run of three over the end of the row, and a run that is longer than the picture
    const std::string packed = "\x01"
                               "BGRbgr"
                               "\x82"
                               "123"
                               "\xFF"
                               "XYZ";
    checkPicture(readTgaPixels, tga(packedColors, 24, topToBottom, packed), 3, 2,
                 [](const UINT32 x, const UINT32 y) { return y == 1 && x < 2 ? 0x333231FFU : tgaColor(x, y); });
}

TEST_CASE("The colors of TGA pictures with 16 bits go up to the brightest")
{
    const std::string values("\x00\x7C\xE0\x03\x1F\x00\xFF\x7F\x00\x80\x10\x42", 12);
    checkPicture(readTgaPixels, tga(colors, 16, topToBottom | 1, values), 3, 2,
                 [](const UINT32 x, const UINT32 y) {
                     static const UINT32 rows[2][3] = { { 0xFF0000FF, 0x00FF00FF, 0x0000FFFF },
                                                        { 0xFFFFFFFF, 0x000000FF, 0x838383FF } };
                     return rows[y][x];
                 });
}

TEST_CASE("The opacity of TGA pictures counts by its values, not by the flags")
{
    const std::string pixel = "\x11\x22\x33";
    std::string values = pixel + '\0' + pixel + "\x80";
    std::string withoutOpacity;
    for (int i = 0; i < 4; i++)
        values += pixel + "\xFF";
    for (int i = 0; i < 6; i++)
        withoutOpacity += pixel + '\0';
    for (const char flags : { topToBottom, (char)(topToBottom | 8) }) {
        CAPTURE((int)flags);
        checkPicture(readTgaPixels, tga(colors, 32, flags, values), 3, 2, [](const UINT32 x, const UINT32 y) {
            static const UINT32 firstRow[] = { 0x33221100, 0x33221180, 0x332211FF };
            return y == 0 ? firstRow[x] : 0x332211FFU;
        });
        checkPicture(readTgaPixels, tga(colors, 32, flags, withoutOpacity), 3, 2,
                     [](UINT32, UINT32) { return 0x332211FFU; });
    }
}

TEST_CASE("Damaged TGA pictures don't give pixels, or give all of them")
{
    static const size_t width = 12;
    const std::string picture = tga(colors, 24, 0, tgaPixels);
    const std::string packed = tga(packedColors, 24, 0,
                                   "\x82"
                                   "BGR"
                                   "\x82"
                                   "bgr");
    checkDamaged(readTgaPixels, picture, picture.size());
    checkDamaged(readTgaPixels, packed, packed.size());
    CHECK(statusOf(readTgaPixels, with(picture, width, std::string(2, '\0'))) == U_INVALID_IMAGE);
    CHECK(statusOf(readTgaPixels, with(picture, width, "\xFF\xFF\xFF\xFF")) == U_OUT_OF_MEMORY);
    // With a palette, gray, with 8 bits, and with the columns from the right
    CHECK(statusOf(readTgaPixels, with(picture, 1, "\x01")) == U_NOT_IMPLEMENTED);
    CHECK(statusOf(readTgaPixels, tga(3, 24, 0, tgaPixels)) == U_NOT_IMPLEMENTED);
    CHECK(statusOf(readTgaPixels, tga(colors, 8, 0, tgaPixels)) == U_NOT_IMPLEMENTED);
    CHECK(statusOf(readTgaPixels, tga(colors, 24, 0x10, tgaPixels)) == U_NOT_IMPLEMENTED);
}

// Pictures of 19 x 13 pixels: a lossless one with the colors of webpColor, a lossy one with its opacity in a chunk
// of its own, a lossy one without any, and an animation of two pictures
const char losslessWebp[] =
    "5249464654000000574542505650384C480000002F120003101F201048FC2D861821488168E35FC739C2C04E4B2C20287ACEF428"
    "387BA090B6B6A689B0258A6622FC6A2D843FA400228820A2FF4500F940AADB553C3B9D808DA2FF6C";
const char lossyWebpWithOpacity[] =
    "524946469000000057454250565038580A000000100000001200000C0000414C50481700000001B98CE87F8048DB66FEB5CEC3E8"
    "D969C4044C4031D445005650382052000000B003009D012A13000D003EED42B756A9A2A6A41801301D896C009D3284784F800061"
    "058E2A0000FEE93C411D447206748FD7EB0CE8DA105292CCCBB906F7499AFCA1753C75AB18DD6AC7CFFC877DDCA00000";
const char lossyWebp[] =
    "524946465E000000574542505650382052000000F003009D012A13000D003EED42B756A9A2A6A41801301D896C009D3284784F80"
    "44AB0181446C31C000FEE93C411D447206748FD7EAD4590F3982B0931E9F70F7CDBE5697CED1B4DF739AD2A2BC1AC8780000";
const char animatedWebp[] =
    "52494646A200000057454250565038580A000000020000001200000C0000414E494D06000000FFFFFFFF0000414E4D4638000000"
    "0000000000001200000C0000640000025650384C1F0000002F12000300B98CE87FECA2E8D1FF809080F0C1FFBF9A3A0D831C1380"
    "14CA2200414E4D46360000000000000000001200000C0000640000005650384C1E0000002F12000300B98CE87FEC220AD2FF8090"
    "80E0FF714DEDFF1CC40410A11601";

const UINT32 webpWidth = 19;
const UINT32 webpHeight = 13;

UINT32 webpColor(const UINT32 x, const UINT32 y)
{
    static const UINT32 colors[] = { 0x14283CFF, 0x50647880, 0x8CA0B400, 0xC8DCF0FF };
    return colors[(x / 3 + y) % 4];
}

TEST_CASE("Lossless WebP pictures give their pixels, also the colors of transparent ones")
{
    checkPicture(readWebpPixels, bytesOf(losslessWebp), webpWidth, webpHeight, webpColor);
}

TEST_CASE("Lossy WebP pictures give their pixels, with their opacity if they have one")
{
    static const struct {
        const char* hex;
        UINT32 crc; // Of the colors of all pixels
        UINT32 first;
        UINT32 inside; // At 7, 5
        UINT32 last;
    } cases[] = {
        { lossyWebpWithOpacity, 0x09D5EC5E, 0x1F03B1FF, 0x59648C9B, 0xE4E3290F },
        { lossyWebp, 0x0525A34D, 0x1E04AFFF, 0x57668AFF, 0xE1E527FF },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        PicturePixels pixels;
        REQUIRE(readWebpPixels(toBytes(bytesOf(cases[i].hex)), pixels) == U_SUCCESS);
        REQUIRE(pixels.width == webpWidth);
        REQUIRE(pixels.height == webpHeight);
        REQUIRE(pixels.colors.size() == (size_t)webpWidth * webpHeight * PICTURE_BYTES_PER_PIXEL);
        CHECK(colorAt(pixels, 0, 0) == cases[i].first);
        CHECK(colorAt(pixels, 7, 5) == cases[i].inside);
        CHECK(colorAt(pixels, webpWidth - 1, webpHeight - 1) == cases[i].last);
        CHECK((UINT32)crc32(0, pixels.colors.data(), (uInt)pixels.colors.size()) == cases[i].crc);
    }
}

TEST_CASE("Animated, large and damaged WebP pictures don't give pixels, or give all of them")
{
    static const size_t losslessDimensions = 21;
    static const size_t lossyDimensions = 26;
    const std::string lossless = bytesOf(losslessWebp);
    checkDamaged(readWebpPixels, lossless, lossless.size());
    checkDamaged(readWebpPixels, bytesOf(lossyWebpWithOpacity), bytesOf(lossyWebpWithOpacity).size());
    checkDamaged(readWebpPixels, bytesOf(lossyWebp), bytesOf(lossyWebp).size());
    CHECK(statusOf(readWebpPixels, bytesOf(animatedWebp)) == U_NOT_IMPLEMENTED);
    CHECK(statusOf(readWebpPixels, with(lossless, 0, "RIFX")) == U_INVALID_IMAGE);
    // 2800h and 3FFFh pixels in each direction are more than PICTURE_MAX_PIXELS, and 2000h x A00h are as many
    CHECK(statusOf(readWebpPixels, with(lossless, losslessDimensions, std::string("\xFF\xE7\xFF\x19", 4)))
          == U_OUT_OF_MEMORY);
    CHECK(statusOf(readWebpPixels, with(bytesOf(lossyWebp), lossyDimensions, std::string("\x00\x28\x00\x28", 4)))
          == U_OUT_OF_MEMORY);
    CHECK(statusOf(readWebpPixels, with(lossless, losslessDimensions, std::string("\xFF\xDF\x7F\x12", 4)))
          == U_INVALID_IMAGE);
    const std::string largest = with(bytesOf(lossyWebp), lossyDimensions, "\xFF\x3F\xFF\x3F");
    CHECK(statusOf(readWebpPixels, largest) == U_OUT_OF_MEMORY);
    std::string withOpacity = bytesOf(lossyWebpWithOpacity);
    static const size_t extendedDimensions = 24;
    const size_t dimensions = withOpacity.find("\x9D\x01\x2A") + 3;
    withOpacity = with(withOpacity, dimensions, "\xFF\x3F\xFF\x3F");
    CHECK(statusOf(readWebpPixels, withOpacity) == U_INVALID_IMAGE); // The two headers don't agree
    withOpacity = with(withOpacity, extendedDimensions, std::string("\xFE\x3F\x00\xFE\x3F\x00", 6));
    CHECK(statusOf(readWebpPixels, withOpacity) == U_OUT_OF_MEMORY);
}

TEST_SUITE_END();

} // namespace
