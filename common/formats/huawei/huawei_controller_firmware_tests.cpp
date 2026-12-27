/* huawei_controller_firmware_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Tests of the parser of the firmware of embedded controllers in Huawei's laptops.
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
#include "huawei_controller_firmware.h"

namespace {

TEST_SUITE_BEGIN("huawei_controller_firmware");

TEST_CASE("The area table in front of Huawei controller firmware is an item with its hash checked")
{
    for (int i = 0; i < 3; i++) {
        CAPTURE(i);
        std::string table(0x1000, '\xFF');
        table.replace(0, 0x44, std::string(0x44, '\0'));
        table.replace(0, 8, std::string("\xE1\0area\x20\x01", 8));
        put(table, 0x28, 3, 4);
        put(table, 0x2C, 0x80000, 4);
        put(table, 0x30, 0x5D000, 4);
        sha256(table.data(), 0x44, &table[0x44]);
        if (i == 1)
            table[0x2C] ^= 1;
        else if (i == 2)
            table[4] = 'i'; // In the signature
        TreeModel model;
        FfsParser parser(&model);
        const UModelIndex item = parseOneController(model, parser, table, Types::EmbeddedControllerFirmware);
        REQUIRE(item.isValid() == (i < 2));
        CHECK(hasMessage(parser, "Huawei/Lenovo controller area table hash is invalid") == (i == 1));
        if (i == 2)
            continue;
        CHECK(model.subtype(item) == Subtypes::HuaweiControllerFirmware);
        CHECK(str(model.name(item)) == "Huawei/Lenovo controller area table");
        CHECK(model.headerSize(item) == 0x64);
        CHECK(model.fullSize(item) == 0x1000);
        const char* result = i == 0 ? "valid" : "invalid";
        CHECK(str(model.info(item)).find(std::string("Distance between copies: 5D000h\nHash: ") + result)
              != std::string::npos);
        CHECK(ownProtections(model, item) == std::string("SHA-256 hash ") + result + " 0h+44h own 44h+20h\n");
    }
}

// It ends behind its hash
static std::string shortAreaTable()
{
    std::string table("\xE1\0area\x20\x01", 8);
    table += std::string(0x28, '\0');
    put(table, 0x28, 0x08012000, 4);
    put(table, 0x2C, 0x54000, 4);
    table += std::string(0x20, '\0');
    sha256(table.data(), 0x30, &table[0x30]);
    return table;
}

static size_t countOf(const std::string & text, const std::string & part)
{
    size_t count = 0;
    for (size_t found = text.find(part); found != std::string::npos; found = text.find(part, found + part.size()))
        count++;
    return count;
}

TEST_CASE("A short area table ends behind its hash, and the firmware follows it at once")
{
    const std::string table = shortAreaTable();
    const std::string behind = std::string("\xE1\0image\x01", 8) + std::string(0x2000, '\x5A');
    TreeModel model;
    FfsParser parser(&model);
    const UModelIndex item = parseOneController(model, parser, table + behind, Types::EmbeddedControllerFirmware);
    REQUIRE(item.isValid());
    CHECK(str(model.name(item)) == "Huawei/Lenovo controller area table");
    CHECK(model.headerSize(item) == 0x50);
    CHECK(model.fullSize(item) == 0x50);
    CHECK(str(model.info(item)).find("Hash: valid") != std::string::npos);
    CHECK(str(model.info(item)).find("Distance") == std::string::npos);
    CHECK(ownProtections(model, item) == "SHA-256 hash valid 0h+30h own 30h+20h\n");
    CHECK_FALSE(hasMessage(parser, "hash is invalid"));
}

static const UINT32 PACKAGE_HEADER_SIZE = 0x2C;
static const UINT32 PACKAGE_AREA_SIZE = 0x50;
static const UINT32 PACKAGE_FIRMWARE_SIZE = 0x1000;

static std::string controllerPackage()
{
    const UINT32 headerSize = PACKAGE_HEADER_SIZE;
    const UINT32 areaSize = PACKAGE_AREA_SIZE;
    const UINT32 firmwareSize = PACKAGE_FIRMWARE_SIZE;
    std::string package("\xE1\0pkhed\x01", 8);
    package += std::string(headerSize - 8, '\0') + shortAreaTable() + std::string(firmwareSize, '\x5A');
    put(package, 0x0C, 1, 4);
    put(package, 0x10, 0x1000000 + headerSize, 4);
    put(package, 0x14, areaSize, 4);
    put(package, 0x18, 0x1000000 + headerSize + areaSize, 4);
    put(package, 0x1C, firmwareSize, 4);
    put(package, 0x20, 0x1056000, 4);
    put(package, 0x24, 0x5C48, 4);
    put(package, 0x28, 0x172BEE95, 4); // Of the area table and the firmware
    put(package, 0x08, 0x65C6FD14, 4); // Of the header behind it
    return package;
}

TEST_CASE("The package header in front of the area table has two checksums")
{
    const std::string package = controllerPackage();
    const struct {
        int damage; // Where a bit is changed, or -1
        bool isItem;
        const char* info;
    } cases[] = {
        { -1, true, "Header checksum: 65C6FD14h, valid\nFirmware checksum: 172BEE95h, valid" },
        { 0x0C, true, "Header checksum: 65C6FD14h, invalid, should be " },
        { 0x100, true, "Header checksum: 65C6FD14h, valid\nFirmware checksum: 172BEE95h, invalid, should be " },
        { 4, false, "" },    // In the signature
        { 0x1E, false, "" }, // In the size of the firmware, which runs past the data then
        { 0x18, false, "" }, // The firmware doesn't follow the table
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string changed = package;
        if (cases[i].damage >= 0)
            changed[cases[i].damage] ^= 0x40;
        TreeModel model;
        FfsParser parser(&model);
        const UModelIndex item = parseOneController(model, parser, changed, Types::EmbeddedControllerFirmware);
        // Without the package the area table in it is found
        REQUIRE(item.isValid());
        CHECK((str(model.name(item)) == "Huawei/Lenovo controller package") == cases[i].isItem);
        if (!cases[i].isItem)
            continue;
        CHECK(model.headerSize(item) == PACKAGE_HEADER_SIZE);
        CHECK(model.fullSize(item) == PACKAGE_HEADER_SIZE + PACKAGE_AREA_SIZE + PACKAGE_FIRMWARE_SIZE);
        REQUIRE(model.rowCount(item) == 2);
        CHECK(str(model.name(model.index(0, 0, item))) == "Huawei/Lenovo controller area table");
        CHECK(model.type(model.index(1, 0, item)) == Types::Padding);
        CHECK(str(model.info(item)).find(cases[i].info) != std::string::npos);
        CHECK(hasMessage(parser, "Huawei/Lenovo controller package header checksum is invalid") == (i == 1));
        CHECK(hasMessage(parser, "Huawei/Lenovo controller package firmware checksum is invalid") == (i == 2));
    }
}

TEST_CASE("A package with nothing known in it is one item without others")
{
    std::string package = controllerPackage();
    package.replace(PACKAGE_HEADER_SIZE, PACKAGE_AREA_SIZE, std::string(PACKAGE_AREA_SIZE, 'x'));
    TreeModel model;
    FfsParser parser(&model);
    const UModelIndex item = parseOneController(model, parser, package, Types::EmbeddedControllerFirmware);
    REQUIRE(item.isValid());
    CHECK(str(model.name(item)) == "Huawei/Lenovo controller package");
    CHECK(model.rowCount(item) == 0);
    CHECK(countItems(model, Types::Padding) == 2); // In front of the package and behind it
}

TEST_CASE("Huawei/Lenovo controller firmware has two hashes, or two signatures when it holds a key")
{
    struct Case {
        UINT32 keySize; // 0 without keys
        int damage;     // Where a bit is changed, or -1
        bool item;
        const char* info;
    };
    const Case cases[] = {
        { 0, -1, true, "Firmware size: 1F7C4h (128964)\nFirmware hash: valid\nHeader hash: valid" },
        { 0, 0x9000, true, "Firmware hash: invalid\nHeader hash: valid" },
        { 0, 0x700, true, "Firmware hash: invalid\nHeader hash: invalid" }, // The first hash covers the header too
        { 0x180, -1, true, "Firmware signature: invalid\nHeader signature: invalid" },
        { 0x200, -1, true, "Firmware signature: invalid\nHeader signature: invalid" },
        { 0, 0x2A, false, "" }, // In the size, which is then larger than any controller's
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string firmware(0x20000, '\x5A');
        firmware.replace(0, 0x83C, std::string(0x83C, '\0'));
        firmware.replace(0, 8, std::string("\xE1\0image\x01", 8));
        put(firmware, 0x28, firmware.size() - 0x2C, 4);
        const UINT32 keySize = cases[i].keySize;
        if (keySize > 0) {
            // A key ends in front of its exponent, whatever its size is
            firmware.replace(0x62C - keySize, keySize, std::string(keySize, '\xFB'));
            firmware.replace(0x62C, 4, std::string("\0\1\0\1", 4));
            firmware.replace(0x838 - keySize, keySize, std::string(keySize, '\xFD'));
            firmware.replace(0x838, 4, std::string("\0\1\0\1", 4));
        }
        else {
            sha256(&firmware[0x630], 0x20C, &firmware[0x22C]);
            sha256(&firmware[0x22C], (unsigned long)firmware.size() - 0x22C, &firmware[0x2C]);
        }
        if (cases[i].damage >= 0)
            firmware[cases[i].damage] ^= 0x40;
        TreeModel model;
        FfsParser parser(&model);
        const UModelIndex item = parseOneController(model, parser, firmware, Types::EmbeddedControllerFirmware);
        REQUIRE(item.isValid() == cases[i].item);
        if (!cases[i].item)
            continue;
        CHECK(model.subtype(item) == Subtypes::HuaweiControllerFirmware);
        CHECK(str(model.name(item)) == "Huawei/Lenovo controller firmware");
        CHECK(model.headerSize(item) == 0x83C);
        CHECK(model.fullSize(item) == firmware.size());
        CHECK(str(model.info(item)).find(cases[i].info) != std::string::npos);
        CHECK(hasMessage(parser, "Huawei/Lenovo controller firmware hash is invalid") == (i == 1 || i == 2));
        CHECK(hasMessage(parser, "Huawei/Lenovo controller firmware signature is invalid") == (keySize > 0));
        const std::string securityInfo = str(parser.getSecurityInfo());
        CHECK((securityInfo.find("RSA public key of the firmware:") != std::string::npos) == (keySize > 0));
        CHECK(countOf(securityInfo, "FD") == keySize);
        CHECK(countOf(securityInfo, "FB") == keySize);
        const std::string kind = keySize > 0 ? "SHA-256 signature " : "SHA-256 hash ";
        const std::string firmwareResult = i == 0 ? "valid" : "invalid";
        const std::string headerResult = i < 2 ? "valid" : "invalid";
        CHECK(ownProtections(model, item)
              == kind
                  + firmwareResult
                  + " 22Ch+1FDD4h own 2Ch+200h\n"
                  + kind
                  + headerResult
                  + " 630h+20Ch own 22Ch+404h\n");
    }
}

TEST_SUITE_END();

}
