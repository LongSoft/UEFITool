/* hp_controller_firmware_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Tests of the parser of the firmware of embedded controllers and Super I/O chips in HP's PCs.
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
#include "hp_controller_firmware.h"

TEST_SUITE_BEGIN("hp_controller_firmware");

// Parts that HP controller firmware loads later, with the given tags. Each has 10h bytes and one more per part
// before it, as the parts follow each other without alignment
static std::string hpControllerParts(const std::vector<UINT32> & tags)
{
    std::string parts(8, '\0');
    put(parts, 0, 0x4C4F4144, 4);
    put(parts, 4, tags.size(), 4);
    for (size_t i = 0; i < tags.size(); i++) {
        std::string header(12, '\0');
        put(header, 0, tags[i], 4);
        put(header, 4, parts.size() + 12, 4);
        put(header, 8, 0x10 + i, 4);
        parts += header + std::string(0x10 + i, '\x77');
    }
    return parts;
}

// HP controller firmware of the newest layout, with a 3072-bit key and no right signature: a loader, the signed
// block it loads, and the parts behind that block
static std::string hpControllerFirmwareWithLoader(const std::string & parts)
{
    std::string loader(0x40 + 0x200, '\x3C');
    loader.replace(0, 0x40, std::string(0x40, '\0'));
    put(loader, 0, 0x16788761, 4);
    put(loader, 4, 0x0000CCCC, 4);
    put(loader, 0x10, 0x100D2000, 4);
    put(loader, 0x14, 0x100D2010, 4);
    put(loader, 0x18, 0x200, 4);
    const std::string names = std::string("HP EpSC 24 ROM v11.02") + '\0' + "HP EpSC 24 L1 FW v14.00.00.00" + '\0';
    loader.replace(0x80, names.size(), names);
    std::string block(0x2C60, '\0');
    put(block, 0, 0x16788761, 4);
    put(block, 4, 0xFFFFFF01, 4);
    block.replace(0xC, 0x180, std::string(0x180, '\xC3'));
    put(block, 0x2C20, 0x00090826, 4);
    put(block, 0x2C24, 0x10080000, 4);
    put(block, 0x2C28, 0x10080010, 4);
    put(block, 0x2C2C, 0x300, 4);
    put(block, 0x2C34, 0x40, 4);
    if (!parts.empty()) {
        put(block, 0x2C54, block.size() + 0x340, 4);
        put(block, 0x2C58, parts.size(), 4);
    }
    return loader + block + std::string(0x340, '\x5A') + parts;
}

TEST_CASE("HP controller firmware in non-UEFI data is an item, and its signature is checked")
{
    for (int i = 0; i < 2; i++) {
        CAPTURE(i);
        const bool changed = i != 0;
        std::string firmware = hpControllerFirmware();
        if (changed)
            firmware[0x340] = '\x3D';
        const std::string area = std::string(0x100, '\x11') + firmware + std::string(0x200, '\xFF');
        const UByteArray image = toBytes(area + ffsVolume(std::vector<std::string>(), 0x1000));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        REQUIRE(countItems(model, Types::ControllerFirmware) == 1);
        const UModelIndex item = firstItem(model, Types::ControllerFirmware);
        CHECK(model.subtype(item) == Subtypes::UnknownControllerFirmware);
        CHECK(model.name(item) == UString("HP controller firmware"));
        CHECK(model.base(item) == 0x100);
        CHECK(model.headerSize(item) == 0x330);
        CHECK(model.bodySize(item) == 0x13C);
        const std::string info = str(model.info(item));
        CHECK(info.find("Type: 01F14444h\nVersion: 00041329h\nLoad address: 10040000h\nEntry point: 10040010h\n"
                        "Code size: 100h (256)\n")
              != std::string::npos);
        CHECK(model.text(item).isEmpty());
        const std::string check = std::string("Signature: ") + (changed ? "invalid" : "valid");
        CHECK(info.find(check) != std::string::npos);
        const std::string security = str(parser.getSecurityInfo());
        CHECK(security.find("HP controller firmware found at base 100h\n") != std::string::npos);
        CHECK(security.find("RSA public key:\n6BFF67032A6B05BC") != std::string::npos);
        CHECK(security.find(check) != std::string::npos);
        CHECK(hasMessage(parser, "HP controller firmware signature is invalid") == changed);
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("The texts in HP controller firmware tell its kind, chip, version and compile date")
{
    const std::string date = std::string("Jul 14 2026") + '\0' + "\nCompile Date:%s";
    const struct {
        std::string code;
        UINT32 version;
        UINT8 subtype;
        const char* text;
        const char* info;
    } cases[] = {
        { "SIO FW version: %X.%X.%X", 0x00090826, Subtypes::SuperIoControllerFirmware, "9.8.26",
          "Kind: Super I/O\nVersion: 9.8.26 (00090826h)\nLoad address" },
        { "ThreadX version\nFW version: NPCD324H", 0x00142700, Subtypes::SuperIoControllerFirmware,
          "14.27.0, NPCD324H",
          "Kind: Super I/O\nChip: Nuvoton NPCD324H\nVersion: 14.27.0 (00142700h)\nOperating system: ThreadX\n" },
        { "EC Battery **** NPCX4MNX RESET ****" + date, 0x00161D00, Subtypes::EmbeddedControllerFirmware,
          "16.1D.00, NPCX4MNX",
          "Kind: Embedded controller\nChip: Nuvoton NPCX4MNX\nVersion: 16.1D.00 (00161D00h)\n"
          "Compile date: Jul 14 2026\n" },
        // The controller's code can hold the firmware of other chips, and the date of a library isn't its own
        { "EC Battery FW version: LPC55S16 Jul 14 2026" + std::string(1, '\0') + "fblib Compile Date:%s", 0,
          Subtypes::EmbeddedControllerFirmware, "",
          "Kind: Embedded controller\nVersion: 00000000h\nLoad address" },
        { "devices/LPC55S16/drivers", 0, Subtypes::UnknownControllerFirmware, "LPC55S16",
          "Chip: NXP LPC55S16\nVersion: 00000000h\nLoad address" },
        { "Jul 14 2O26" + std::string(1, '\0') + "\nCompile Date:%s", 0, Subtypes::UnknownControllerFirmware, "",
          "Type: 01F14444h\nVersion: 00000000h\n" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string firmware = hpControllerFirmware();
        put(firmware, 0x308, cases[i].version, 4);
        firmware.replace(0x340, cases[i].code.size(), cases[i].code);
        const UByteArray image = toBytes(ffsVolume(std::vector<std::string>(), 0x1000) + firmware);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        const UModelIndex item = firstItem(model, Types::ControllerFirmware);
        REQUIRE(item.isValid());
        CHECK(model.subtype(item) == cases[i].subtype);
        CHECK(str(model.text(item)) == cases[i].text);
        CHECK(str(model.info(item)).find(cases[i].info) != std::string::npos);
    }
}

TEST_CASE("The loader and the parts of HP controller firmware are items next to it")
{
    std::vector<UINT32> tags;
    tags.push_back(0x44494354); // "DICT"
    tags.push_back(0xD4445054); // "TDPT" with its flag
    for (int i = 0; i < 2; i++) {
        CAPTURE(i);
        const bool withParts = i == 0;
        const UByteArray image =
            toBytes(hpControllerFirmwareWithLoader(withParts ? hpControllerParts(tags) : std::string())
                    + std::string(0x40, '\xFF')
                    + ffsVolume(std::vector<std::string>(), 0x1000));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        REQUIRE(countItems(model, Types::ControllerFirmware) == (withParts ? 5 : 2));
        const UModelIndex loader = firstItem(model, Types::ControllerFirmware);
        CHECK(model.subtype(loader) == Subtypes::ControllerFirmwareLoader);
        CHECK(model.headerSize(loader) == 0x40);
        CHECK(model.bodySize(loader) == 0x200);
        CHECK(model.text(loader) == UString("HP EpSC 24 L1 FW v14.00.00.00"));
        CHECK(str(model.info(loader))
                  .find("Type: 0000CCCCh\nVersion: HP EpSC 24 L1 FW v14.00.00.00\nLoad address: 100D2000h\n"
                        "Entry point: 100D2010h\n")
              != std::string::npos);
        const UModelIndex block = model.index(1, 0, loader.parent());
        CHECK(model.subtype(block) == Subtypes::UnknownControllerFirmware);
        CHECK(model.headerSize(block) == 0x2C60);
        CHECK(model.bodySize(block) == 0x340);
        const std::string security = str(parser.getSecurityInfo());
        CHECK(security.find("HSS public key 4:\n") != std::string::npos);
        CHECK(security.find("HSS signatures: not verified, HSS isn't supported\n") != std::string::npos);
        if (withParts) {
            const UModelIndex parts = model.index(2, 0, loader.parent());
            CHECK(model.subtype(parts) == Subtypes::ControllerFirmwareParts);
            CHECK(str(model.info(parts)).find("Number of parts: 2") != std::string::npos);
            REQUIRE(model.rowCount(parts) == 2);
            CHECK(model.subtype(model.index(0, 0, parts)) == Subtypes::ControllerFirmwarePart);
            CHECK(model.name(model.index(0, 0, parts)) == UString("DICT"));
            CHECK(model.name(model.index(1, 0, parts)) == UString("TDPT"));
            CHECK(model.bodySize(model.index(1, 0, parts)) == 0x11);
        }
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("The parts inside the code area of HP controller firmware split it")
{
    const std::string parts = hpControllerParts(std::vector<UINT32>(2, 0x5247424B)); // "RGBK"
    std::string firmware = hpControllerFirmware();
    firmware.replace(0x330, 0x40, std::string(0x40, '\xFF'));
    firmware.replace(0x330 + 0x40, parts.size(), parts);
    const size_t behind = 0x13C - 0x40 - parts.size();
    firmware.replace(0x330 + 0x40 + parts.size(), behind, std::string(behind, '\xFF'));
    const UByteArray image = toBytes(ffsVolume(std::vector<std::string>(), 0x1000) + firmware);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex block = firstItem(model, Types::ControllerFirmware);
    REQUIRE(block.isValid());
    CHECK(model.subtype(block) == Subtypes::ControllerFirmwareParts);
    REQUIRE(model.rowCount(block) == 3);
    CHECK(model.text(block).isEmpty());
    CHECK(str(model.info(block)).find("Type: 01F14444h\nKind: Parts only\nVersion: ") != std::string::npos);
    CHECK(model.type(model.index(0, 0, block)) == Types::Padding);
    CHECK(model.subtype(model.index(0, 0, block)) == Subtypes::OnePadding);
    CHECK(model.bodySize(model.index(0, 0, block)) == 0x40);
    const UModelIndex list = model.index(1, 0, block);
    CHECK(model.subtype(list) == Subtypes::ControllerFirmwareParts);
    CHECK(model.offset(list) == 0x330 + 0x40);
    REQUIRE(model.rowCount(list) == 2);
    CHECK(model.name(model.index(0, 0, list)) == UString("RGBK"));
    CHECK(model.subtype(model.index(2, 0, block)) == Subtypes::OnePadding);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("The parts of HP controller firmware are found without the firmware, and only when all of them fit")
{
    const std::vector<UINT32> tags(2, 0xC9464353);
    std::string cases[5];
    for (int i = 0; i < 5; i++)
        cases[i] = hpControllerParts(tags);
    put(cases[1], 4, 3, 4);           // More parts than there are
    put(cases[2], 8, 0x00464353, 4);  // A tag that isn't text
    put(cases[3], 12, 0x15, 4);       // Data that doesn't follow its header
    put(cases[4], 16, 0xFFFFFFF0, 4); // A part larger than the data
    for (int i = 0; i < 5; i++) {
        CAPTURE(i);
        const UByteArray image = toBytes(ffsVolume(std::vector<std::string>(), 0x1000) + cases[i]);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(countItems(model, Types::ControllerFirmware) == (i == 0 ? 3 : 0));
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("The start of HP controller firmware without a block that fits stays padding")
{
    std::string cases[5];
    for (int i = 0; i < 5; i++)
        cases[i] = hpControllerFirmware();
    put(cases[0], 4, 0x12345678, 4);     // A type no controller uses
    put(cases[1], 0x314, 0x8000, 4);     // Code larger than the data
    put(cases[2], 0x314, 0, 4);          // No code
    put(cases[3], 0x31C, 0xFFFFFFFF, 4); // Sizes whose sum doesn't fit 32 bits
    cases[4].resize(0x318);              // The data ends in the load table
    for (int i = 0; i < 5; i++) {
        CAPTURE(i);
        const UByteArray image = toBytes(ffsVolume(std::vector<std::string>(), 0x1000) + cases[i]);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(countItems(model, Types::ControllerFirmware) == 0);
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("Known controller firmware at the start of a part of HP controller firmware is an item in it")
{
    std::string block = std::string("\x03\0\xEA\xAC", 4) + tiBlockHeader(12, 0x800) + tiConfiguration(0x03F0, 0);
    std::string hash(SHA256_HASH_SIZE, '\0');
    sha256(block.data(), (unsigned long)block.size(), &hash[0]);
    block += hash;
    for (int i = 0; i < 3; i++) {
        CAPTURE(i);
        const std::string data = (i == 2 ? std::string(4, '\x11') : std::string())
            + block
            + block
            + (i == 1 ? std::string(5, '\x22') : std::string());
        std::string parts(20, '\0');
        put(parts, 0, 0x4C4F4144, 4);
        put(parts, 4, 1, 4);
        put(parts, 8, 0x54445054, 4); // "TDPT"
        put(parts, 12, parts.size(), 4);
        put(parts, 16, data.size(), 4);
        const UByteArray image = toBytes(ffsVolume(std::vector<std::string>(), 0x1000) + parts + data);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        const UModelIndex list = firstItem(model, Types::ControllerFirmware);
        REQUIRE(list.isValid());
        REQUIRE(model.subtype(list) == Subtypes::ControllerFirmwareParts);
        const UModelIndex part = model.index(0, 0, list);
        CHECK(str(model.name(part)) == "TDPT");
        REQUIRE(model.rowCount(part) == (i == 0 ? 2 : i == 1 ? 3 : 0));
        if (i == 2)
            continue;
        CHECK(str(model.name(model.index(1, 0, part))) == "TI USB-C controller configuration");
        CHECK(model.offset(model.index(1, 0, part)) == 12 + block.size());
        if (i == 1)
            CHECK(model.type(model.index(2, 0, part)) == Types::Padding);
    }
}

TEST_CASE("Controller firmware is found in the EC region too")
{
    std::vector<std::vector<UINT16>> regions;
    regions.push_back(region(Subtypes::EcRegion, 1, 1));
    regions.push_back(region(Subtypes::BiosRegion, 2, 3));
    std::string image = intelDescriptor(regions);
    image.resize(0x4000, '\xFF');
    image.replace(0x1000, hpControllerFirmware().size(), hpControllerFirmware());
    image.replace(0x2000, 0x1000, ffsVolume(std::vector<std::string>(), 0x1000));
    const UByteArray bytes = toBytes(image);
    TreeModel model;
    FfsParser parser(&model);
    (void)parser.parse(bytes);
    const UModelIndex item = firstItem(model, Types::ControllerFirmware);
    REQUIRE(item.isValid());
    CHECK(model.type(item.parent()) == Types::Region);
    CHECK(model.subtype(item.parent()) == Subtypes::EcRegion);
    CHECK(ParserInvariants(&model).verify(bytes).empty());
}

TEST_SUITE_END();
