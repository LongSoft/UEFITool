/* asus_gpnv_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the parser of ASUS's GPNV stores.
 */

#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/parsed_image.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffsparser.h"
#include "../../parsercontext.h"
#include "../../parserinvariants.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "../../utility.h"
#include "../formats.h"
#include "../uefi/uefi_file.h"
#include "../uefi/uefi_section.h"
#include "asus_gpnv.h"

namespace {

TEST_SUITE_BEGIN("asus_gpnv");

static std::string block(const std::string & name, const char state, const std::string & data)
{
    std::string bytes = "GPNV" + std::string(2, '\0') + state + name;
    bytes.resize(12, '\0');
    bytes += data;
    put(bytes, 4, bytes.size(), 2);
    return bytes;
}

static std::string threeBlocks()
{
    return block("ABC1", 0, "SERIAL1")
        + block("_XY", 1, std::string(0x100, '\xFF'))
        + block("ABC1", 1, "SERIAL22");
}

static std::string inImage(const std::string & bytes)
{
    return std::string(0x100, '\x5A') + bytes + std::string(0x100, '\xFF') + ffsVolume(std::vector<std::string>());
}

TEST_CASE("A GPNV store shows the names and states of its blocks, and nothing of what they hold")
{
    const Parsed image(inImage(threeBlocks()));
    const TreeModel & model = image.model;
    REQUIRE(countItems(model, Types::GpnvStore) == 1);
    const UModelIndex index = firstItem(model, Types::GpnvStore);
    CHECK(str(model.name(index)) == "GPNV store");
    CHECK(model.base(index) == 0x100);
    // The free space behind the blocks isn't a part of it
    CHECK(model.fullSize(index) == threeBlocks().size());
    CHECK(str(model.info(index)).find("\nBlocks: 3\nCurrent blocks: _XY, ABC1") != std::string::npos);
    REQUIRE(pinsOf(model, index).size() == 1);
    CHECK(pinsOf(model, index)[0].reason == PinReasons::WrittenAtRunTime);

    const struct {
        const char* name;
        const char* state;
        UINT32 offset;
        UINT32 bodySize;
    } expected[] = {
        { "ABC1", "Old", 0, 7 },
        { "_XY", "Current", 0x13, 0x100 },
        { "ABC1", "Current", 0x11F, 8 },
    };
    REQUIRE(model.rowCount(index) == 3);
    for (int i = 0; i < 3; i++) {
        CAPTURE(i);
        const UModelIndex item = model.index(i, 0, index);
        CHECK(model.type(item) == Types::GpnvBlock);
        CHECK(str(model.name(item)) == expected[i].name);
        CHECK(str(model.text(item)) == expected[i].state);
        CHECK(model.offset(item) == expected[i].offset);
        CHECK(model.headerSize(item) == 12);
        CHECK(model.bodySize(item) == expected[i].bodySize);
        CHECK(str(model.info(item)).find(std::string("\nState: ") + expected[i].state) != std::string::npos);
        CHECK(str(model.info(item)).find("SERIAL") == std::string::npos);
    }
}

TEST_CASE("A GPNV store without current blocks names none")
{
    const Parsed image(inImage(block("ABC1", 0, "data")));
    const UModelIndex index = firstItem(image.model, Types::GpnvStore);
    REQUIRE(index.isValid());
    CHECK(str(image.model.info(index)).find("Blocks: 1") != std::string::npos);
    CHECK(str(image.model.info(index)).find("Current blocks") == std::string::npos);
}

TEST_CASE("The size of a GPNV store ends at the first block that isn't sound")
{
    const std::string good = block("ABC1", 1, "data");
    const auto changed = [&good](const size_t offset, const char value) {
        std::string bytes = good;
        bytes[offset] = value;
        return bytes;
    };
    // Another vendor's area of the same signature has the size of the area where this one has size and state, and
    // zeros and free space behind it
    const std::string other =
        std::string("GPNV\x00\x20\x00\x00", 8) + std::string(8, '\0') + std::string(0x2000, '\xFF');
    const struct {
        std::string data;
        size_t size;
    } cases[] = {
        { good, 16 },
        { good + good, 32 },
        { good + std::string(16, '\xFF'), 16 },
        { good + "data" + good, 16 },
        { good + good.substr(0, 15), 16 },
        { good + good.substr(0, 11), 16 },
        { block("ABC1", 1, ""), 12 },
        { block("A", 1, ""), 12 },
        { block("~!0z", 0, ""), 12 },
        { good.substr(0, 15), 0 },
        { changed(0, 'g'), 0 },
        { changed(4, 11), 0 },
        { changed(4, 17), 0 },
        { changed(6, 2), 0 },
        { changed(6, '\xFF'), 0 },
        { changed(7, '\0'), 0 },
        { changed(8, '\0'), 0 },
        { changed(8, ' '), 0 },
        { changed(8, '\x7F'), 0 },
        { changed(8, '\xFF'), 0 },
        { changed(11, 'E'), 0 },
        { other, 0 },
        { "GPNV_" + std::string(0xFFFF, '\xFF'), 0 },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const UByteArray data = toBytes(cases[i].data);
        TreeModel model;
        ParserContext context(&model);
        RawAreaSearch search(context, data);
        CHECK(asusGpnvSize(search, 0) == cases[i].size);
    }
}

TEST_CASE("A GPNV store behind the files of a volume is an item of the volume")
{
    const std::string bytes = threeBlocks();
    std::string image = ffsVolume({ ffsFile(0x51, EFI_FV_FILETYPE_RAW, "content1") }, 0x8000);
    image.replace(0x4000, bytes.size(), bytes);
    const Parsed parsed(image);
    const UModelIndex index = firstItem(parsed.model, Types::GpnvStore);
    REQUIRE(index.isValid());
    CHECK(parsed.model.type(parsed.model.parent(index)) == Types::Volume);
    CHECK(parsed.model.base(index) == 0x4000);
    CHECK(parsed.messagesWith("Non-UEFI data") == 0);
}

TEST_CASE("The brute-force search finds a GPNV store in a file outside a volume")
{
    const std::string file = ffsFile(0x41, EFI_FV_FILETYPE_FREEFORM,
                                     ffsSection(EFI_SECTION_RAW, threeBlocks() + std::string(8, '\xFF')));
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
    REQUIRE(countItems(normalModel, Types::GpnvStore) == 1);
    // The items of the normal parse are marked for removal, and those in the file follow them
    CHECK(countItems(model, Types::GpnvStore) == 2);
    CHECK(countItems(model, Types::File) == countItems(normalModel, Types::File) + 1);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_SUITE_END();

}
