/* uefi_startup_ap_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the parser of the startup data of the other processors.
 */

#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffsparser.h"
#include "../../parserinvariants.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "uefi_file.h"
#include "uefi_startup_ap.h"

namespace {

TEST_SUITE_BEGIN("uefi_startup_ap");

static std::string startupApData()
{
    return std::string(STARTUP_AP_DATA_X86_128K.constData(), STARTUP_AP_DATA_SIZE);
}

TEST_CASE("Startup AP data in a padding file is an item of its own, with the data behind it next to it")
{
    const std::string manifest = keyManifestV2();
    for (int i = 0; i < 2; i++) {
        CAPTURE(i);
        const bool withManifest = i != 0;
        const std::string manifestBytes = withManifest ? manifest : std::string();
        const std::string behind = std::string(0x30, '\xFF') + manifestBytes;
        const std::vector<std::string> files(
            1, ffsFile(0xFF, EFI_FV_FILETYPE_PAD, std::string(0x20, '\xFF') + startupApData() + behind));
        const UByteArray image = toBytes(topVolume(files));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        const UModelIndex data = firstItem(model, Types::StartupApDataEntry);
        REQUIRE(data.isValid());
        CHECK(model.name(data) == UString("Startup AP data"));
        CHECK(model.rowCount(data) == 0);
        CHECK(model.bodySize(data) == STARTUP_AP_DATA_SIZE);
        CHECK(str(model.info(data)).find("Jump target: F000:FFD0") != std::string::npos);
        CHECK(model.fixed(data));
        const UModelIndex file = data.parent();
        CHECK(model.name(file) == UString("Startup AP data padding file"));
        REQUIRE(model.rowCount(file) == 3 + withManifest);
        CHECK(model.type(model.index(0, 0, file)) == Types::FreeSpace);
        CHECK(model.index(1, 0, file) == data);
        CHECK(model.subtype(model.index(2, 0, file)) == Subtypes::OnePadding);
        if (withManifest) {
            // Nothing finds a padding file by its GUID, so what it holds stays at its address
            CHECK(model.type(model.index(3, 0, file)) == Types::BootGuardKeyManifest);
            CHECK(model.fixed(model.index(3, 0, file)));
        }
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("Without the parsers of data that isn't UEFI PI, startup AP data is data of its padding file")
{
    // A search for the data alone would find nothing, which would leave the body behind the free space uncovered
    const std::vector<std::string> files(
        1,
        ffsFile(0xFF, EFI_FV_FILETYPE_PAD,
                std::string(0x20, '\xFF') + startupApData() + std::string(0x30, '\xFF')));
    const UByteArray image = toBytes(topVolume(files));
    TreeModel model;
    FfsParser parser(&model);
    parser.setNonPiParsing(false);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(image).empty());
    CHECK_FALSE(firstItem(model, Types::StartupApDataEntry).isValid());
    const UModelIndex file = firstItem(model, Types::File);
    REQUIRE(file.isValid());
    CHECK(model.name(file) == UString("Non-empty padding file"));
    REQUIRE(model.rowCount(file) == 2);
    CHECK(model.type(model.index(0, 0, file)) == Types::FreeSpace);
    CHECK(model.subtype(model.index(1, 0, file)) == Subtypes::DataPadding);
}

TEST_CASE("Startup AP data is found behind other data too, but not in the header of a volume")
{
    // The vector can also stand in the first 16 bytes of a volume, which its header keeps for it. The vector's
    // words add up to zero, so the header's checksum stays right
    std::string volume = ffsVolume(
        std::vector<std::string>(1,
                                 ffsFile(0xFF, EFI_FV_FILETYPE_PAD,
                                         std::string(0x11, '\x3C') + startupApData() + std::string(8, '\xFF'))),
        0x1000);
    volume.replace(0, STARTUP_AP_DATA_SIZE, startupApData());
    const UByteArray image = toBytes(std::string(0x1000, '\xFF') + volume);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(countItems(model, Types::Volume) == 1);
    REQUIRE(countItems(model, Types::StartupApDataEntry) == 1);
    const UModelIndex data = firstItem(model, Types::StartupApDataEntry);
    CHECK(model.type(data.parent()) == Types::Padding);
    CHECK(model.offset(data) == 0x11);
    CHECK(model.name(data.parent().parent()) == UString("Non-empty padding file"));
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("Startup AP data is pinned to its address, not to the padding file it lies in")
{
    const std::vector<std::string> files(
        1,
        ffsFile(0xFF, EFI_FV_FILETYPE_PAD,
                std::string(0x20, '\xFF') + startupApData() + std::string(0x30, '\xFF')));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(topVolume(files))) == U_SUCCESS);
    const UModelIndex data = firstItem(model, Types::StartupApDataEntry);
    REQUIRE(data.isValid());
    CHECK(pinCount(model, data, PinReasons::LocatedByAddress) == 1);
    CHECK(pinCount(model, data.parent(), PinReasons::LocatedByAddress) == 0);
}

TEST_SUITE_END();

}
