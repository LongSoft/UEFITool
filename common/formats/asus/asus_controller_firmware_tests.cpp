/* asus_controller_firmware_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Tests of the parser of the firmware of controllers in ASUS's handhelds.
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
#include "../../third-party/zlib/zlib.h"
#include "asus_controller_firmware.h"

namespace {

TEST_SUITE_BEGIN("asus_controller_firmware");

// The signature of the test firmware below, made with the key of manifestKeyModulus
static const char* asusSignature =
    "3003018C21AB20F6DCD7502E3866D5989E7B9D97E7936C71EAAC1F4177CEC816A3F643E472E4F5B4DD61A05CFF383187"
    "EB39BD841205F34C6074E1134FB643EF35D31031B9E6042F2AC29E38D8269DD071B18EE9E9FD5D7E69EF827712F34DD9"
    "1C9D0791029511E56D86BDC0164F6511B8B97FFF667DE661265F3D2D04391DDEF8D28E342D56E7BB9137C00F7726ADFB"
    "F48CF281604D3643158FF7357ADBE6B04AA0E98865A029E6843CAACB149DE674DB6AB0C5545317941511C7E7CDE9AAAB"
    "5152A216E0CA2B66128CB0388B6E3C2970754A5C9B29E11A3221F01EC68ACE88495EC66D8E6FEE860D8B2CC47CC708AA"
    "41BE5B4B5EDAA8378046380A8C4D2943";

TEST_CASE("The parts of ASUS controller firmware have a signature, a checksum or a hash behind their data")
{
    struct Case {
        const char* part;
        int damage; // Where a bit is changed, or -1
        bool item;
        const char* info;
    };
    const Case cases[] = {
        { "KTLR", -1, true,
          "Part: KTLR\nLoad address: 2004B0E0h\nData size: 1000h (4096)\nFlags: 00000020h\nVersion: 1.2.3.4\n"
          "Hash: valid\nSignature: valid" },
        { "KTLR", 0x800, true, "Hash: invalid\nSignature: invalid" },
        { "KTLR", 0x1022, false, "" }, // The size of what is behind the data
        { "6953", -1, true,
          "Part: 6953\nLoad address: 2004B0E0h\nData size: 1000h (4096)\nFlags: FFFFFFFFh\nChecksum: " },
        { "6953", 0x800, true, "h, invalid, should be " },
        { "5911", -1, true, "Flags: FFFFFFFFh\nHash: valid" },
        { "5911", 0x800, true, "Hash: invalid" },
        { "5912", -1, false, "" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const std::string part = cases[i].part;
        std::string firmware(0x20, '\xFF');
        firmware.replace(0, 4, part);
        put(firmware, 4, 0x2004B0E0, 4);
        put(firmware, 8, 0x20, 4);
        put(firmware, 12, 0x1000, 4);
        if (part == "KTLR") {
            put(firmware, 0x10, 0x20, 4);
            put(firmware, 0x14, 0x0000000400030201ULL, 8);
            put(firmware, 0x1C, 0, 4);
        }
        firmware += std::string(0x1000, '\x5A');
        std::string hash(SHA256_HASH_SIZE, '\0');
        sha256(firmware.data(), (unsigned long)firmware.size(), &hash[0]);
        if (part == "KTLR") {
            const std::string key =
                bytesOfHex("3082010A0282010100") + bytesOfHex(manifestKeyModulus) + bytesOfHex("0203010001");
            firmware += bytesOfHex("07693E02")
                + bytesOfHex("10002000")
                + hash
                + bytesOfHex("02000E01")
                + key
                + bytesOfHex("20000001")
                + bytesOfHex(asusSignature);
        }
        else if (part == "6953") {
            std::string checksum(4, '\0');
            const UINT8* data = reinterpret_cast<const UINT8*>(firmware.data()) + 0x20;
            put(checksum, 0, crc32(0, data, 0x1000), 4);
            firmware += checksum;
        }
        else {
            firmware += hash;
        }
        if (cases[i].damage >= 0)
            firmware[cases[i].damage] ^= 1;
        TreeModel model;
        FfsParser parser(&model);
        const UModelIndex item = parseOneController(model, parser, firmware, Types::ControllerFirmware);
        REQUIRE(item.isValid() == cases[i].item);
        if (!cases[i].item)
            continue;
        CHECK(model.subtype(item) == Subtypes::AsusControllerFirmware);
        CHECK(str(model.name(item)) == "ASUS controller firmware");
        CHECK(str(model.text(item)) == part);
        CHECK(model.headerSize(item) == 0x20);
        CHECK(model.bodySize(item) == 0x1000);
        CHECK(model.tailSize(item) == firmware.size() - 0x1020);
        CHECK(str(model.info(item)).find(cases[i].info) != std::string::npos);
        CHECK(hasMessage(parser, "ASUS controller firmware hash is invalid") == (i == 1 || i == 6));
        CHECK(hasMessage(parser, "ASUS controller firmware signature is invalid") == (i == 1));
        CHECK(hasMessage(parser, "ASUS controller firmware checksum is invalid") == (i == 4));
        CHECK((str(parser.getSecurityInfo()).find("RSA public key:") != std::string::npos) == (part == "KTLR"));
        const std::string result = cases[i].damage < 0 ? "valid" : "invalid";
        std::string protections;
        if (part == "KTLR")
            protections = "SHA-256 hash "
                + result
                + " 0h+1020h own 1028h+20h\nSHA-256 signature "
                + result
                + " 0h+1020h own 1020h+23Eh\n";
        else if (part == "5911")
            protections = "SHA-256 hash " + result + " 0h+1020h own 1020h+20h\n";
        CHECK(ownProtections(model, item) == protections);
        if (!protections.empty())
            CHECK(model.coverage(item) == ItemCoverage::Full);
    }
}

TEST_SUITE_END();

}
