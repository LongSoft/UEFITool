/* uefi_volume_template_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Tests of volume templates.
 */

#include <cstddef>
#include <string>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffsparser.h"
#include "../../parserinvariants.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "uefi_file.h"
#include "uefi_section.h"
#include "uefi_volume.h"
#include "uefi_vss.h"

namespace {

TEST_SUITE_BEGIN("uefi_volume_template");

static const size_t headerLength = sizeof(EFI_FIRMWARE_VOLUME_HEADER) + 2 * sizeof(EFI_FV_BLOCK_MAP_ENTRY);

// The headers of a volume of 4 KB blocks, where that of the volume can have another length
static std::string volumeTemplate(const UINT32 volumeSize, const UINT32 storeSize,
                                  const size_t length = headerLength)
{
    std::string volume = nvramVolume(std::string()).substr(0, length);
    put(volume, offsetof(EFI_FIRMWARE_VOLUME_HEADER, HeaderLength), length, 2);
    put(volume, offsetof(EFI_FIRMWARE_VOLUME_HEADER, FvLength), volumeSize, 8);
    put(volume, sizeof(EFI_FIRMWARE_VOLUME_HEADER), volumeSize / 0x1000, 4);
    put(volume, sizeof(EFI_FIRMWARE_VOLUME_HEADER) + 4, 0x1000, 4);
    put(volume, offsetof(EFI_FIRMWARE_VOLUME_HEADER, Checksum), 0, 2);
    UINT32 sum = 0;
    for (size_t i = 0; i + 1 < volume.size(); i += 2)
        sum += (UINT8)volume[i] + 0x100 * (UINT8)volume[i + 1];
    put(volume, offsetof(EFI_FIRMWARE_VOLUME_HEADER, Checksum), (UINT16)(0 - sum), 2);

    std::string store(sizeof(VSS2_VARIABLE_STORE_HEADER), '\0');
    store.replace(0, sizeof(EFI_GUID),
                  std::string(NVRAM_VSS2_AUTH_VAR_KEY_DATABASE_GUID.constData(), sizeof(EFI_GUID)));
    put(store, offsetof(VSS2_VARIABLE_STORE_HEADER, Size), storeSize, 4);
    put(store, offsetof(VSS2_VARIABLE_STORE_HEADER, Format), NVRAM_VSS_VARIABLE_STORE_FORMATTED, 1);
    put(store, offsetof(VSS2_VARIABLE_STORE_HEADER, State), NVRAM_VSS_VARIABLE_STORE_HEALTHY, 1);
    return volume + store;
}

static UByteArray imageWithRawFile(const std::string & data)
{
    return toBytes(topVolume({ ffsFile(0x61, EFI_FV_FILETYPE_RAW, ffsSection(EFI_SECTION_RAW, data)) }));
}

TEST_CASE("The headers of an NVRAM volume without its body are a template, not a volume that was cut off")
{
    const std::string data = volumeTemplate(0xA0000, 0x3DFB8);
    const UByteArray image = imageWithRawFile("Data" + data);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK_FALSE(hasMessage(parser, "overlaps the end of data"));
    const UModelIndex index = firstItem(model, Types::VolumeTemplate);
    REQUIRE(index.isValid());
    CHECK(model.name(index) == UString("NVRAM volume template"));
    CHECK(itemTypeToUString(Types::VolumeTemplate) == UString("Volume template"));
    CHECK((model.header(index) == toBytes(data)));
    // The data can move with their file, also behind others
    CHECK_FALSE(model.fixed(index));
    CHECK_FALSE(model.fixed(firstItem(model, Types::File)));
    const std::string info = str(model.info(index));
    CHECK(info.find("\nVolume size: A0000h (655360)\nZero vector:") != std::string::npos);
    CHECK(info.find(", valid\nNumber of blocks: A0h (160), valid\nLength: 1000h (4096), valid\n"
                    "Store GUID: AAF32C78-947B-439A-A180-2E144EC37792\nStore size: 3DFB8h (253880)\n"
                    "Store format: 5Ah\nStore state: FEh")
          != std::string::npos);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("Headers with data behind them, or that don't belong together, are no template")
{
    const std::string data = volumeTemplate(0xA0000, 0x3DFB8);
    std::string wrongSum = data;
    put(wrongSum, offsetof(EFI_FIRMWARE_VOLUME_HEADER, Attributes), 0, 1);
    std::string unformatted = data;
    put(unformatted, headerLength + offsetof(VSS2_VARIABLE_STORE_HEADER, Format), 0xFF, 1);
    const struct {
        const char* name;
        std::string data;
        bool isCutVolume;
    } cases[] = {
        { "a byte behind the headers", data + "X", true },
        { "a byte less", data.substr(0, data.size() - 1), true },
        { "a store larger than the volume", volumeTemplate(0xA0000, 0xA0000 - headerLength + 1), true },
        { "a wrong checksum", wrongSum, true },
        { "a header without room for its block map", volumeTemplate(0xA0000, 0x3DFB8, headerLength - 8), false },
        { "a header of an odd length", volumeTemplate(0xA0000, 0x3DFB8, headerLength + 1), true },
        { "a store that isn't formatted", unformatted, true },
        { "a volume of 4 GB", volumeTemplate(UINT32_MAX, 0x3DFB8), false },
        { "a volume that is all there", volumeTemplate((UINT32)data.size(), sizeof(VSS2_VARIABLE_STORE_HEADER)),
          false },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(cases[i].name);
        const UByteArray image = imageWithRawFile(cases[i].data);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(countItems(model, Types::VolumeTemplate) == 0);
        CHECK(hasMessage(parser, "overlaps the end of data") == cases[i].isCutVolume);
        CHECK(ParserInvariants(&model).verify(image).empty());
    }

    // A store as large as the rest of the volume is whole
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(imageWithRawFile(volumeTemplate(0xA0000, 0xA0000 - headerLength))) == U_SUCCESS);
    CHECK(countItems(model, Types::VolumeTemplate) == 1);
}

TEST_SUITE_END();

}
