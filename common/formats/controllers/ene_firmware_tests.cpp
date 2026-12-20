/* ene_firmware_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Tests of the parser of ENE's firmware of embedded controllers.
 */

#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffsparser.h"
#include "../../parserinvariants.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "../uefi/uefi_file.h"
#include "ene_firmware.h"

namespace {

TEST_SUITE_BEGIN("ene_firmware");

// ENE controller firmware: the code of an 8051 with a header at F80h, which holds the version of the boot code,
// its date and the chip family as text
static std::string eneFirmware(const std::string & family, const size_t size)
{
    std::string firmware(size, '\x5E');
    put(firmware, 0, 0x570F02, 3);
    firmware.replace(0xF80, 0x1D, std::string(0x1D, '\0'));
    put(firmware, 0xF80, 0x0000FFFF, 4);
    firmware.replace(0xF84, 5, bytesOfHex("0920200706"));
    firmware.replace(0xF89, family.size(), family);
    return firmware;
}

// The PKCS#1 v1.5 signature with SHA-256 of the first 27C00h bytes of eneFirmware("954x", 0x28000), made with the
// published test key of manifestKeyModulus. Big-endian
static const char eneControllerSignature[] =
    "A69BF42047F4428AC6C8D855E634D950A931AF9C0665A3EDFA174602D15819DC8642B7A56E6299EDF953BD6D613783CB"
    "F30ABB60A95545E436ADA9EED8C397C6BBB962974FB50E8D44220CDA4B99D1C30856B08E9AFE94FDCAEB24E159625272"
    "A9ED9228D2BBFD191631A31EC6E1CDADF659AE5E70ACE7C2F3BC64D838C5A818B0AF6866BC6216DAC6D16AAE754FA630"
    "9F0CC30CD42937EAA60D16AC9632408ACEA2DAD7123B026EE116650A5AAD21A7ECEEC4A324EF0F4DB40BE5679BA0AD24"
    "434BB0611FA2BB57DFF207817A9777ED1B5F24A9B5A5B24CDF8471D289A6A1028F6C94B7E7AAF43C18A5537D5B5E0321"
    "A0F26A36EFE9937095B79318E9596E75";

TEST_CASE("ENE controller firmware is an item whose size follows from the chip family")
{
    struct Case {
        const char* family;
        UINT32 size;
    };
    const Case cases[] = { { "904x", 0x28000 }, { "905x", 0x20000 }, { "954x", 0x28000 },
                           { "9800", 0x28000 }, { "", 0x20000 },     { "Haru", 0x20000 } };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const bool haru = std::string(cases[i].family) == "Haru";
        const char* family = haru ? "" : cases[i].family;
        std::string firmware = eneFirmware(family, cases[i].size);
        if (haru) {
            firmware.replace(0, 4, bytesOfHex("800E1300"));
            firmware.replace(4, 4, bytesOfHex("20131223"));
            firmware.replace(8, 8, "ENE Haru");
        }
        // No signature where it would be
        if (cases[i].size == 0x28000)
            firmware.replace(0x27C00, 0x400, std::string(0x400, '\0'));
        const UByteArray image = imageWithControllerFirmware(std::string(0x1000, '\x11') + firmware + "data");
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        REQUIRE(countItems(model, Types::EmbeddedControllerFirmware) == 1);
        const UModelIndex item = firstItem(model, Types::EmbeddedControllerFirmware);
        CHECK(model.subtype(item) == Subtypes::EneControllerFirmware);
        CHECK(model.name(item) == UString("ENE controller firmware"));
        const char* expectedText = haru ? "ENE Haru" : cases[i].family;
        CHECK(model.text(item) == UString(expectedText));
        CHECK(model.base(item) == 0x1000);
        CHECK(model.bodySize(item) == cases[i].size);
        const std::string info = str(model.info(item));
        CHECK(info.find("Boot code version: 09\nBoot code date: 06.07.2020") != std::string::npos);
        CHECK((info.find("Firmware name: ENE Haru\nFirmware date: 23.12.2013") != std::string::npos) == haru);
        CHECK((info.find("Chip family: ") != std::string::npos)
              == (model.text(item) == UString(cases[i].family) && *cases[i].family != '\0'));
        CHECK(info.find("Signature") == std::string::npos);
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("What only looks like ENE controller firmware stays padding")
{
    std::string cases[5];
    for (int i = 0; i < 5; i++)
        cases[i] = eneFirmware("954x", 0x28000);
    cases[0][0] = '\x12';                   // Other code
    cases[1][0] = '\x80';                   // The other start without the name behind it
    put(cases[2], 0xF87, 0x13, 1);          // No month
    cases[3].replace(0xF89, 4, "955x");     // No known family
    cases[4] = cases[4].substr(0, 0x27000); // Larger than the data
    for (int i = 0; i < 5; i++) {
        CAPTURE(i);
        UByteArray image;
        if (i == 4)
            image = toBytes(ffsVolume(std::vector<std::string>(), 0x1000) + cases[i]);
        else
            image = imageWithControllerFirmware(cases[i]);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(countItems(model, Types::EmbeddedControllerFirmware) == 0);
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("MSI's signature of ENE controller firmware is checked with the key in a file of the same image")
{
    std::string firmware = eneFirmware("954x", 0x28000);
    firmware.replace(0x27F00, 0x100, bytesOfHex(eneControllerSignature));
    const std::string keyFile =
        ffsFileWithGuid(bytesOfHex("AD944D418D99D247BFCD4E882241DE32"), EFI_FV_FILETYPE_RAW,
                        std::string(0x5C, '\x33') + bytesOfHex(manifestKeyModulus) + "end");
    for (int i = 0; i < 3; i++) {
        CAPTURE(i);
        std::string block = firmware;
        if (i == 1)
            block[0x2000] = '\x5F';
        const int keyFileCount = i == 2 ? 0 : 1;
        const std::vector<std::string> files(keyFileCount, keyFile);
        const UByteArray image = toBytes(block + ffsVolume(files, 0x1000));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        REQUIRE(countItems(model, Types::EmbeddedControllerFirmware) == 1);
        const UModelIndex item = firstItem(model, Types::EmbeddedControllerFirmware);
        CHECK(model.bodySize(item) == 0x27F00);
        CHECK(model.tailSize(item) == 0x100);
        const char* const results[] = { "Signature: valid", "Signature: invalid",
                                        "Signature: not verified, the image doesn't hold the key" };
        CHECK(str(model.info(item)).find(results[i]) != std::string::npos);
        const std::string security = str(parser.getSecurityInfo());
        CHECK(security.find("ENE controller firmware found at base 0h\n") != std::string::npos);
        CHECK(security.find("RSA signature:\nA69BF42047F4428A") != std::string::npos);
        CHECK(security.find(results[i]) != std::string::npos);
        CHECK((security.find("RSA public key:\nB9D12BAED86EB560") != std::string::npos) == (i != 2));
        CHECK(hasMessage(parser, "ENE controller firmware signature is invalid") == (i == 1));
        const char* const recorded[] = { "valid", "invalid", "not verified" };
        CHECK(ownProtections(model, item)
              == std::string("SHA-256 signature ") + recorded[i] + " 0h+27C00h own 27F00h+100h\n");
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_SUITE_END();

}
