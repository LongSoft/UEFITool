/* smsc_firmware_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Tests of the parser of SMSC's signed firmware of embedded controllers.
 */

#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffsparser.h"
#include "../../parserinvariants.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "smsc_firmware.h"

namespace {

TEST_SUITE_BEGIN("smsc_firmware");

TEST_CASE("SMSC controller firmware is an item, and the signature of its payload is checked")
{
    for (int i = 0; i < 2; i++) {
        CAPTURE(i);
        const bool changed = i != 0;
        std::string firmware = smscControllerFirmware();
        if (changed)
            firmware[0x250] = '\x3D';
        const std::string area = std::string(0x100, '\x11') + firmware + std::string(0x200, '\xFF');
        const UByteArray image = toBytes(area + ffsVolume(std::vector<std::string>(), 0x1000));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        REQUIRE(countItems(model, Types::EmbeddedControllerFirmware) == 1);
        const UModelIndex item = firstItem(model, Types::EmbeddedControllerFirmware);
        CHECK(model.subtype(item) == Subtypes::SmscControllerFirmware);
        CHECK(model.name(item) == UString("SMSC controller firmware"));
        CHECK(model.base(item) == 0x100);
        CHECK(model.headerSize(item) == 0x240);
        CHECK(model.bodySize(item) == 0x80);
        CHECK(model.tailSize(item) == 0x100);
        CHECK(model.text(item).isEmpty());
        const char* signatureResult = changed ? "invalid" : "valid";
        const std::string check = std::string("Signature: ") + signatureResult;
        CHECK(str(model.info(item))
                  .find("Header version: 0\nFlags: 020300h\nLoad address: 00100000h\n"
                        "Entry point: 00100164h\nCode size: 80h (128)\n"
                        + check)
              != std::string::npos);
        const std::string security = str(parser.getSecurityInfo());
        CHECK(security.find("SMSC controller firmware found at base 100h\n") != std::string::npos);
        CHECK(security.find("RSA public key:\n6BFF67032A6B05BC") != std::string::npos);
        CHECK(security.find(check) != std::string::npos);
        CHECK(hasMessage(parser, "SMSC controller firmware signature is invalid") == changed);
        const char* result = changed ? "invalid" : "valid";
        CHECK(ownProtections(model, item)
              == std::string("SHA-256 signature ") + result + " 240h+80h own 2C0h+100h\n");
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("The start of SMSC controller firmware stays padding when the rest doesn't fit")
{
    // Another payload offset, another exponent, no payload, and a payload that leaves no room for its signature
    const struct {
        size_t offset;
        UINT64 value;
        size_t width;
    } changes[] = { { 0x14, 0x40, 4 }, { 0x20, 3, 4 }, { 0x10, 0, 2 }, { 0x10, 3, 2 }, { 0x4, 1, 1 } };
    for (size_t i = 0; i < sizeof(changes) / sizeof(changes[0]); i++) {
        CAPTURE(i);
        std::string firmware = smscControllerFirmware();
        put(firmware, changes[i].offset, changes[i].value, changes[i].width);
        const UByteArray image = toBytes(ffsVolume(std::vector<std::string>(), 0x1000) + firmware);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(countItems(model, Types::EmbeddedControllerFirmware) == 0);
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_SUITE_END();

}
