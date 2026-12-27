/* ti_firmware_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Tests of the parser of the firmware of Texas Instruments' USB-C controllers.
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
#include "ti_firmware.h"

namespace {

TEST_SUITE_BEGIN("ti_firmware");

TEST_CASE("TI USB-C controller firmware ends behind its code")
{
    const UINT32 codeSizes[] = { 0x300, 0x100001, 0x300, 0xFF }; // The third has another second signature
    for (int i = 0; i < 4; i++) {
        CAPTURE(i);
        std::string firmware(0x480 + 0x300, '\x5A');
        put(firmware, 0, 0xACE00001, 4);
        const UINT32 secondSignature = i == 2 ? 0xFFFFFFFF : 0xFFFFFFFE;
        put(firmware, 4, secondSignature, 4);
        put(firmware, 8, 0x480, 4);
        put(firmware, 12, codeSizes[i], 4);
        put(firmware, 0x34, 0xF7071005, 4);
        const UByteArray image =
            imageWithControllerFirmware(std::string(0x41, '\x11') + firmware + std::string(0x20, '\x22'));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        const int items = i == 0 ? 1 : 0;
        REQUIRE(countItems(model, Types::UsbcControllerFirmware) == items);
        if (i != 0)
            continue;
        const UModelIndex item = firstItem(model, Types::UsbcControllerFirmware);
        CHECK(model.subtype(item) == Subtypes::TiControllerFirmware);
        CHECK(str(model.name(item)) == "TI USB-C controller firmware");
        CHECK(str(model.text(item)) == "F707.10.05");
        CHECK(model.base(item) == 0x41);
        CHECK(model.bodySize(item) == firmware.size());
        CHECK(str(model.info(item)).find("Version: F707.10.05\nCode offset: 480h\nCode size: 300h (768)")
              != std::string::npos);
    }
}

TEST_CASE("An erased version of TI USB-C controller firmware is said to be not set")
{
    std::string firmware(0x480 + 0x300, '\x5A');
    put(firmware, 0, 0xACE00001, 4);
    put(firmware, 4, 0xFFFFFFFE, 4);
    put(firmware, 8, 0x480, 4);
    put(firmware, 12, 0x300, 4);
    put(firmware, 0x34, 0xFFFFFFFF, 4);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(imageWithControllerFirmware(firmware)) == U_SUCCESS);
    const UModelIndex item = firstItem(model, Types::UsbcControllerFirmware);
    REQUIRE(item.isValid());
    CHECK(str(model.text(item)).empty());
    CHECK(str(model.info(item)).find("Version: not set\nCode offset: 480h\n") != std::string::npos);
}

TEST_CASE("A configuration of TI USB-C controllers is an item, and its hashes are checked")
{
    for (int i = 0; i < 4; i++) {
        CAPTURE(i);
        std::string block =
            std::string("\x03\0\xEA\xAC", 4) + tiBlockHeader(12, 0x800) + tiConfiguration(0x17EF, 0xA5D7);
        std::string hash(SHA256_HASH_SIZE, '\0');
        sha256(block.data(), (unsigned long)block.size(), &hash[0]);
        block += hash;
        if (i == 1)
            block[0x200] ^= 1; // Covered by both hashes
        else if (i == 2)
            block[0x820] ^= 1; // In the second hash
        else if (i == 3)
            block[0x30] ^= 1; // The signature of the configuration itself
        const UByteArray image =
            imageWithControllerFirmware(std::string(0x41, '\x11') + block + std::string(0x20, '\x22'));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        const int items = i == 3 ? 0 : 1;
        REQUIRE(countItems(model, Types::UsbcControllerFirmware) == items);
        if (i == 3)
            continue;
        const UModelIndex item = firstItem(model, Types::UsbcControllerFirmware);
        CHECK(str(model.name(item)) == "TI USB-C controller configuration");
        CHECK(model.bodySize(item) == 0x82C);
        const std::string info = str(model.info(item));
        CHECK(info.find("USB vendor ID: 17EFh (Lenovo)\nUSB product ID: A5D7h\n") != std::string::npos);
        const char* hashResults;
        if (i == 1)
            hashResults = "Configuration hash: invalid\nBlock hash: invalid";
        else if (i == 2)
            hashResults = "Configuration hash: valid\nBlock hash: invalid";
        else
            hashResults = "Configuration hash: valid\nBlock hash: valid";
        CHECK(info.find(hashResults) != std::string::npos);
        CHECK(hasMessage(parser, "TI USB-C controller configuration hash is invalid") == (i != 0));
        const std::string result = i == 1 ? "invalid" : "valid";
        const std::string blockResult = i == 0 ? "valid" : "invalid";
        CHECK(ownProtections(model, item)
              == "SHA-256 hash "
                  + result
                  + " 30h+7DCh own 10h+20h\nSHA-256 hash "
                  + blockResult
                  + " 0h+80Ch own 80Ch+20h\n");
        CHECK(model.coverage(item) == ItemCoverage::Full);
    }
}

TEST_CASE("TI USB-C controller firmware in blocks is one item up to its configuration and a hash of it all")
{
    for (int i = 0; i < 4; i++) {
        CAPTURE(i);
        std::string data(0x7E0, '\x44');
        std::string hash(SHA256_HASH_SIZE, '\0');
        sha256(data.data(), (unsigned long)data.size(), &hash[0]);
        std::string firmware = std::string("\x03\0\xEF\xAC", 4) + tiBlockHeader(2, 0x800) + hash + data;
        firmware += tiBlockHeader(1, 0x400) + std::string(0x400, '\x55');
        const int thirdBlockNumber = i == 3 ? 3 : 2;
        firmware += tiBlockHeader(thirdBlockNumber, 0x300) + std::string(0x300, '\x66');
        firmware += tiBlockHeader(3, 0x800) + tiConfiguration(0x03F0, 0);
        sha256(firmware.data(), (unsigned long)firmware.size(), &hash[0]);
        if (i == 1)
            firmware += std::string(0x20, '\x22'); // Not a hash
        else
            firmware += hash;
        if (i == 2)
            firmware[0x100] ^= 1; // In the header, which makes the hash at the end something else as well
        const UByteArray image =
            imageWithControllerFirmware(std::string(0x41, '\x11') + firmware + std::string(0x20, '\x22'));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        if (i == 3) {
            CHECK(countItems(model, Types::UsbcControllerFirmware) == 0);
            continue;
        }
        const UModelIndex item = firstItem(model, Types::UsbcControllerFirmware);
        REQUIRE(item.isValid());
        CHECK(str(model.name(item)) == "TI USB-C controller firmware");
        const int bytesAfterBody = i == 0 ? 0 : SHA256_HASH_SIZE;
        CHECK(model.bodySize(item) == firmware.size() - bytesAfterBody);
        const std::string info = str(model.info(item));
        const char* headerHashResult = i == 2 ? "invalid" : "valid";
        CHECK(info.find(std::string("Number of data blocks: 2\nHeader hash: ")
                        + headerHashResult
                        + "\nUSB vendor ID: 03F0h (HP)\nUSB product ID: 0000h\nConfiguration hash: valid\n")
              != std::string::npos);
        CHECK((info.find("Firmware hash: valid\n") != std::string::npos) == (i == 0));
        CHECK(hasMessage(parser, "TI USB-C controller firmware header hash is invalid") == (i == 2));
        CHECK(model.rowCount(item) == 0);
        std::string protections = i == 2 ? "SHA-256 hash invalid" : "SHA-256 hash valid";
        protections += " 2Ch+7E0h own Ch+20h\nSHA-256 hash valid F48h+7DCh own F28h+20h\n";
        if (i == 0)
            protections += "SHA-256 hash valid 0h+1724h own 1724h+20h\n";
        CHECK(ownProtections(model, item) == protections);
    }
}

TEST_SUITE_END();

}
