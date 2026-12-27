/* ite_firmware_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Tests of the parser of ITE's firmware of embedded controllers and Super I/O chips.
 */

#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../crypto/sha2.h"
#include "../../ffsparser.h"
#include "../../parserinvariants.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "ite_firmware.h"

namespace {

TEST_SUITE_BEGIN("ite_firmware");

// ITE controller firmware for the 8051: the reset vector, the marker at 40h with the name behind it, and code
static std::string iteFirmware(const std::string & name, const size_t size)
{
    std::string firmware(size, '\x5E');
    put(firmware, 0, 0x200002, 3);
    const std::string marker = bytesOfHex("A5A5A5A5A5A5A510") + bytesOfHex("85125A5AAA005555");
    firmware.replace(0x40, 0x40, (marker + name + std::string(0x30, '\0')).substr(0, 0x40));
    return firmware;
}

// The same for newer firmware, which starts with a table of jumps and has the marker at 80h
static std::string iteFirmwareWithJumpTable(const std::string & name, const size_t size)
{
    std::string firmware = std::string(0x40, '\0') + iteFirmware(name, size - 0x40);
    for (size_t i = 0; i < 26; i++)
        put(firmware, i * 4, 0x1C0048, 4);
    return firmware;
}

TEST_CASE("ITE controller firmware without a size ends at a blank bank, the next firmware or the next volume")
{
    const std::string plain = iteFirmware("ITE EC-V14.4", 0x10100);
    const std::string other = iteFirmwareWithJumpTable("ITE8380-EC-V1.43", 0x9000);
    SUBCASE("At the first bank of 32 KB that is blank, counted from its start")
    {
        const char blanks[] = { '\xFF', '\0' };
        for (size_t i = 0; i < sizeof(blanks); i++) {
            CAPTURE(i);
            const std::string rest(0x18000 - plain.size() + 0x8000, blanks[i]);
            const UByteArray image =
                imageWithControllerFirmware(std::string(0x1000, '\xFF') + plain + rest + "data");
            TreeModel model;
            FfsParser parser(&model);
            REQUIRE(parser.parse(image) == U_SUCCESS);
            REQUIRE(countItems(model, Types::EmbeddedControllerFirmware) == 1);
            const UModelIndex item = firstItem(model, Types::EmbeddedControllerFirmware);
            CHECK(model.subtype(item) == Subtypes::IteControllerFirmware);
            CHECK(model.name(item) == UString("ITE controller firmware"));
            CHECK(model.text(item) == UString("ITE EC-V14.4"));
            CHECK(str(model.info(item)).find("Firmware name: ITE EC-V14.4\nSize: not stated in the firmware")
                  != std::string::npos);
            CHECK(model.base(item) == 0x1000);
            CHECK(model.headerSize(item) == 0);
            CHECK(model.bodySize(item) == 0x18000);
            CHECK(ParserInvariants(&model).verify(image).empty());
        }
    }
    SUBCASE("At the next firmware and at the volume")
    {
        std::string first = plain + std::string(0xF00, '\x5E');
        // Some firmware has its marker twice
        first.replace(0x50, 0x10, first.substr(0x40, 0x10));
        const UByteArray image = imageWithControllerFirmware(first + other);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        REQUIRE(countItems(model, Types::EmbeddedControllerFirmware) == 2);
        const UModelIndex item = firstItem(model, Types::EmbeddedControllerFirmware);
        CHECK(model.bodySize(item) == first.size());
        CHECK(model.text(item).isEmpty());
        const UModelIndex next = model.index(item.row() + 1, 0, item.parent());
        CHECK(model.type(next) == Types::EmbeddedControllerFirmware);
        CHECK(model.text(next) == UString("ITE8380-EC-V1.43"));
        CHECK(model.base(next) == first.size());
        CHECK(model.bodySize(next) == 0x9000);
        CHECK(model.type(model.index(next.row() + 1, 0, next.parent())) == Types::Volume);
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("The blank rest of ITE controller firmware in front of a volume isn't part of it, however short it is")
{
    const std::string firmware = iteFirmware("ITE EC-V14.4", 0x10000);
    const UByteArray image = imageWithControllerFirmware(firmware + std::string(0x3000, '\xFF'));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex item = firstItem(model, Types::EmbeddedControllerFirmware);
    REQUIRE(item.isValid());
    CHECK(model.bodySize(item) == firmware.size());
    CHECK(ParserInvariants(&model).verify(image).empty());
}

// The record that names the chip, at the start of a page that is blank otherwise
static std::string chipRecord(const std::string & chip)
{
    std::string page(0x1000, '\xFF');
    page.replace(0, 0x30, 0x30, '\0');
    page.replace(0, 6, "$JIG$\x01");
    page.replace(6, chip.size(), chip);
    put(page, 0x0F, 0x02, 1);
    return page;
}

TEST_CASE("ITE controller firmware goes on behind blank banks if the next one starts with the record of its chip")
{
    const std::string firmware = iteFirmware("ITE51300-SB-V.001", 0x10100);
    const std::string blankBanks = std::string(0x8000 - 0x100, '\0') + std::string(0x10000, '\xFF');
    const std::string lastPages = std::string(0x1000, '\xFF') + std::string(0x1000, '\0');
    SUBCASE("Up to the next item, with the pages behind the record")
    {
        const std::string whole = firmware + blankBanks + chipRecord("IIT8987") + lastPages;
        const UByteArray image = imageWithControllerFirmware(whole);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        REQUIRE(countItems(model, Types::EmbeddedControllerFirmware) == 1);
        const UModelIndex item = firstItem(model, Types::EmbeddedControllerFirmware);
        CHECK(model.bodySize(item) == whole.size());
        CHECK(str(model.info(item)).find("Chip in the $JIG$ record: IT8987\nRecord offset: 28000h")
              != std::string::npos);
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
    SUBCASE("Not for a record of another vendor, a cut one, or one that isn't at the start of a bank")
    {
        const std::string others[] = { chipRecord("EKB930"), chipRecord("EIT8987"), chipRecord("I"),
                                       std::string(0x1000, '\xFF') + chipRecord("IIT8987") };
        for (size_t i = 0; i < sizeof(others) / sizeof(others[0]); i++) {
            CAPTURE(i);
            const UByteArray image = imageWithControllerFirmware(firmware + blankBanks + others[i] + lastPages);
            TreeModel model;
            FfsParser parser(&model);
            REQUIRE(parser.parse(image) == U_SUCCESS);
            const UModelIndex item = firstItem(model, Types::EmbeddedControllerFirmware);
            REQUIRE(item.isValid());
            CHECK(model.bodySize(item) == 0x18000);
            CHECK(str(model.info(item)).find("$JIG$") == std::string::npos);
            CHECK(ParserInvariants(&model).verify(image).empty());
        }
    }
}

TEST_CASE("The record of its chip can stand inside of the code of ITE controller firmware")
{
    std::string firmware = iteFirmware("ITE EC-V14.6", 0x10000);
    firmware.replace(0x4321, 0x10, chipRecord("IIT8995").substr(0, 0x10));
    const UByteArray image = imageWithControllerFirmware(firmware);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex item = firstItem(model, Types::EmbeddedControllerFirmware);
    REQUIRE(item.isValid());
    CHECK(model.bodySize(item) == firmware.size());
    CHECK(str(model.info(item)).find("Chip in the $JIG$ record: IT8995\nRecord offset: 4321h")
          != std::string::npos);
}

TEST_CASE("The header of newer ITE controller firmware gives its size, and the one of a loader its end")
{
    std::string loader = iteFirmware("ITELA1S-SB-V0.0720250312-NBD2", 0x2000);
    put(loader, 0x70, 0x5AA5C33C, 4);
    put(loader, 0x74, 0x21, 4);
    put(loader, 0x78, 0x2000, 4);
    put(loader, 0x7C, 0x3000, 4);
    put(loader, 0x80, 0x5000, 4);
    std::string code = iteFirmwareWithJumpTable("ITELA1S-EC-CODE V.001-20230423", 0x3000);
    put(code, 0xB0, 0x5AA5C33C, 4);
    put(code, 0xB4, 1, 4);
    put(code, 0xB8, 0, 4);
    put(code, 0xBC, 0x3000, 4);
    put(code, 0xC0, 0x400, 4);
    const UByteArray image = imageWithControllerFirmware(loader + code + std::string(0x400, '\x77'));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    REQUIRE(countItems(model, Types::EmbeddedControllerFirmware) == 2);
    const UModelIndex first = firstItem(model, Types::EmbeddedControllerFirmware);
    CHECK(model.subtype(first) == Subtypes::ControllerFirmwareLoader);
    CHECK(model.text(first) == UString("ITELA1S-SB-V0.0720250312-NBD2"));
    CHECK(model.bodySize(first) == 0x2000);
    CHECK(str(model.info(first))
              .find("Kind: Loader\nCode offset: 2000h\nCode size: 3000h (12288)\nSignature offset: 5000h")
          != std::string::npos);
    const UModelIndex second = model.index(first.row() + 1, 0, first.parent());
    CHECK(model.text(second) == UString("ITELA1S-EC-CODE V.001-20230423"));
    CHECK(model.bodySize(second) == 0x3000);
    CHECK(model.tailSize(second) == 0x400);
    CHECK(str(model.info(second))
              .find("Code size: 3000h (12288)\nSignature: not verified, the firmware doesn't hold the key")
          != std::string::npos);
    const std::string security = str(parser.getSecurityInfo());
    CHECK(security.find("ITE controller firmware found at base 2000h\n") != std::string::npos);
    CHECK(security.find("RSA signature:\n7777") != std::string::npos);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE(
    "ITE's marker without the start of firmware in front of it, or with a size that doesn't fit, stays padding")
{
    std::string cases[4];
    for (int i = 0; i < 4; i++)
        cases[i] = iteFirmware("ITE EC-V14.4", 0x2000);
    cases[0][0] = '\x55';
    cases[1][0x4C] = '\xAB';
    put(cases[2], 0x70, 0x5AA5C33C, 4); // A code size far larger than the data
    put(cases[2], 0x78, 0, 4);
    cases[3] = cases[3].substr(0x20); // The data starts behind the start of the firmware
    for (int i = 0; i < 4; i++) {
        CAPTURE(i);
        const UByteArray image = imageWithControllerFirmware(cases[i]);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(countItems(model, Types::EmbeddedControllerFirmware) == 0);
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("The name of ITE controller firmware tells that the chip is a Super I/O")
{
    TreeModel model;
    FfsParser parser(&model);
    const std::string firmware = iteFirmware("IT863X-ESIO-ITE Tech. Inc.", 0x8000);
    REQUIRE(parser.parse(imageWithControllerFirmware(std::string(0x1000, '\xFF') + firmware)) == U_SUCCESS);
    const UModelIndex item = firstItem(model, Types::SuperIoFirmware);
    REQUIRE(item.isValid());
    CHECK(model.subtype(item) == Subtypes::IteControllerFirmware);
    CHECK(model.text(item) == UString("IT863X-ESIO-ITE Tech. Inc."));
}

TEST_CASE("ITE controller firmware doesn't end at other firmware inside its code")
{
    std::string block =
        std::string("\x03\0\xEA\xAC", 4) + tiBlockHeader(12, 0x800) + tiConfiguration(0x17EF, 0xA5D7);
    std::string hash(SHA256_HASH_SIZE, '\0');
    sha256(block.data(), (unsigned long)block.size(), &hash[0]);
    block += hash;
    // Firmware of its own starts at a multiple of 4 KB, counted from the start of the one in front of it
    std::string code = iteFirmware("ITE EC-V14.4", 0x8000);
    code.replace(0x3B01, block.size(), block);
    code.replace(0x4B01, block.size(), block);
    for (int i = 0; i < 2; i++) {
        CAPTURE(i);
        const std::string blockBehind = i == 0 ? "" : block;
        const UByteArray image = imageWithControllerFirmware(std::string(0x41, '\x11') + code + blockBehind);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        CHECK(countItems(model, Types::EmbeddedControllerFirmware) == 1);
        CHECK(countItems(model, Types::UsbcControllerFirmware) == i);
        const UModelIndex item = firstItem(model, Types::EmbeddedControllerFirmware);
        REQUIRE(item.isValid());
        CHECK(model.subtype(item) == Subtypes::IteControllerFirmware);
        CHECK(model.bodySize(item) == code.size());
    }
}

TEST_SUITE_END();

}
