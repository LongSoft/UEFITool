/* nvramparser_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Unit tests for the search for stores in NVRAM volumes.
 */

#include <string>
#include <vector>

#include "../../common/ffsparser.h"
#include "../../common/formats/insyde/insyde_fdc.h"
#include "../../common/formats/uefi/uefi_file.h"
#include "../../common/formats/uefi/uefi_volume.h"
#include "../../common/nvramparser.h"
#include "../../common/parserinvariants.h"
#include "../../common/treemodel.h"
#include "../../common/types.h"
#include "../../common/utility.h"
#include "image_helpers.h"
#include "unit_tests.h"

namespace {

TEST_SUITE_BEGIN("nvramparser");

static std::string vssStore(const std::string & name)
{
    std::string store = std::string("$VSS")
        + std::string(4, '\0')
        + "\x5A\xFE"
        + std::string(6, '\0')
        + vss2Variable(name, "abcde");
    put(store, 4, store.size(), 4);
    return store;
}

// A volume with a file, whose header states another length
static std::string volumeOfLength(const UINT64 length)
{
    std::string volume = ffsVolume(std::vector<std::string>(1, ffsFile(0x51, EFI_FV_FILETYPE_RAW, "abc")), 0x1000);
    put(volume, offsetof(EFI_FIRMWARE_VOLUME_HEADER, FvLength), length, 8);
    return volume;
}

static std::string typesOf(const TreeModel & model, const UModelIndex & parent)
{
    std::string types;
    for (int i = 0; i < model.rowCount(parent); i++)
        types += str(itemTypeToUString(model.type(model.index(i, 0, parent)))) + ", ";
    return types;
}

TEST_CASE("Data between the stores of a volume is searched as a raw area, and is a padding otherwise")
{
    const std::string between = "junk" + jpegPicture() + "junk";
    const UByteArray image = toBytes(nvramVolume(vssStore("First") + between + vssStore("Second") + "junk"));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(image).empty());
    const UModelIndex volume = firstItem(model, Types::Volume);
    CHECK(typesOf(model, volume) == "Padding, VSS store, Padding, Picture, Padding, VSS store, Padding, ");
}

TEST_CASE("An FDC store holds nothing but variable stores")
{
    const std::string content = vssStore("First") + "junk" + jpegPicture() + volumeOfLength(0x1000);
    std::string store(8, '\0');
    put(store, offsetof(INSYDE_FDC_STORE_HEADER, Signature), INSYDE_FDC_STORE_SIGNATURE, 4);
    store += nvramVolume(std::string()).substr(0, sizeof(INSYDE_FDC_STORE_HEADER) - store.size()) + content;
    put(store, offsetof(INSYDE_FDC_STORE_HEADER, Size), store.size(), 4);
    const UByteArray image = toBytes(nvramVolume(store));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(image).empty());
    CHECK(typesOf(model, firstItem(model, Types::FdcStore)) == "VSS store, Padding, ");
}

TEST_CASE("A volume in an NVRAM volume has a length that can be one")
{
    const struct {
        UINT64 length;
        const char* types;
        size_t cutMessages;
    } cases[] = {
        { 0x1000, "Volume, VSS store, ", 0 },
        { 0x40, "Padding, VSS store, ", 0 }, // Smaller than a header
        { 0xFFFFFFFFULL, "Padding, VSS store, ", 0 },
        { 0x100001000ULL, "Padding, VSS store, ", 0 },
        { 0x80000, "Volume, ", 1 }, // Runs past the end
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const UByteArray image =
            toBytes(nvramVolume(vssStore("First") + volumeOfLength(cases[i].length) + vssStore("Second")));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        const std::string types = typesOf(model, firstItem(model, Types::Volume));
        CHECK(types.find(std::string("Padding, VSS store, ") + cases[i].types) == 0);
        CHECK(messageCount(parser, "is cut short by") == cases[i].cutMessages);
        CHECK(messageCount(parser, "overlaps the end of data") == 0);
    }
}

TEST_CASE("The stores behind a volume whose header is damaged are found")
{
    std::string damaged = volumeOfLength(0x1000);
    put(damaged, offsetof(EFI_FIRMWARE_VOLUME_HEADER, HeaderLength), 0x2000, 2);
    const UByteArray image = toBytes(nvramVolume(vssStore("First") + damaged + vssStore("Second")));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(image).empty());
    CHECK(countItems(model, Types::Volume) == 1);
    CHECK(countItems(model, Types::VssStore) == 2);
}

TEST_CASE("A volume behind many damaged volume headers in an NVRAM volume is found")
{
    // The headers use up what the search for volumes can read. The search of the data between the stores goes on
    std::string header = volumeOfLength(0x8000).substr(0, sizeof(EFI_FIRMWARE_VOLUME_HEADER));
    put(header, offsetof(EFI_FIRMWARE_VOLUME_HEADER, HeaderLength), 0xFFF8, 2);
    std::string smallHeader = header;
    put(smallHeader, offsetof(EFI_FIRMWARE_VOLUME_HEADER, FvLength), 0x1000, 8);
    const int counts[] = { 2, 64 };
    for (size_t i = 0; i < 2; i++) {
        CAPTURE(i);
        std::string headers;
        for (int k = 0; k < counts[i]; k++)
            headers += header;
        for (int k = 0; k < 8; k++)
            headers += smallHeader;
        std::string volume = ffsVolume(std::vector<std::string>(), 0x10000);
        volume.replace(offsetof(EFI_FIRMWARE_VOLUME_HEADER, FileSystemGuid), sizeof(EFI_GUID),
                       NVRAM_MAIN_STORE_VOLUME_GUID.constData(), sizeof(EFI_GUID));
        sumVolumeHeader(volume, sizeof(EFI_FIRMWARE_VOLUME_HEADER) + 2 * sizeof(EFI_FV_BLOCK_MAP_ENTRY));
        volume.replace(0x100, headers.size(), headers);
        const std::string last = volumeOfLength(0x1000);
        volume.replace(0xC000, last.size(), last);
        const UByteArray image = toBytes(volume);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        CHECK(countItems(model, Types::Volume) == 2);
        CHECK(model.type(model.findByBase(0xC000)) == Types::Volume);
    }
}

TEST_SUITE_END();

}
