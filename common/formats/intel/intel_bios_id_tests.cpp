/* intel_bios_id_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the parser of the BIOS ID.
 */

#include <string>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffsparser.h"
#include "../../parserinvariants.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "../uefi/uefi_file.h"
#include "../uefi/uefi_section.h"
#include "intel_bios_id.h"

namespace {

TEST_SUITE_BEGIN("intel_bios_id");

static std::string wide(const std::string & text)
{
    std::string result;
    for (size_t i = 0; i < text.size(); i++)
        result += text.substr(i, 1) + std::string(1, '\0');
    return result;
}

static std::string biosId(const std::string & signature, const std::string & text)
{
    return signature + wide(text) + std::string(2, '\0');
}

static UByteArray imageOf(const std::string & data)
{
    return toBytes(
        ffsVolume({ ffsFile(0x31, EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, data)) }, 0x1000));
}

// The info of the only BIOS ID of an image with the data, or nothing
static std::string infoOf(const std::string & data)
{
    const UByteArray image = imageOf(data);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(image).empty());
    const UModelIndex index = firstItem(model, Types::BiosId);
    if (!index.isValid())
        return std::string();
    CHECK(countItems(model, Types::BiosId) == 1);
    const std::string info = str(model.info(index));
    return info.substr(info.find("\nBIOS ID: ") + 1);
}

TEST_CASE("A BIOS ID shows the board, the version and the build time in it")
{
    const std::string intel = biosId("$IBIOSI$", "BOARDID1.R00.4043.A07.2112020541");
    CHECK(infoOf(intel)
          == "BIOS ID: BOARDID1.R00.4043.A07.2112020541\nBoard: BOARDID1\nOEM: R00"
             "\nVersion: 4043\nBuild: A07\nBuild time: 02.12.2021 05:41");
    // Short names of boards have spaces in front of them or dots behind them
    CHECK(infoOf(biosId("$IBIOSI$", "    BD52.88Z.0088.B05.0904162231"))
          == "BIOS ID: BD52.88Z.0088.B05.0904162231\nBoard: BD52\nOEM: 88Z"
             "\nVersion: 0088\nBuild: B05\nBuild time: 16.04.2009 22:31");
    const std::string dellFields = "\nBoard: BOARDID-NB\nOEM: 000\nVersion: 0001\nBuild: P01"
                                   "\nBuild time: 31.03.2026 10:05";
    const std::string dellText = "BOARDID-NB.....1.000.0001.P01.2603311005";
    CHECK(infoOf(biosId("DELLBIO$", dellText)) == "BIOS ID: " + dellText + dellFields);
    CHECK(infoOf(biosId("DELLBIOS", dellText)) == "BIOS ID: " + dellText + dellFields);

    const UByteArray image = imageOf(intel + "Copyright");
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(parser.getMessages().empty());
    const UModelIndex index = firstItem(model, Types::BiosId);
    REQUIRE(index.isValid());
    CHECK(str(model.name(index)) == "BIOS ID");
    CHECK(str(model.text(index)) == "BOARDID1.R00.4043.A07.2112020541");
    CHECK((model.header(index) == toBytes(intel)));
    CHECK_FALSE(model.fixed(index));
    CHECK(model.rowCount(model.parent(index)) == 2);
}

TEST_CASE("A BIOS ID of another form shows only its text")
{
    const std::string texts[] = {
        "2.01",
        "BOARDID1.R00.4043.A07.",
        "BOARDID1.R00.106.A07.2112020541",          // A shorter version
        "BOARD10_1.000.0004.D40  .008C.1407241122", // One part more
        ".R00.4043.A07.2112020541",                 // No board
        "BOARDID1xR00.4043.A07.2112020541",         // A field without its dot
        "BOARDID1.R00x4043.A07.2112020541",
        "BOARDID1.R00.4043xA07.2112020541",
        "BOARDID1.R00.4043.A07x2112020541",
        "BOARDID1.R.0.4043.A07.2112020541", // A dot in a field
        "BOARDID1.R00.4.43.A07.2112020541",
        "BOARDID1.R00.4043.A.7.2112020541",
        "BOARDID1.R00.4043.A07.21120.0541",
    };
    for (size_t i = 0; i < sizeof(texts) / sizeof(texts[0]); i++) {
        CAPTURE(i);
        CHECK(infoOf(biosId("$IBIOSI$", texts[i])) == "BIOS ID: " + texts[i]);
    }
}

TEST_CASE("A build time of a BIOS ID that is no date is left out")
{
    const std::string prefix = "BOARDID1.R00.4043.A07.";
    const char* const times[] = { "2113020541", "2100020541", "2112000541", "2112320541",
                                  "2112022441", "2112020560", "21120205A1" };
    for (size_t i = 0; i < sizeof(times) / sizeof(times[0]); i++) {
        CAPTURE(times[i]);
        const std::string info = infoOf(biosId("$IBIOSI$", prefix + times[i]));
        CHECK(info.find("\nBuild: A07") != std::string::npos);
        CHECK(info.find("Build time") == std::string::npos);
    }
    CHECK(infoOf(biosId("$IBIOSI$", prefix + "0001312359")).find("\nBuild time: 31.01.2000 23:59")
          != std::string::npos);
}

TEST_CASE("Only a signature with a text behind it is a BIOS ID")
{
    const std::string longest(INTEL_BIOS_ID_MAX_LENGTH, 'A');
    CHECK_FALSE(infoOf(biosId("$IBIOSI$", longest)).empty());
    CHECK(infoOf(biosId("$IBIOSI$", longest + "A")).empty());
    CHECK(infoOf(biosId("$IBIOSI$", "")).empty());
    CHECK(infoOf(biosId("$IBIOSX$", "2.01")).empty());
    CHECK(infoOf(biosId("DELLBIOX", "2.01")).empty());
    CHECK(infoOf(biosId("$IBIOSI$", "2.\x7F")).empty());
    CHECK(infoOf(biosId("$IBIOSI$", "2.\x1F")).empty());
    CHECK(infoOf("$IBIOSI$" + wide("2.01")).empty()); // Without an end
    CHECK(infoOf("$IBIOSI$2.01").empty());
}

TEST_SUITE_END();

}
