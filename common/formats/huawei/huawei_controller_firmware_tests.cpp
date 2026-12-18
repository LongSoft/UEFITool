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
        CHECK(hasMessage(parser, "Huawei controller area table hash is invalid") == (i == 1));
        if (i == 2)
            continue;
        CHECK(model.subtype(item) == Subtypes::HuaweiControllerFirmware);
        CHECK(str(model.name(item)) == "Huawei controller area table");
        CHECK(model.headerSize(item) == 0x64);
        CHECK(model.fullSize(item) == 0x1000);
        CHECK(str(model.info(item))
                  .find(std::string("Distance between copies: 5D000h\nHash: ") + (i == 0 ? "valid" : "invalid"))
              != std::string::npos);
        const char* result = i == 0 ? "valid" : "invalid";
        CHECK(ownProtections(model, item) == std::string("SHA-256 hash ") + result + " 0h+44h own 44h+20h\n");
    }
}

TEST_CASE("Huawei controller firmware has two hashes, or two signatures when it holds a key")
{
    struct Case {
        bool hasKey;
        int damage; // Where a bit is changed, or -1
        bool item;
        const char* info;
    };
    const Case cases[] = {
        { false, -1, true, "Firmware size: 1F7C4h (128964)\nFirmware hash: valid\nHeader hash: valid" },
        { false, 0x9000, true, "Firmware hash: invalid\nHeader hash: valid" },
        { false, 0x700, true,
          "Firmware hash: invalid\nHeader hash: invalid" }, // The first hash covers the header too
        { true, -1, true, "Firmware signature: invalid\nHeader signature: invalid" },
        { false, 0x2A, false, "" }, // In the size, which is then larger than any controller's
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string firmware(0x20000, '\x5A');
        firmware.replace(0, 0x83C, std::string(0x83C, '\0'));
        firmware.replace(0, 8, std::string("\xE1\0image\x01", 8));
        put(firmware, 0x28, firmware.size() - 0x2C, 4);
        if (cases[i].hasKey) {
            firmware.replace(0x4AC, 0x180, std::string(0x180, '\xFB'));
            firmware.replace(0x62C, 4, std::string("\0\1\0\1", 4));
            firmware.replace(0x6B8, 0x180, std::string(0x180, '\xFD'));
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
        CHECK(str(model.name(item)) == "Huawei controller firmware");
        CHECK(model.headerSize(item) == 0x83C);
        CHECK(model.fullSize(item) == firmware.size());
        CHECK(str(model.info(item)).find(cases[i].info) != std::string::npos);
        CHECK(hasMessage(parser, "Huawei controller firmware hash is invalid") == (i == 1 || i == 2));
        CHECK(hasMessage(parser, "Huawei controller firmware signature is invalid") == (i == 3));
        CHECK((str(parser.getSecurityInfo()).find("RSA public key of the firmware:") != std::string::npos)
              == cases[i].hasKey);
        const std::string kind = cases[i].hasKey ? "SHA-256 signature " : "SHA-256 hash ";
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
