/* intel_imd_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of $IMD directories.
 */

#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffsparser.h"
#include "../../parserinvariants.h"
#include "../../records.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "intel_imd.h"

namespace {

TEST_SUITE_BEGIN("intel_imd");

TEST_CASE("Region 2 holding an $IMD directory is an IMD region whose directory has its records as entries")
{
    std::vector<std::string> records;
    records.push_back(imdRecord("layout", 0));
    records.push_back(imdRecord("bios", 0x1E,
                                imdProperty("cpu_id", std::string(1, '\0'))
                                    + imdProperty("platform_id", "\x95")
                                    + imdProperty("other_id", "\x07")
                                    + imdProperty("spare", "")));
    const UByteArray image = toBytes(imdImage(records));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex region = model.index(1, 0, model.index(0, 0));
    REQUIRE(model.subtype(region) == Subtypes::ImdRegion);
    CHECK(str(model.name(region)) == "IMD region");
    REQUIRE(model.rowCount(region) == 2);
    CHECK(model.type(model.index(1, 0, region)) == Types::Padding);

    const UModelIndex directory = model.index(0, 0, region);
    CHECK(model.type(directory) == Types::ImdDirectory);
    CHECK(model.subtype(directory) == 0);
    CHECK(str(model.name(directory)) == "$IMD directory");
    CHECK(model.headerSize(directory) == sizeof(IMD_HEADER));
    CHECK(str(model.info(directory)).find("Records: 2") != std::string::npos);
    REQUIRE(model.rowCount(directory) == 2);
    const UModelIndex layout = model.index(0, 0, directory);
    CHECK(model.type(layout) == Types::ImdRecord);
    CHECK(str(model.name(layout)) == "layout");
    CHECK(str(model.info(layout)).find("Type: 2\nVersion: 5.9.69.0\nValue: 0h\nUnknown: 0h") != std::string::npos);
    const UModelIndex bios = model.index(1, 0, directory);
    CHECK(str(model.name(bios)) == "bios");
    CHECK(model.headerSize(bios) == sizeof(IMD_RECORD));
    CHECK(str(model.info(bios))
              .find("Value: 1Eh\nUnknown: 0h\nCPU_ID: 00\nPlatform_ID: 95\nOther_ID: 07\nSpare: none")
          != std::string::npos);

    CHECK_FALSE(hasMessage(parser, "ME region"));
    CHECK(model.records(region, RecordKinds::RecoveryPath).empty());
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("An $IMD directory whose CRC-32 is wrong leaves region 2 an ME region")
{
    std::string bytes = imdImage(std::vector<std::string>(1, imdRecord("layout", 0)));
    bytes[0x100C] ^= 1;
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(bytes)) == U_SUCCESS);
    CHECK(model.subtype(model.index(1, 0, model.index(0, 0))) == Subtypes::MeRegion);
}

TEST_CASE("An $IMD record that runs past the directory ends the table, and the rest of it is padding")
{
    std::string record = imdRecord("layout", 0);
    put(record, 1, 0x100, 2);
    const UByteArray image = toBytes(imdImage(std::vector<std::string>(1, record)));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex region = model.index(1, 0, model.index(0, 0));
    REQUIRE(model.subtype(region) == Subtypes::ImdRegion);
    const UModelIndex directory = model.index(0, 0, region);
    CHECK(str(model.info(directory)).find("Records: 0") != std::string::npos);
    REQUIRE(model.rowCount(directory) == 1);
    CHECK(model.type(model.index(0, 0, directory)) == Types::Padding);
    CHECK(hasMessage(parser, "$IMD record at 10h doesn't fit in the directory"));
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("$IMD properties that run past their record are reported, and the record is still an entry")
{
    // The value's length byte says two bytes, but only one is left in the record
    std::string properties = imdProperty("cpu_id", std::string(2, '\0'));
    properties.resize(properties.size() - 1);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(imdImage(std::vector<std::string>(1, imdRecord("bios", 0x1E, properties)))))
            == U_SUCCESS);
    const UModelIndex directory = model.index(0, 0, model.index(1, 0, model.index(0, 0)));
    REQUIRE(model.rowCount(directory) == 1);
    const UModelIndex bios = model.index(0, 0, directory);
    CHECK(str(model.name(bios)) == "bios");
    CHECK(str(model.info(bios)).find("CPU_ID") == std::string::npos);
    CHECK(hasMessage(parser, "Properties of $IMD record at 10h run past it"));
}

TEST_CASE("No more $IMD records become items than an image may have")
{
    const std::string image = imdImage(std::vector<std::string>(60, imdRecord("layout", 0)));
    CHECK(itemsWithLimit(image, 20) <= 26);
    CHECK(itemsWithLimit(image, 1000) > 60);
}

TEST_SUITE_END();

}
