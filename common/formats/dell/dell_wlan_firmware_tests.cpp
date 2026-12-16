/* dell_wlan_firmware_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the parser of Absolute's packed agent.
 */

#include <cstddef>
#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../compression/tiano.h"
#include "../../ffsparser.h"
#include "../../parserinvariants.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "../uefi/uefi_file.h"
#include "../uefi/uefi_section.h"
#include "dell_wlan_firmware.h"

namespace {

TEST_SUITE_BEGIN("dell_wlan_firmware");

// "Dell WLAN firmware data " six times, as an XZ stream with a CRC32 check
static const std::string
    stream("\xFD\x37\x7A\x58\x5A\x00\x00\x01\x69\x22\xDE\x36\x02\x00\x21\x01\x00\x00\x00\x00\x37\x27"
           "\x97\xD6\xE0\x00\x8F\x00\x1F\x5D\x00\x22\x19\x49\x98\x20\x2B\x93\x1B\x56\x3B\x1D\x9B\x61"
           "\x02\x78\x99\xB2\x94\x1C\xE7\x3D\xCE\x89\x94\x5E\xEE\x07\xCF\xC7\x30\x00\x00\x00\x5F\x19"
           "\x62\x8E\x00\x01\x37\x90\x01\x00\x00\x00\xBD\xA3\x90\xB3\x3E\x30\x0D\x8B\x02\x00\x00\x00"
           "\x00\x01\x59\x5A",
           92);

static std::string unpackedText()
{
    std::string text;
    for (int i = 0; i < 6; i++)
        text += "Dell WLAN firmware data ";
    return text;
}

static std::string entry(const std::string & xz, const UINT32 unpackedSize)
{
    std::string header(sizeof(DELL_WLAN_FIRMWARE_HEADER), '\0');
    put(header, offsetof(DELL_WLAN_FIRMWARE_HEADER, Signature), DELL_WLAN_FIRMWARE_SIGNATURE, 4);
    put(header, offsetof(DELL_WLAN_FIRMWARE_HEADER, Unknown1), 0x25, 4);
    put(header, offsetof(DELL_WLAN_FIRMWARE_HEADER, Unknown2), 0x5C, 4);
    put(header, offsetof(DELL_WLAN_FIRMWARE_HEADER, CompressedSize), xz.size(), 4);
    put(header, offsetof(DELL_WLAN_FIRMWARE_HEADER, UncompressedSize), unpackedSize, 4);
    return header + xz;
}

TEST_CASE("Dell's WLAN firmware entries follow each other, and each is unpacked")
{
    const std::string text = unpackedText();
    const std::string one = entry(stream, text.size());
    const UByteArray image = imageWithControllerFirmware("data" + one + one + "data");
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(image).empty());
    CHECK(countItems(model, Types::DellWlanFirmware) == 2);
    CHECK_FALSE(hasMessage(parser, "Dell WLAN firmware can't be unpacked"));
    const UModelIndex index = firstItem(model, Types::DellWlanFirmware);
    REQUIRE(index.isValid());
    CHECK(str(model.name(index)) == "Dell WLAN firmware");
    CHECK(str(model.text(index)) == "");
    CHECK(model.header(index).size() == (int)sizeof(DELL_WLAN_FIRMWARE_HEADER));
    CHECK(model.fullSize(index) == one.size());
    CHECK(str(model.info(index))
              .find("Unknown 1: 25h\nUnknown 2: 5Ch\nCompression algorithm: XZ\nUncompressed size: 90h (144)")
          != std::string::npos);
    CHECK(model.uncompressedData(index) == toBytes(text));
    REQUIRE(model.rowCount(index) == 1);
    const UModelIndex child = model.index(0, 0, index);
    CHECK(model.type(child) == Types::Padding);
    CHECK(model.body(child) == toBytes(text));
}

TEST_CASE("An entry that can't be unpacked is an error, and data that only start like one stay what they are")
{
    const std::string text = unpackedText();
    std::string damaged = stream;
    damaged[40] = (char)(damaged[40] ^ 1);
    std::string noXz = stream;
    noXz[1] = 'x';
    std::string tooLong = entry(stream, text.size());
    put(tooLong, offsetof(DELL_WLAN_FIRMWARE_HEADER, CompressedSize), 0x7FFFFFF0, 4);
    const struct {
        std::string data;
        bool found;
    } cases[] = {
        { entry(damaged, text.size()), true }, { entry(stream, text.size() + 1), true },
        { entry(noXz, text.size()), false },   { tooLong, false },
        { entry(stream, 0), false },           { entry(stream, DELL_WLAN_FIRMWARE_MAX_UNPACKED + 1), false },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const UByteArray image = imageWithControllerFirmware("data" + cases[i].data + "data");
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        const int entries = cases[i].found ? 1 : 0;
        CHECK(countItems(model, Types::DellWlanFirmware) == entries);
        CHECK(hasMessage(parser, "Dell WLAN firmware can't be unpacked to the size its header gives")
              == cases[i].found);
        if (!cases[i].found)
            continue;
        CHECK(model.rowCount(firstItem(model, Types::DellWlanFirmware)) == 0);
    }
}

TEST_CASE("Dell's WLAN firmware moves with its section, also in compressed data")
{
    const std::string section = ffsSection(EFI_SECTION_RAW, entry(stream, unpackedText().size()));
    const UByteArray packed = tianoCompress(toBytes(section), COMPRESSION_ALGORITHM_EFI11);
    std::vector<std::string> files(1, ffsFile(0x47, EFI_FV_FILETYPE_FREEFORM, section));
    files.push_back(ffsFile(0x48, EFI_FV_FILETYPE_FREEFORM, compressedSection(packed, (UINT32)section.size())));
    const UByteArray image = toBytes(topVolume(files));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(image).empty());
    REQUIRE(countItems(model, Types::DellWlanFirmware) == 2);
    // Unpacked data are made at run time, so nothing in them has a place of its own in the flash
    const UModelIndex volume = firstItem(model, Types::Volume);
    for (int i = 0; i < 2; i++) {
        CAPTURE(i);
        const UModelIndex file = model.index(i, 0, volume);
        const UModelIndex index = firstItem(model, Types::DellWlanFirmware, file);
        REQUIRE(model.rowCount(index) == 1);
        CHECK_FALSE(model.fixed(file));
        CHECK_FALSE(model.fixed(index));
        CHECK_FALSE(model.fixed(model.index(0, 0, index)));
    }
}

TEST_SUITE_END();

}
