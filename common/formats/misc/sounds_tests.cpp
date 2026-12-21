/* sounds_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Tests of sounds.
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
#include "sounds.h"

namespace {

TEST_SUITE_BEGIN("sounds");

static std::string number(const UINT64 value, const size_t size)
{
    std::string bytes(size, '\0');
    put(bytes, 0, value, size);
    return bytes;
}

static std::string chunk(const std::string & name, const std::string & data)
{
    return name + number(data.size(), 4) + data + std::string(data.size() % 2, '\0');
}

// 8-bit samples of one channel, 1000 of them in a second
static std::string formatChunk(const UINT16 encoding = WAVE_ENCODING_PCM)
{
    return chunk(
        "fmt ",
        number(encoding, 2) + number(1, 2) + number(1000, 4) + number(1000, 4) + number(1, 2) + number(8, 2));
}

static std::string sound(const std::string & chunks, const UINT32 extraSize = 0)
{
    return "RIFF" + number(4 + chunks.size() + extraSize, 4) + "WAVE" + chunks;
}

TEST_CASE("A WAVE sound is an item with its format and duration")
{
    const std::string samples = chunk("data", std::string(1251, '\x80'));
    const std::string info = "Encoding: PCM\nChannels: 1\nSample rate: 1000 Hz\nBits per sample: 8";
    const struct {
        std::string data;
        std::string duration;
        std::string info;
    } cases[] = {
        { sound(formatChunk() + samples), "1.3 s", info },
        { sound(formatChunk() + samples + chunk("LIST", "text")), "1.3 s", info },
        // The size in the header is larger than the sound
        { sound(formatChunk() + chunk("data", std::string(1240, '\x80')), 4), "1.2 s", info },
        { sound(formatChunk(3) + samples), "1.3 s", "Encoding: 3h\nChannels: 1" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const UByteArray image = imageWithControllerFirmware("text" + cases[i].data + "xx");
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        REQUIRE(countItems(model, Types::Sound) == 1);
        const UModelIndex index = firstItem(model, Types::Sound);
        CHECK(model.name(index) == UString("WAVE sound"));
        CHECK(itemTypeToUString(Types::Sound) == UString("Sound"));
        CHECK(str(model.text(index)) == cases[i].duration);
        CHECK(model.fullSize(index) == cases[i].data.size());
        const std::string expected = "Duration: " + cases[i].duration + "\n" + cases[i].info;
        CHECK(str(model.info(index)).find(expected) != std::string::npos);
    }
}

TEST_CASE("Data with the signature of a WAVE sound that has no format or no samples is none")
{
    const std::string samples = chunk("data", "samples!");
    std::string manyChunks;
    for (UINT32 i = 0; i < RIFF_MAX_CHUNKS; i++)
        manyChunks += chunk("text", "x");
    std::string noRate = formatChunk();
    noRate.replace(sizeof(RIFF_CHUNK) + 8, 4, 4, '\0');
    const std::string cases[] = {
        sound(samples),
        sound(formatChunk()),
        sound(formatChunk() + chunk("data", "")),
        sound(chunk("fmt ", "short") + samples),
        sound(noRate + samples),
        sound(manyChunks + formatChunk() + samples),
        // The samples go on behind the sound, and behind the data
        sound(formatChunk()) + samples,
        sound(formatChunk() + "data" + number(0x100000, 4), 0x100000),
        "RIFF" + number(0x1000, 4) + "WEBP" + formatChunk() + samples,
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const UByteArray image = imageWithControllerFirmware("text" + cases[i]);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        CHECK(countItems(model, Types::Sound) == 0);
        CHECK_FALSE(hasMessage(parser, "overlaps the end of data"));
    }
}

TEST_CASE("A WAVE sound stays with its file outside a volume, which the brute-force search finds")
{
    const std::string wave = sound(formatChunk() + chunk("data", "samples!"));
    const std::string file = ffsFile(0x41, EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, wave));
    // The data of a padding file is a raw area, in which the normal parse finds no files
    const std::string data = std::string(8, '\x3C') + file + std::string(8, '\x3C');
    const UByteArray image = toBytes(topVolume({ ffsFile(0xFF, EFI_FV_FILETYPE_PAD, data) }));
    TreeModel normalModel;
    TreeModel model;
    FfsParser normal(&normalModel);
    FfsParser parser(&model);
    REQUIRE(normal.parse(image) == U_SUCCESS);
    parser.setBruteForce(true);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    REQUIRE(countItems(normalModel, Types::Sound) == 1);
    // The item of the normal parse is marked for removal, and the one in the file follows it
    CHECK(countItems(model, Types::Sound) == 2);
    CHECK(countItems(model, Types::File) == countItems(normalModel, Types::File) + 1);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_SUITE_END();

}
