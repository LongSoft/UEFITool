/* intel_fsp_settings_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the parser of FSP settings.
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
#include "intel_fsp_settings.h"

namespace {

TEST_SUITE_BEGIN("intel_fsp_settings");

static std::string headerOf(const char* signature, const UINT8 revision)
{
    std::string header(0x20, '\0');
    header.replace(0, 8, signature);
    put(header, 8, revision, 1);
    return header;
}

// The architecture part of FSP-M settings up to revision 2, with addresses of 32 bits
static std::string memoryPart(const UINT8 revision)
{
    std::string part(0x20, '\0');
    put(part, 0, revision, 1);
    put(part, 8, 0xFEF17F00, 4);
    put(part, 0x0C, 0x28000, 4);
    return part;
}

// The settings of the platform that follow, ending with the terminator
static std::string platformPart()
{
    std::string part(0x1E, '\x01');
    put(part, part.size() - 2, 0x55AA, 2);
    return part;
}

static UByteArray imageOf(const std::string & section)
{
    return toBytes(ffsVolume({ ffsFile(0x31, EFI_FV_FILETYPE_RAW, ffsSection(EFI_SECTION_RAW, section)) }));
}

static bool holds(const std::string & text, const std::string & part)
{
    return text.find(part) != std::string::npos;
}

TEST_CASE("FSP-M settings show their header and the stack of their architecture part")
{
    const std::string settings = headerOf("ADLUPD_M", 2) + memoryPart(1) + platformPart();
    const UByteArray image = imageOf(settings);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex item = firstItem(model, Types::FspSettings);
    REQUIRE(item.isValid());
    CHECK(str(model.name(item)) == "FSP settings");
    CHECK(str(model.text(item)) == "ADLUPD_M");
    CHECK(model.subtype(item) == Subtypes::FspMSettings);
    CHECK(str(itemSubtypeToUString(Types::FspSettings, model.subtype(item))) == "FSP-M");
    CHECK(model.headerSize(item) == 0x40);
    CHECK(model.bodySize(item) == platformPart().size());
    CHECK_FALSE(model.fixed(item));
    CHECK(holds(str(model.info(item)),
                "\nSignature: ADLUPD_M\nHeader revision: 2\nArchitecture revision: 1\n"
                "Stack base: FEF17F00h\nStack size: 28000h (163840)"));
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("FSP-M settings from architecture revision 3 on have addresses of 64 bits and a length")
{
    std::string part(0x40, '\0');
    put(part, 0, 3, 1);
    put(part, 4, part.size(), 4);
    put(part, 0x10, 0xFE942000, 4);
    put(part, 0x18, 0x58000, 4);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(imageOf(headerOf("LNLUPD_M", 2) + part + platformPart())) == U_SUCCESS);
    const UModelIndex item = firstItem(model, Types::FspSettings);
    REQUIRE(item.isValid());
    CHECK(model.headerSize(item) == 0x60);
    CHECK(holds(str(model.info(item)),
                "\nArchitecture revision: 3\nArchitecture size: 40h (64)\n"
                "Stack base: FE942000h\nStack size: 58000h (360448)"));
}

TEST_CASE("FSP-T and FSP-S settings have an architecture part only from header revision 2 on")
{
    const struct {
        const char* signature;
        UINT8 revision;
        UINT8 subtype;
        UINT32 headerSize;
    } cases[] = {
        { "TGLUPD_T", 0, Subtypes::FspTSettings, 0x20 },
        { "CFLUPD_S", 1, Subtypes::FspSSettings, 0x20 },
        { "ADLUPD_S", 2, Subtypes::FspSSettings, 0x40 },
        { "ADLUPD_T", 2, Subtypes::FspTSettings, 0x40 },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string part(0x20, '\0');
        put(part, 0, 1, 1);
        put(part, 4, part.size(), 4);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(imageOf(headerOf(cases[i].signature, cases[i].revision) + part + platformPart()))
                == U_SUCCESS);
        const UModelIndex item = firstItem(model, Types::FspSettings);
        REQUIRE(item.isValid());
        CHECK(model.subtype(item) == cases[i].subtype);
        CHECK(model.headerSize(item) == cases[i].headerSize);
        const bool hasPart = cases[i].headerSize > 0x20;
        CHECK(holds(str(model.info(item)), "\nArchitecture revision: 1\nArchitecture size: 20h (32)") == hasPart);
    }
}

TEST_CASE("Settings are only what fills a section from its start, behind a header without reserved bytes set")
{
    std::string reserved = headerOf("ADLUPD_M", 2);
    reserved[0x1F] = 1;
    std::string tooShort = headerOf("ADLUPD_M", 2) + memoryPart(1);
    tooShort.resize(0x30);
    const std::string cases[] = {
        reserved + memoryPart(1) + platformPart(),
        headerOf("ADLUPD_X", 2) + memoryPart(1) + platformPart(),
        std::string(4, '\x01') + headerOf("ADLUPD_M", 2) + memoryPart(1) + platformPart(),
        tooShort,
        headerOf("ADLUPD_S", 2) + std::string(0x10, '\0'),
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(imageOf(cases[i])) == U_SUCCESS);
        CHECK_FALSE(firstItem(model, Types::FspSettings).isValid());
    }
}

TEST_SUITE_END();

}
