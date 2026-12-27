/* ami_boot_guard_settings_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the parser of the settings that AMI firmware is built with for Boot Guard.
 */

#include <cstddef>
#include <string>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffsparser.h"
#include "../../parserinvariants.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "../uefi/uefi_file.h"
#include "../uefi/uefi_section.h"
#include "ami_boot_guard_settings.h"

namespace {

TEST_SUITE_BEGIN("ami_boot_guard_settings");

static const std::string endMark("_BTGTAIL\0\0\0", 11);

// The settings of a version with this many bytes in front of the path of the script
static std::string settings(const char* signature, const UINT8 version, const size_t scriptOffset)
{
    const size_t scriptSize = 300;
    std::string bytes(scriptOffset + scriptSize, '\0');
    bytes.replace(0, 8, signature);
    put(bytes, 0x08, version, 1);
    put(bytes, 0x0F, 0x25, 1);
    put(bytes, 0x14, 0x0F, 1);
    put(bytes, 0x15, 0x190, 4);
    put(bytes, 0x19, 0xFEDC0000, 4);
    put(bytes, 0x1D, 0xFA000000, 4);
    put(bytes, 0x31, 0xFFF80000, 4);
    put(bytes, 0x35, 0x80000, 4);
    put(bytes, 0x39, 0xFFAA0000, 4);
    put(bytes, 0x79, 0x1800, 4);
    put(bytes, 0x7D, 0xFE000000, 4);
    put(bytes, 0x100, 0xFF9C0000, 4);
    put(bytes, 0x104, 0xE0000, 4);
    bytes.replace(scriptOffset, 5, "NOUSE");
    return bytes;
}

static std::string primary()
{
    return settings("_BTGPARV", 4, 0x12F);
}

static UByteArray imageOf(const std::string & data)
{
    return toBytes(
        ffsVolume({ ffsFile(0x31, EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, data)) }, 0x1000));
}

static const std::string INFO = "\nBoot policy version: 25h\nPBET value: 0Fh\nIBB flags: 00000190h"
                                "\nMCH BAR: FEDC0000h\nVT-d BAR: FA000000h"
                                "\nBoot block: FFF80000h, 80000h bytes\nIBB start: FFAA0000h"
                                "\nFurther range: FF9C0000h, E0000h bytes"
                                "\nACPI base offset: 1800h\nPower management base: FE000000h"
                                "\nSigning script: NOUSE";

// The info of the only settings of an image with the data, from the version on
static std::string infoOf(const std::string & data)
{
    const UByteArray image = imageOf(data);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(parser.getMessages().empty());
    CHECK(ParserInvariants(&model).verify(image).empty());
    CHECK(countItems(model, Types::AmiBootGuardSettings) == 1);
    const UModelIndex index = firstItem(model, Types::AmiBootGuardSettings);
    REQUIRE(index.isValid());
    const std::string info = str(model.info(index));
    return info.substr(info.find("\nVersion: ") + 1);
}

TEST_CASE("The Boot Guard settings of each known version show what the manifests are made from")
{
    CHECK(infoOf(settings("_BTGPARV", 1, 0x110)) == "Version: 1" + INFO);
    CHECK(infoOf(settings("_BTGPARV", 3, 0x115)) == "Version: 3" + INFO);
    CHECK(infoOf(settings("_BTGPARV", 4, 0x12F)) == "Version: 4" + INFO);
}

TEST_CASE("Ranges that the Boot Guard settings leave empty are not set, and the script can have a path")
{
    std::string data = primary();
    put(data, 0x39, 0, 4);
    put(data, 0x100, 0, 4);
    put(data, 0x104, 0, 4);
    data.replace(0x12F, 14, "Pkg\\Signer.bat");
    const std::string info = infoOf(data);
    CHECK(info.find("\nIBB start: not set\nFurther range: not set\n") != std::string::npos);
    CHECK(info.find("\nSigning script: Pkg\\Signer.bat") != std::string::npos);
    data.replace(0x12F, 14, std::string(14, '\0'));
    CHECK(infoOf(data).find("\nSigning script: not set") != std::string::npos);
}

TEST_CASE("The settings of both boot blocks are items, and the end mark belongs to the last one")
{
    const std::string backup = settings("_BTGDUAL", 4, 0x12F);
    const UByteArray image = imageOf(primary() + backup + endMark + std::string(0x40, '\xFF'));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(image).empty());
    const UModelIndex first = firstItem(model, Types::AmiBootGuardSettings);
    REQUIRE(first.isValid());
    const UModelIndex section = model.parent(first);
    REQUIRE(model.rowCount(section) == 3);
    const UModelIndex second = model.index(1, 0, section);
    CHECK(model.type(second) == Types::AmiBootGuardSettings);
    CHECK(model.subtype(first) == Subtypes::PrimaryAmiBootGuardSettings);
    CHECK(model.subtype(second) == Subtypes::BackupAmiBootGuardSettings);
    CHECK(str(model.name(first)) == "AMI Boot Guard settings");
    CHECK(str(itemTypeToUString(model.type(first))) == "AMI Boot Guard settings");
    CHECK(str(itemSubtypeToUString(model.type(first), model.subtype(first))) == "Primary");
    CHECK(str(itemSubtypeToUString(model.type(second), model.subtype(second))) == "Backup");
    CHECK(model.tail(first).isEmpty());
    CHECK((model.tail(second) == toBytes(endMark)));
    CHECK((model.header(second) + model.body(second) == toBytes(backup)));
    const UModelIndex rest = model.index(2, 0, section);
    CHECK(model.type(rest) == Types::Padding);
    CHECK(model.subtype(rest) == Subtypes::OnePadding);
}

TEST_CASE("Data that only looks like Boot Guard settings stays data")
{
    std::string otherVersion = primary();
    put(otherVersion, 8, 28, 1);
    std::string otherKind = primary();
    otherKind.replace(0, 8, "_BTGPARA");
    const std::string cut = primary().substr(0, primary().size() - 1);
    const std::string cases[] = { otherVersion, otherKind, cut, endMark };
    for (const std::string & data : cases) {
        CAPTURE(data.size());
        const UByteArray image = imageOf(data);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(countItems(model, Types::AmiBootGuardSettings) == 0);
        CHECK(parser.getMessages().empty());
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_SUITE_END();

}
