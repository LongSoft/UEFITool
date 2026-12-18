/* insyde_fdc_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the parser of Insyde's copy of the factory data.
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
#include "../uefi/uefi_volume.h"
#include "insyde_fdc.h"

namespace {

TEST_SUITE_BEGIN("insyde_fdc");

#define TEST_STORE_SIZE 0x200

// A store with the header of an NVRAM volume and what is in it, then blank bytes
static std::string fdcStore(const std::string & content, const UINT32 size = TEST_STORE_SIZE)
{
    std::string store(8, '\0');
    put(store, offsetof(INSYDE_FDC_STORE_HEADER, Signature), INSYDE_FDC_STORE_SIGNATURE, 4);
    put(store, offsetof(INSYDE_FDC_STORE_HEADER, Size), size, 4);
    store += nvramVolume(std::string()).substr(0, sizeof(INSYDE_FDC_STORE_HEADER) - store.size()) + content;
    store.resize(TEST_STORE_SIZE, '\xFF');
    return store;
}

static std::string vssStore(const UINT32 size)
{
    std::string store = std::string("$VSS") + std::string(4, '\0') + "\x5A\xFE" + std::string(6, '\0');
    put(store, 4, size, 4);
    return store + vss2Variable("Setup", "abcde");
}

// The store between two volumes
static UByteArray imageWith(const std::string & store)
{
    return toBytes(ffsVolume(std::vector<std::string>())
                   + std::string(0x21, '\x11')
                   + store
                   + std::string(0x10, '\x22')
                   + ffsVolume(std::vector<std::string>(1, ffsFile(0x51, EFI_FV_FILETYPE_RAW, "abc")), 0x1000));
}

TEST_CASE("A store outside an NVRAM volume isn't taken for the volume whose header it holds")
{
    // The length of that volume runs over what follows the store
    const UByteArray image = imageWith(fdcStore(vssStore(0xFFFFFFFF)));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex index = firstItem(model, Types::FdcStore);
    REQUIRE(index.isValid());
    CHECK(str(model.name(index)) == "Insyde FDC store");
    CHECK(model.fullSize(index) == TEST_STORE_SIZE);
    CHECK(model.headerSize(index) == sizeof(INSYDE_FDC_STORE_HEADER));
    CHECK(model.fixed(index));
    CHECK(countItems(model, Types::VssEntry) == 1);
    CHECK(str(model.text(firstItem(model, Types::VssEntry))) == "Setup");
    CHECK(countItems(model, Types::Volume) == 2);
    CHECK(countItems(model, Types::File) == 1);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("A variable store that states another size than it has is as large as the rest of the FDC store")
{
    const UINT32 restSize = TEST_STORE_SIZE - sizeof(INSYDE_FDC_STORE_HEADER);
    const UINT32 sizes[] = { 0xFFFFFFFF, 0x10000, restSize, restSize - 0x10 };
    for (size_t i = 0; i < sizeof(sizes) / sizeof(sizes[0]); i++) {
        CAPTURE(i);
        const UByteArray image = toBytes(nvramVolume(fdcStore(vssStore(sizes[i]))));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(parser.getMessages().empty());
        const UModelIndex index = firstItem(model, Types::FdcStore);
        REQUIRE(index.isValid());
        const UModelIndex store = model.index(0, 0, index);
        REQUIRE(model.type(store) == Types::VssStore);
        const UINT32 size = i < 3 ? restSize : sizes[i];
        CHECK(model.fullSize(store) == size);
        CHECK(model.rowCount(index) == 1 + (size < restSize));
        CHECK(countItems(model, Types::VssEntry) == 1);
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("A store without variables has no items below it")
{
    const std::string contents[] = { std::string(), "other data", "Fsys" };
    for (size_t i = 0; i < sizeof(contents) / sizeof(contents[0]); i++) {
        CAPTURE(i);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(nvramVolume(fdcStore(contents[i])))) == U_SUCCESS);
        const UModelIndex index = firstItem(model, Types::FdcStore);
        REQUIRE(index.isValid());
        CHECK(model.rowCount(index) == 0);
        CHECK(parser.getMessages().empty());
    }
}

TEST_CASE("A store too small for its header is none, and has a message in an NVRAM volume")
{
    for (int isInVolume = 0; isInVolume < 2; isInVolume++) {
        for (UINT32 size = 0x50; size <= 0x51; size++) {
            CAPTURE(isInVolume);
            CAPTURE(size);
            const std::string store = fdcStore(std::string(), size);
            const UByteArray image = isInVolume ? toBytes(nvramVolume(store)) : imageWith(store);
            TreeModel model;
            FfsParser parser(&model);
            REQUIRE(parser.parse(image) == U_SUCCESS);
            const bool isStore = size == 0x51;
            CHECK(countItems(model, Types::FdcStore) == (int)isStore);
            const std::string text =
                "Insyde FDC store candidate at offset 100h can't be parsed: its size 50h is too small";
            CHECK(messageCount(parser, "Insyde FDC store") == (size_t)(isInVolume && !isStore));
            if (isInVolume && !isStore)
                CHECK(messageLevel(parser, text) == MessageLevels::Error);
            CHECK(ParserInvariants(&model).verify(image).empty());
        }
    }
}

TEST_CASE("A store that runs past the end of its volume is cut there, and is none outside of one")
{
    // The volume of the test has 1F00h bytes for the store and what follows it
    const UINT32 sizes[] = { 0x1F00, 0x1F01, 0xFFFFFFFF };
    for (size_t i = 0; i < sizeof(sizes) / sizeof(sizes[0]); i++) {
        CAPTURE(i);
        const std::string store = fdcStore(vssStore(0xFFFFFFFF), sizes[i]);
        const UByteArray image = toBytes(nvramVolume(store));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        const UModelIndex index = firstItem(model, Types::FdcStore);
        REQUIRE(index.isValid());
        CHECK(model.fullSize(index) == 0x1F00);
        CHECK(countItems(model, Types::VssEntry) == 1);
        const std::string text = "Insyde FDC store at offset 100h is cut at the end of the volume: its size is ";
        CHECK(messageCount(parser, text) == (size_t)(i > 0));
        if (i > 0) {
            const std::string sizeText = str(usprintf("%Xh bytes, 1F00h fit", sizes[i]));
            CHECK(messageCount(parser, text + sizeText) == 1);
            CHECK(messageLevel(parser, text) == MessageLevels::Error);
        }
        CHECK(ParserInvariants(&model).verify(image).empty());

        TreeModel outsideModel;
        FfsParser outsideParser(&outsideModel);
        REQUIRE(outsideParser.parse(imageWith(store)) == U_SUCCESS);
        CHECK(countItems(outsideModel, Types::FdcStore) == 0);
        CHECK(messageCount(outsideParser, "FDC store") == 0);
    }
}

TEST_CASE("The signature alone is no store without the header of a volume")
{
    for (int isInVolume = 0; isInVolume < 2; isInVolume++) {
        CAPTURE(isInVolume);
        std::string store = fdcStore(vssStore(0xFFFFFFFF));
        const size_t signature =
            offsetof(INSYDE_FDC_STORE_HEADER, VolumeHeader) + offsetof(EFI_FIRMWARE_VOLUME_HEADER, Signature);
        store[signature] = '-';
        const UByteArray image = isInVolume ? toBytes(nvramVolume(store)) : imageWith(store);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(countItems(model, Types::FdcStore) == 0);
        CHECK(messageCount(parser, "Insyde FDC store") == 0);
    }
}

TEST_CASE("UEFIFind's default mode doesn't take the volume header a store holds for a volume")
{
    // Outside of an NVRAM volume, the volume of that header would run over the volume behind the store
    const UByteArray outside = imageWith(fdcStore(vssStore(0xFFFFFFFF)));
    TreeModel outsideModel;
    FfsParser outsideParser(&outsideModel);
    outsideParser.setNonPiParsing(false);
    REQUIRE(outsideParser.parse(outside) == U_SUCCESS);
    CHECK(countItems(outsideModel, Types::Volume) == 2);
    CHECK(countItems(outsideModel, Types::File) == 1);
    CHECK(messageCount(outsideParser, "cut short") == 0);
    CHECK(ParserInvariants(&outsideModel).verify(outside).empty());

    // In an NVRAM volume, without a volume behind the store or with one
    const std::vector<std::string> files(1, ffsFile(0x51, EFI_FV_FILETYPE_RAW, "abc"));
    for (int withVolume = 0; withVolume < 2; withVolume++) {
        CAPTURE(withVolume);
        std::string content = fdcStore(vssStore(0xFFFFFFFF));
        if (withVolume)
            content += ffsVolume(files, 0x1000);
        const UByteArray image = toBytes(nvramVolume(content));
        TreeModel model;
        FfsParser parser(&model);
        parser.setNonPiParsing(false);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        const UModelIndex nvram = firstItem(model, Types::Volume);
        REQUIRE(nvram.isValid());
        int volumesInside = 0;
        for (int row = 0; row < model.rowCount(nvram); row++)
            volumesInside += model.type(model.index(row, 0, nvram)) == Types::Volume;
        CHECK(volumesInside == withVolume);
        CHECK(countItems(model, Types::Volume) == 1 + withVolume);
        CHECK(countItems(model, Types::File) == withVolume);
        CHECK(parser.getMessages().empty());
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_SUITE_END();

}
