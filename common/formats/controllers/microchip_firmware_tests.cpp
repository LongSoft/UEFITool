/* microchip_firmware_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Tests of the parser of Microchip's firmware of embedded controllers.
 */

#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../crypto/sha2.h"
#include "../../ffsparser.h"
#include "../../parsercontext.h"
#include "../../parserinvariants.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "../../third-party/zlib/zlib.h"
#include "microchip_firmware.h"

namespace {

TEST_SUITE_BEGIN("microchip_firmware");

// The public key of a pair made for these tests, and its signatures of the header and the code of the two kinds of
// signed firmware below. All numbers are big-endian
static const char microchipTestKey[] =
    "B96EE28CC55B50FE20C250EA6CDB66B4ADE7A54A1DBFFF34CF241F910394EDFF319C9E49E3C8E5B32D0C11E1D56DC183"
    "CD23B75FBEBFB32E9AEF721099490EF9905E9F80C98FD78D31935113735D407A673100C9719D2EEFD4857AD259976C4C";

static const char microchipHeaderSignature1[] =
    "B0D23238A12E3B3A1EFD905D5E6B5E5349DE3A711DB7A89C5F41EC4B10D2F41129082FE7238AF37C757EF620D8A235F5"
    "9AD30357536EFB79B952F77636491994EBEA28FF452E5541FA99E8514D44298D48DEA603E8A7AF5F127197AB68ED35DC";

static const char microchipCodeSignature1[] =
    "AD6ADC8D5356C5ECD1E37A787C8290837DAFC6A3D4655565B643605E26DEEA40DBBEA622E4C75AF474FA20428A97D9D6"
    "CE190F1A6E098A27F81413BB3E7C1C110776BD26696EC4FE9AD6198CCCA415A1D76E5F4909BD5BD5951F579BF240F7FA";

static const char microchipHeaderSignature2[] =
    "E8DF41F31011E32DD1338FBF2FC0083840270E277F3007FE1ED58C849C305A7D0588B6AF34DACF030538C63C08A63B77"
    "C365F74D2ACA5C755AAAEAE397E31E6557A66DA1A561E7598E8A65B7B99DA56CFE40E7098FDDACC3D11D88A6F104495C";

static const char microchipCodeSignature2[] =
    "6552AD78E6C198B5B60723BAB3F40A35CCC1BEC2EC356396B197DDF730CA02E2A062B1F1B928B2887A7D08D9EEDD809E"
    "ACB7850CCED1F13D3A00BB578ABF311329165569AAE856E535797A2409BCFD9436BF1B1851F3D77423F3FEA3092D018A";

struct MicrochipCase {
    UINT8 version;
    UINT32 payloadOffset;
    UINT8 flags; // The second byte of three, 80h for encrypted code
    bool isSigned;
    UINT32 codeHashOffset; // From the end of the code
    UINT32 tailSize;
    const char* checks;
    const char* protections; // What the hashes and signatures cover
};

static const char microchipHashes[] = "Header hash: valid\nCode hash: valid";

static const char microchipNoKey[] = "Signature: not verified, the firmware doesn't hold the key";

static const char microchipSigned[] =
    "Header hash: valid\nCode hash: valid\nHeader signature: valid\nCode signature: valid";

static const MicrochipCase microchipCases[] = {
    { 0, 0x40, 0x00, false, 0, 4, "Code checksum: ", "" },
    { 0, 0x40, 0x80, false, 0, 4, NULL, "" },
    { 0, 0x80, 0x00, false, 0, 0x20, microchipHashes,
      "SHA-256 hash valid 0h+40h own 40h+20h\nSHA-256 hash valid 80h+100h own 180h+20h\n" },
    { 0, 0x80, 0x80, false, 0x40, 0x60, microchipHashes,
      "SHA-256 hash valid 0h+40h own 40h+20h\nSHA-256 hash valid 80h+140h own 1C0h+20h\n" },
    { 0, 0x80, 0x80, true, 0x40, 0x80, microchipNoKey,
      "SHA-256 signature not verified 0h+40h own 40h+40h\n"
      "SHA-256 signature not verified 80h+140h own 1C0h+40h\n" },
    { 1, 0xC0, 0x80, false, 0x40, 0x60, microchipHashes,
      "SHA-256 hash valid 0h+40h own 40h+20h\nSHA-256 hash valid C0h+140h own 200h+20h\n" },
    { 1, 0xC0, 0x40, false, 0x40, 0x60, "Hashes: not verified, how they are made isn't known", "" },
    { 2, 0x140, 0x00, false, 0xE0, 0x110, microchipHashes,
      "SHA-384 hash valid 0h+B0h own B0h+30h\nSHA-384 hash valid 140h+1E0h own 320h+30h\n" },
    { 3, 0x140, 0x00, true, 0xE0, 0x170, microchipSigned,
      "SHA-384 hash valid 0h+B0h own B0h+30h\nSHA-384 hash valid 140h+1E0h own 320h+30h\n"
      "SHA-384 signature valid 0h+B0h own E0h+60h\nSHA-384 signature valid 140h+1E0h own 350h+60h\n" },
    { 3, 0x180, 0x80, true, 0x160, 0x1F0, microchipSigned,
      "SHA-384 hash valid 0h+B0h own B0h+30h\nSHA-384 hash valid 180h+260h own 3E0h+30h\n"
      "SHA-384 signature valid 0h+B0h own E0h+60h\nSHA-384 signature valid 180h+260h own 410h+60h\n" },
    { 3, 0x180, 0x80, false, 0x160, 0x1F0, microchipHashes,
      "SHA-384 hash valid 0h+B0h own B0h+30h\nSHA-384 hash valid 180h+260h own 3E0h+30h\n" },
};

// Microchip controller firmware: the fields of SMSC's, whose name the chips had before, and by version and payload
// offset different hashes and signatures around the code
static std::string microchipFirmware(const MicrochipCase & item)
{
    const bool large = item.version > 1;
    const std::string code = "EC FW " + std::string(0x100 - 6, '\x3C');
    std::string header(item.payloadOffset, '\0');
    header.replace(0, 4, "PHCM");
    header[4] = (char)item.version;
    header[6] = (char)item.flags;
    put(header, 8, 0x000C0000, 4);
    put(header, 0xC, 0x000C0181, 4);
    const int codeSizeUnit = large ? 128 : 64;
    put(header, 0x10, code.size() / codeSizeUnit, 2);
    put(header, 0x14, item.payloadOffset, 4);
    std::string tail(item.tailSize, '\x77');
    if (large && item.isSigned)
        header.replace(0x50, 0x60, bytesOfHex(microchipTestKey));
    if (item.payloadOffset == 0x40) {
        put(tail, 0, crc32(0, reinterpret_cast<const UINT8*>(code.data()), (uInt)code.size()), 4);
        return header + code + tail;
    }
    const size_t headerHash = large ? 0xB0 : 0x40;
    const int hashSize = large ? 48 : 32;
    if (!large && item.isSigned)
        header.replace(0x40, 0x40, std::string(0x40, '\x55'));
    else if (item.flags != 0x40)
        header.replace(headerHash, hashSize, sha2(header.substr(0, headerHash), large));
    if (large || !item.isSigned)
        tail.replace(item.codeHashOffset, hashSize, sha2(code + tail.substr(0, item.codeHashOffset), large));
    if (large && item.isSigned) {
        const bool first = item.payloadOffset == 0x140;
        const char* headerSignature = first ? microchipHeaderSignature1 : microchipHeaderSignature2;
        const char* codeSignature = first ? microchipCodeSignature1 : microchipCodeSignature2;
        header.replace(0xE0, 0x60, bytesOfHex(headerSignature));
        tail.replace(item.codeHashOffset + 48, 0x60, bytesOfHex(codeSignature));
    }
    return header + code + tail;
}

TEST_CASE("Microchip controller firmware is an item whose hashes are checked")
{
    for (size_t i = 0; i < sizeof(microchipCases) / sizeof(microchipCases[0]); i++) {
        CAPTURE(i);
        const MicrochipCase & expected = microchipCases[i];
        const std::string firmware = microchipFirmware(expected);
        const UByteArray image = imageWithControllerFirmware(std::string(0x40, '\x11') + firmware + "data");
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        REQUIRE(countItems(model, Types::EmbeddedControllerFirmware) == 1);
        const UModelIndex item = firstItem(model, Types::EmbeddedControllerFirmware);
        const bool encrypted = (expected.flags & 0x80) != 0;
        CHECK(model.subtype(item) == Subtypes::MicrochipControllerFirmware);
        CHECK(model.name(item) == UString("Microchip controller firmware"));
        CHECK(model.text(item).isEmpty());
        const char* encryptionInfo = encrypted ? "Encrypted: yes\n" : "Encrypted: no\nKind: Embedded controller\n";
        CHECK(str(model.info(item)).find(encryptionInfo) != std::string::npos);
        CHECK(model.base(item) == 0x40);
        CHECK(model.headerSize(item) == expected.payloadOffset);
        CHECK(model.bodySize(item) == 0x100);
        CHECK(model.tailSize(item) == expected.tailSize);
        const std::string info = str(model.info(item));
        const char* encryptedValue = encrypted ? "yes" : "no";
        CHECK(info.find(str(usprintf("Header version: %u\nFlags: 00%02X00h\nEncrypted: %s\n", expected.version,
                                     expected.flags, encryptedValue)))
              != std::string::npos);
        CHECK(info.find("Load address: 000C0000h\nEntry point: 000C0181h\nCode size: 100h (256)\n")
              != std::string::npos);
        if (expected.checks)
            CHECK(info.find(expected.checks) != std::string::npos);
        CHECK(info.find("invalid") == std::string::npos);
        const std::string security = str(parser.getSecurityInfo());
        CHECK((security.find("Microchip controller firmware found at base 40h\n") != std::string::npos)
              == (expected.payloadOffset != 0x40 && expected.flags != 0x40));
        CHECK((security.find("ECDSA public key:\nB96EE28CC55B50FE") != std::string::npos)
              == (expected.version == 3 && expected.isSigned));
        CHECK_FALSE(hasMessage(parser, "invalid"));
        CHECK(ownProtections(model, item) == expected.protections);
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("A changed byte of Microchip controller firmware makes its hash or checksum invalid")
{
    const size_t indexes[] = { 0, 2, 3, 7, 8, 2, 7 };
    for (size_t i = 0; i < sizeof(indexes) / sizeof(indexes[0]); i++) {
        CAPTURE(i);
        const MicrochipCase & changed = microchipCases[indexes[i]];
        const bool inHeader = i > 4;
        std::string firmware = microchipFirmware(changed);
        const UINT32 changedOffset = inHeader ? 0x0B : changed.payloadOffset + 0x80;
        firmware[changedOffset] ^= 1;
        const UByteArray image = imageWithControllerFirmware(firmware);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        const UModelIndex item = firstItem(model, Types::EmbeddedControllerFirmware);
        REQUIRE(item.isValid());
        const std::string info = str(model.info(item));
        const char* invalidInfo;
        const char* invalidMessage;
        if (i == 0) {
            invalidInfo = ", invalid, should be ";
            invalidMessage = "Microchip controller firmware code checksum is invalid";
        }
        else if (inHeader) {
            invalidInfo = "Header hash: invalid";
            invalidMessage = "Microchip controller firmware header hash is invalid";
        }
        else {
            invalidInfo = "Code hash: invalid";
            invalidMessage = "Microchip controller firmware code hash is invalid";
        }
        CHECK(info.find(invalidInfo) != std::string::npos);
        CHECK(hasMessage(parser, invalidMessage));
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("The signatures of Microchip controller firmware are verified with the key in its header")
{
    const size_t codeSignature = 0x180 + 0x100 + 0x160 + 48;
    const struct {
        size_t changed;
        const char* info;
        bool header; // Whether the signature of the header is invalid
        bool code;
    } cases[] = {
        { 0x0B, "Header hash: invalid\nCode hash: valid\nHeader signature: invalid\nCode signature: valid", true,
          false },
        { 0xE8, "Header hash: valid\nCode hash: valid\nHeader signature: invalid\nCode signature: valid", true,
          false },
        { 0x200, "Header hash: valid\nCode hash: invalid\nHeader signature: valid\nCode signature: invalid", false,
          true },
        { codeSignature, "Header hash: valid\nCode hash: valid\nHeader signature: valid\nCode signature: invalid",
          false, true },
        // A key that is no point of the curve
        { 0x58, "Header hash: invalid\nCode hash: valid\nHeader signature: invalid\nCode signature: invalid", true,
          true },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string firmware = microchipFirmware(microchipCases[9]);
        firmware[cases[i].changed] ^= 1;
        const UByteArray image = imageWithControllerFirmware(firmware);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        const UModelIndex item = firstItem(model, Types::EmbeddedControllerFirmware);
        REQUIRE(item.isValid());
        CHECK(str(model.info(item)).find(cases[i].info) != std::string::npos);
        CHECK(hasMessage(parser, "Microchip controller firmware header signature is invalid") == cases[i].header);
        CHECK(hasMessage(parser, "Microchip controller firmware code signature is invalid") == cases[i].code);
        const std::string protections = ownProtections(model, item);
        CHECK((protections.find("signature invalid 0h+B0h") != std::string::npos) == cases[i].header);
        CHECK((protections.find("signature invalid 180h+260h") != std::string::npos) == cases[i].code);
        const std::string info = cases[i].info;
        CHECK((protections.find("hash invalid 0h+B0h") != std::string::npos)
              == (info.find("Header hash: invalid") != std::string::npos));
        CHECK((protections.find("hash invalid 180h+260h") != std::string::npos)
              == (info.find("Code hash: invalid") != std::string::npos));
    }
}

TEST_CASE("The start of Microchip controller firmware stays padding when the rest is unknown or doesn't fit")
{
    std::string cases[4];
    for (int i = 0; i < 4; i++)
        cases[i] = microchipFirmware(microchipCases[7]);
    cases[0][4] = '\x04';                 // Unknown version
    put(cases[1], 0x14, 0x100, 4);        // Unknown place of the code
    put(cases[2], 0x10, 0, 2);            // No code
    cases[3] = cases[3].substr(0, 0x240); // Without the end
    for (int i = 0; i < 4; i++) {
        CAPTURE(i);
        const UByteArray image = toBytes(ffsVolume(std::vector<std::string>(), 0x1000) + cases[i]);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(countItems(model, Types::EmbeddedControllerFirmware) == 0);
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("The signatures of Microchip controller firmware aren't verified behind too many others")
{
    TreeModel model;
    ParserContext context(&model);
    const UByteArray firmware = toBytes(microchipFirmware(microchipCases[9]));
    context.reset(firmware);
    const UModelIndex image = model.addItem(0, Types::Image, Subtypes::UefiImage, UString("Image"), UString(),
                                            UString(), UByteArray(), firmware, UByteArray());
    for (int i = 0; i < MAX_VERIFIED_SIGNATURES; i++)
        REQUIRE(context.mayVerifySignature());
    REQUIRE(parseMicrochipFirmware(context, firmware, 0, image) == U_SUCCESS);
    const std::string info = str(model.info(firstItem(model, Types::EmbeddedControllerFirmware)));
    CHECK(info.find("Signature: not verified, the image has too many signatures") != std::string::npos);
    CHECK(info.find("Header signature") == std::string::npos);
}

TEST_SUITE_END();

}
