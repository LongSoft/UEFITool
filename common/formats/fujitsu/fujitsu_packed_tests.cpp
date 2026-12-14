/* fujitsu_packed_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the parser of Fujitsu's packed data.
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
#include "fujitsu_packed.h"

TEST_SUITE_BEGIN("fujitsu_packed");

// An FFSv2 volume of 10800h bytes with the file of compressedFixedFile, in two pieces of Tiano compression
static const char* compressedVolumePieces[] = {
    "9D0000000000010001345454E03B33FEFF9C81D7A8D0A44895DA376874AE7805F5280EFA95AF011068746B8B9131B927"
    "DE35BC5CFC62004A289789CF673D3BBA6BE5C38F6D5DE345596FBF6DD663EF3C591879F96CD96BFBBFAB68BFAD515C47"
    "A95188000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000"
    "0000000000000000000000000000000000001FC000",
    "0D00000000080000000928044BFC75E74700100C00",
};

// A stream of EFI 1.1 compression that holds the data as it is: one block, whose code for every byte is the byte
static std::string efiStream(const std::string & data)
{
    const struct {
        UINT32 bits;
        UINT32 value;
    } start[] = { { 16, (UINT32)data.size() }, // The number of codes in the block
                  { 5, 0 },
                  { 5, 10 },  // All code lengths are 8
                  { 9, 256 }, // The number of codes with a length
                  { 4, 0 },
                  { 4, 0 } }; // No positions
    std::vector<bool> bits;
    for (size_t i = 0; i < sizeof(start) / sizeof(start[0]); i++) {
        for (UINT32 bit = start[i].bits; bit-- > 0;)
            bits.push_back(((start[i].value >> bit) & 1) != 0);
    }
    for (size_t i = 0; i < data.size(); i++) {
        for (UINT32 bit = 8; bit-- > 0;)
            bits.push_back((((UINT8)data[i] >> bit) & 1) != 0);
    }
    std::string stream(8 + bits.size() / 8 + 4, '\0');
    put(stream, 0, stream.size() - 8, 4);
    put(stream, 4, data.size(), 4);
    for (size_t i = 0; i < bits.size(); i++) {
        if (bits[i])
            stream[8 + i / 8] = (char)((UINT8)stream[8 + i / 8] | (0x80 >> (i % 8)));
    }
    return stream;
}

TEST_CASE("Packed data of Fujitsu is unpacked and searched like other raw data")
{
    struct Case {
        int damage; // Where a bit is changed, or -1
        bool found;
        bool unpacked;
    };
    const Case cases[] = {
        { -1, true, true },     { 0x00, false, false }, // The number of pieces
        { 0x04, false, false },                         // The size of all of them when unpacked
        { 0x08, false, false },                         // The size of the block
        { 0x10, false, false },                         // The size of the first piece
        { 0x20, true, false },                          // Its data
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const std::string first = bytesOfHex(compressedVolumePieces[0]);
        const std::string second = bytesOfHex(compressedVolumePieces[1]);
        std::string block(12, '\0');
        put(block, 0, 2, 4);
        put(block, 4, 0x10800, 4);
        std::string sizes(8, '\0');
        put(sizes, 0, 0x10000, 4);
        put(sizes, 4, first.size(), 4);
        block += sizes + first;
        put(sizes, 0, 0x800, 4);
        put(sizes, 4, second.size(), 4);
        block += sizes + second;
        put(block, 8, block.size(), 4);
        if (cases[i].damage >= 0)
            block[cases[i].damage] ^= 1;
        TreeModel model;
        FfsParser parser(&model);
        const UByteArray image = toBytes(std::string(0x40, '\xFF')
                                         + block
                                         + std::string(0x100, '\xFF')
                                         + ffsVolume(std::vector<std::string>()));
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        const UModelIndex item = firstItem(model, Types::VendorData);
        REQUIRE(item.isValid() == cases[i].found);
        CHECK(hasMessage(parser, "Fujitsu packed data can't be unpacked")
              == (cases[i].found && !cases[i].unpacked));
        CHECK(countItems(model, Types::File) == (cases[i].unpacked ? 1 : 0));
        if (!cases[i].found)
            continue;
        CHECK(model.subtype(item) == Subtypes::FujitsuVendorData);
        CHECK(str(model.name(item)) == "Fujitsu packed data");
        CHECK(model.base(item) == 0x40);
        CHECK(model.fullSize(item) == block.size());
        CHECK(str(model.info(item)).find("Number of pieces: 2\nUnpacked size: 10800h (67584)")
              != std::string::npos);
        REQUIRE(model.rowCount(item) == (cases[i].unpacked ? 1 : 0));
        if (!cases[i].unpacked)
            continue;
        CHECK(model.uncompressedData(item).size() == 0x10800);
        CHECK(model.type(model.index(0, 0, item)) == Types::Volume);
    }
}

TEST_CASE("Fujitsu's packed data holds a PE32 image, or a padding if nothing is known in it")
{
    const std::string section = pe32Section(0, 0x2022, 0);
    const struct {
        std::string data;
        const char* info;
        UINT8 type;
    } cases[] = {
        { std::string(8, '\0') + "$_IFLASH_INI_IMG" + std::string(0x40, 'i'),
          "Contents: Insyde flash tool settings\nNumber of pieces: 1\nUnpacked size: 58h (88)", Types::Padding },
        { section.substr(sizeof(EFI_COMMON_SECTION_HEADER)), "Number of pieces: 1\nUnpacked size: 148h (328)",
          Types::ExecutableImage },
        { std::string(0x80, 'x'), "Number of pieces: 1\nUnpacked size: 80h (128)", Types::Padding },
        { "MZ" + std::string(0x80, 'x'), "Number of pieces: 1\nUnpacked size: 82h (130)", Types::Padding }
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const std::string stream = efiStream(cases[i].data);
        std::string block(20, '\0');
        put(block, 0, 1, 4);
        put(block, 4, cases[i].data.size(), 4);
        put(block, 8, block.size() + stream.size(), 4);
        put(block, 12, cases[i].data.size(), 4);
        put(block, 16, stream.size(), 4);
        TreeModel model;
        FfsParser parser(&model);
        const UByteArray image = toBytes(std::string(0x40, '\xFF')
                                         + block
                                         + stream
                                         + std::string(0x100, '\xFF')
                                         + ffsVolume(std::vector<std::string>()));
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        const UModelIndex item = firstItem(model, Types::VendorData);
        REQUIRE(item.isValid());
        CHECK(model.uncompressedData(item) == toBytes(cases[i].data));
        CHECK(str(model.text(item)) == "");
        CHECK(str(model.info(item)).find(cases[i].info) != std::string::npos);
        CHECK(str(model.info(item)).find("DOS signature") == std::string::npos);
        REQUIRE(model.rowCount(item) == 1);
        const UModelIndex child = model.index(0, 0, item);
        REQUIRE(model.type(child) == cases[i].type);
        CHECK(model.body(child) == toBytes(cases[i].data));
        if (cases[i].type == Types::Padding)
            continue;
        CHECK(str(model.name(child)) == "PE32 image");
        CHECK(model.subtype(child) == Subtypes::Pe32ExecutableImage);
        CHECK(str(model.info(child)).find("\nDOS signature: 5A4Dh\n") != std::string::npos);
    }
}

TEST_SUITE_END();
