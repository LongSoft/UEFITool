/* fujitsu_flash_map_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of Fujitsu's map of the flash.
 */

#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/parsed_image.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffsparser.h"
#include "../../parserinvariants.h"
#include "../../records.h"
#include "../../resolver.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "../uefi/uefi_file.h"
#include "../uefi/uefi_section.h"
#include "fujitsu_flash_map.h"

namespace {

TEST_SUITE_BEGIN("fujitsu_flash_map");

static const UINT32 REGION_FLAGS = 0x24;
static const UINT32 VOLUME_FLAGS = 0x3F;

static std::string numbers(const std::vector<UINT32> & values)
{
    std::string bytes(values.size() * sizeof(UINT32), '\0');
    for (size_t i = 0; i < values.size(); i++)
        put(bytes, i * sizeof(UINT32), values[i], sizeof(UINT32));
    return bytes;
}

static std::string volumeWith(const std::string & map)
{
    const std::string guid(FUJITSU_FLASH_MAP_FILE_GUID.constData(), sizeof(EFI_GUID));
    return ffsVolume({ ffsFileWithGuid(guid, EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, map)) },
                     0x1000);
}

// The descriptor in page 0, the ME region in page 1, and two volumes behind it, the first with the map
static UByteArray wholeFlash(const std::string & map)
{
    std::string image = intelImage(false);
    image.replace(0x2000, 0x1000, volumeWith(map));
    image.replace(0x3000, 0x1000, ffsVolume(std::vector<std::string>(), 0x1000));
    return toBytes(image);
}

static std::string mapOfWholeFlash()
{
    const std::string volumes =
        numbers({ FUJITSU_FLASH_MAP_VERSION3, 0x3000, 0x1000, VOLUME_FLAGS, 0x2000, 0x1000, VOLUME_FLAGS });
    return volumes + numbers({ 0x1000, 0x1000, REGION_FLAGS, 0, 0x1000, REGION_FLAGS });
}

TEST_CASE("Each range of Fujitsu's flash map leads to what lies there, in an image of the whole flash")
{
    const UByteArray image = wholeFlash(mapOfWholeFlash());
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex map = firstItem(model, Types::FujitsuFlashMap);
    REQUIRE(map.isValid());
    CHECK(str(model.info(map)).find("Version: 3\nEntry count: 4") != std::string::npos);
    CHECK(model.headerSize(map) == sizeof(UINT32));
    REQUIRE(model.rowCount(map) == 4);
    CHECK(str(model.info(model.index(0, 0, map))).find("Range offset: 3000h\nRange size: 1000h (4096)\nFlags: 3Fh")
          != std::string::npos);
    const Types::ItemTypes types[] = { Types::Volume, Types::Volume, Types::Region, Types::Region };
    const UINT32 bases[] = { 0x3000, 0x2000, 0x1000, 0 };
    for (int i = 0; i < 4; i++) {
        CAPTURE(i);
        REFERENCE_RECORD reference = { };
        ReferenceTarget target;
        REQUIRE(model.record(model.index(i, 0, map), reference));
        CHECK(reference.encoding == ReferenceEncodings::FlashOffset);
        REQUIRE(resolveReference(&model, model.index(i, 0, map), reference, target));
        UModelIndex item = target.item;
        while (model.type(item) != types[i] && item.isValid())
            item = model.parent(item);
        REQUIRE(item.isValid());
        CHECK(model.base(item) == bases[i]);
    }
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("Fujitsu's flash map leads nowhere in an image that may lack the start of the flash")
{
    const UByteArray image = toBytes(volumeWith(mapOfWholeFlash()));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex map = firstItem(model, Types::FujitsuFlashMap);
    REQUIRE(map.isValid());
    REQUIRE(model.rowCount(map) == 4);
    for (int i = 0; i < model.rowCount(map); i++) {
        CAPTURE(i);
        CHECK(model.records(model.index(i, 0, map), RecordKinds::Reference).empty());
    }
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("A section whose data can't be Fujitsu's flash map stays as it was")
{
    const std::string maps[] = {
        numbers({ FUJITSU_FLASH_MAP_VERSION3 }),                              // No range
        numbers({ 5, 0, 0x1000, VOLUME_FLAGS }),                              // Another version
        numbers({ FUJITSU_FLASH_MAP_VERSION3, 0, 0x1000 }),                   // A cut range
        numbers({ FUJITSU_FLASH_MAP_VERSION3, 0, 0, VOLUME_FLAGS }),          // An empty one
        numbers({ FUJITSU_FLASH_MAP_VERSION3, 0x800, 0x1000, VOLUME_FLAGS }), // Not whole pages
        numbers({ FUJITSU_FLASH_MAP_VERSION3, 0, 0x1800, VOLUME_FLAGS }),
        numbers({ FUJITSU_FLASH_MAP_VERSION3, 0x1000, 0x1000, 0, 0, 0x2000, VOLUME_FLAGS }), // Two that overlap
    };
    for (size_t i = 0; i < sizeof(maps) / sizeof(maps[0]); i++) {
        CAPTURE(i);
        const UByteArray image = toBytes(volumeWith(maps[i]));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(countItems(model, Types::FujitsuFlashMap) == 0);
        CHECK(countItems(model, Types::Section) == 1);
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("No more ranges of Fujitsu's flash map become items than an image may have")
{
    std::vector<UINT32> values(1, FUJITSU_FLASH_MAP_VERSION3);
    for (UINT32 i = 0; i < 60; i++) {
        const UINT32 range[] = { i * 0x1000, 0x1000, VOLUME_FLAGS };
        values.insert(values.end(), range, range + 3);
    }
    const UByteArray bytes = wholeFlash(numbers(values));
    const std::string image(bytes.constData(), (size_t)bytes.size());
    CHECK(itemsWithLimit(image, 20) <= 26);
    CHECK(itemsWithLimit(image, 1000) > 60);
}

TEST_SUITE_END();

}
