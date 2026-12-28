/* intel_thunderbolt_firmware_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Tests of the parser of the firmware of Intel's Thunderbolt controllers.
 */

#include <cstddef>
#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../crypto/sha2.h"
#include "../../ffsparser.h"
#include "../../parserinvariants.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "../../utility.h"
#include "intel_thunderbolt_firmware.h"

namespace {

TEST_SUITE_BEGIN("intel_thunderbolt_firmware");

// The public key of a 3072-bit pair made for these tests, and its PSS signature with SHA-384 of the firmware
// below. Both have the highest byte first
static const char thunderboltTestKey[] =
    "9DC49C89609ADF5A1318A2A905C0E2A14EA3D0AA4E21932A24867D406CAEAC5D3462F83928D977198067038A5B05BDDF"
    "EDA9BB1C1B4B6EAF3D727F5CBA16CAA480386E8A910FBBD896C947FC2C8BB6B6CB13290D6580F2BC226EE9C47E70E3D7"
    "9EC9D3B491CE247BD8CE964D6E5E15B1D94BD5AFC73B989F3618C408CD31CE7FDA6A4904FFB7F867A6A6AAF516FB406D"
    "A628B885EDA70188AEB844B78FE7AEB219789163C4763853DADF578B46DBEAFEFC56D29F3BE667422570FB8043695805"
    "6F5FEC202762C48E343457E7E3E12A0F839E5DA04485A107B1E7D05065E726A8566F8D43D4F31984A4ADE114D3DACCE8"
    "B5ED0693C5C5EB9955648F106B5AB2C30CE5A5B15590004962526F09454D01ECB5537E2E71084EA77B84442B32E2AD3F"
    "03DC096230F45E63839C2EE7BA622B35231296170F3951A475DE21EECCA52AD16A8C9F1EC23221970738947B2BAF2740"
    "D7702959881E57C6D8686E47B3961637F8D5A8FCD75B66AAEBCC987BC707078B557A837478F6E5DFC04D511F96AF13D9";

static const char thunderboltTestSignature[] =
    "8B49ACC7D235A71F497AB791FE605CAD8646D89F75AE91D7D5045C40ACAB12CCEC118AF79B951DB1F8BC90B8A17DEFF9"
    "0747423A4E49399C43E2B1EF20C42C340D4765B5B3C894F8B72973CC94F0CC27179B5F076572B18D959EE72FCF1D0DBA"
    "72602C6C6E63E4DA5704917772B6BE9CE7197F3D95A3DF7769F061BCC1FB0FA101AB995881075340A670A8625ECE3FC9"
    "657C48EC9AB33C4243D9D0564D723C0346F58ADFB48C8CCE5764C9DAC694BBF768074B746C78E648BB42C3AAC7AA3EB0"
    "9288A16440C5F8E09302275A215634C8CBBEB29D62E3BACAC2E42A36D10D2A6CC7BD1E18983CC9A48AE56584844D3550"
    "A4E1E188BDD71C56EC8D97878181372ACC282A9FA80AAE4FA3E367B5DEE53492D52D1E3B3D6D635C592939EE1AE7BC73"
    "86274E9FD71BF8E6E205B83BF6E43EF29B0DDF42A52BAAF8BEA84FC4B991143D880AF6B358391E33BEFEE7B8603F54C6"
    "94E74D1704E8160DD6CF8C9358F5907B4B1BAA19A2ACE2ADE9D04E259E4F81C90E5FC032ADBD45CA61B6B966FD86E2DD";

static const size_t firmwareSize = 0x1800;
static const size_t dromOffset = 0x210;
static const size_t dromDataOffset = 13;
static const size_t parametersOffset = 0x610;
static const size_t headerOffset = 0x1014;
static const size_t keyOffset = 0x1114;
static const size_t secondListOffset = 0x1310;
static const size_t signatureOffset = 0x1414;

// The CRC of the description of the board, with the lowest bit first
static UINT32 crcOfData(const std::string & bytes)
{
    UINT32 crc = 0xFFFFFFFF;
    for (size_t i = 0; i < bytes.size() * 8; i++) {
        if (i % 8 == 0)
            crc ^= (UINT8)bytes[i / 8];
        const bool isSet = (crc & 1) != 0;
        crc >>= 1;
        if (isSet)
            crc ^= 0x82F63B78;
    }
    return ~crc;
}

// The description of a board, without the number of the unit, for data that start with the revision
static std::string dromOf(const std::string & data)
{
    std::string header(dromDataOffset, '\0');
    put(header, 9, crcOfData(data), 4);
    return header + data;
}

// One of the vendor 00D4h, "Acme", and the model B050h, "Board 7". The first entry is about the port 1
static std::string drom()
{
    return dromOf(std::string("\x01\x1D\x00\xD4\x00\x50\xB0\x01\x02\x03\x81\x58\x07\x01"
                              "Acme\x00\x0A\x02"
                              "Board 7\x00",
                              29));
}

static void putLabel(std::string & firmware, const size_t offset, std::string name)
{
    if (name.size() < 8)
        name.resize(8, ' ');
    name.resize(0x10, '\xFF');
    firmware.replace(offset, name.size(), name);
}

// Leaves a place out of the signature, by its entry in the first list
static void putPlace(std::string & firmware, const size_t entry, const size_t offset, const size_t size)
{
    put(firmware, headerOffset + 0x30 + entry * 4, offset | size << 24, 4);
    put(firmware, headerOffset + 0x2C, entry + 1, 4);
}

// Firmware of 1800h bytes for the controller 15DAh, with the firmware of a USB-C controller at 1610h, but without
// a signature. The first list leaves out the DROM, and the header, key and signature themselves, the second one
// the low byte of the version. The key has its highest byte first
static std::string unsignedFirmware(const std::string & key)
{
    std::string firmware(firmwareSize, '\x5A');
    const size_t keyWords = key.size() / 4;
    put(firmware, 0, 0x13B, 2);
    put(firmware, 2, 0x7F, 1);
    put(firmware, 3, 0x1C10, 2);
    put(firmware, 5, 0x15DA, 2);
    put(firmware, 9, 0x05, 1);
    put(firmware, 0xA, 0x33, 1);
    put(firmware, 0x10, 0x4A, 1);
    put(firmware, 0x45, 3, 1);
    put(firmware, 0x75, parametersOffset, 4);
    put(firmware, 0x10E, dromOffset, 4);
    putLabel(firmware, dromOffset - 0x10, "DROM");
    firmware.replace(dromOffset, drom().size(), drom());
    putLabel(firmware, parametersOffset - 0x10, "ARC PARM");
    put(firmware, parametersOffset + 0x10C, 0, 4);

    putLabel(firmware, headerOffset - 0x14, "CSS");
    put(firmware, headerOffset - 4, 0x20, 4);
    const size_t headerWords = 0x21 + 2 * keyWords;
    const size_t fields[] = {
        6, headerWords, 0x10000, 0, 0x8086, 0x20180213, firmwareSize / 4 + headerWords, keyWords, keyWords, 1, 1
    };
    for (size_t i = 0; i < sizeof(fields) / sizeof(fields[0]); i++)
        put(firmware, headerOffset + i * 4, fields[i], 4);
    for (size_t i = 0; i < 20; i++)
        putPlace(firmware, i, 0, 0);
    putPlace(firmware, 0, dromOffset, drom().size());
    putPlace(firmware, 1, headerOffset - 4, 0x84);
    putPlace(firmware, 2, keyOffset - 4, 0xFF);
    putPlace(firmware, 3, keyOffset - 4 + 0xFF, key.size() + 8 - 0xFF);
    putPlace(firmware, 4, signatureOffset - 4, 0xFF);
    putPlace(firmware, 5, signatureOffset - 4 + 0xFF, key.size() + 4 - 0xFF);

    putLabel(firmware, keyOffset - 0x14, "RSA+EXP");
    put(firmware, keyOffset - 4, keyWords + 1, 4);
    firmware.replace(keyOffset, key.size(), std::string(key.rbegin(), key.rend()));
    put(firmware, keyOffset + key.size(), 0x10001, 4);
    putLabel(firmware, secondListOffset - 0x10, "skip list");
    put(firmware, secondListOffset, 1, 4);
    put(firmware, secondListOffset + 4, 9 | 1 << 24, 4);
    putLabel(firmware, signatureOffset - 0x14, "SEC DGST");
    put(firmware, signatureOffset - 4, keyWords, 4);

    putLabel(firmware, 0x1600, "PPS");
    put(firmware, 0x1610, 0xACE00001, 4);
    put(firmware, 0x1614, 0xFFFFFFFE, 4);
    put(firmware, 0x1618, 0x80, 4);
    put(firmware, 0x161C, 0x100, 4);
    put(firmware, 0x1644, 0xFFFFFFFF, 4);
    return firmware;
}

static void putSignature(std::string & firmware, const std::string & signature)
{
    firmware.replace(signatureOffset, signature.size(), std::string(signature.rbegin(), signature.rend()));
}

// Signs the firmware with the weak test key: the header, then all of it with zeros in the places of both lists. A
// place that runs out of the data counts up to their end
static void sign(std::string & firmware, const size_t listOffset = secondListOffset)
{
    std::string data = firmware;
    const size_t lists[] = { headerOffset + 0x2C, listOffset };
    for (size_t i = 0; i < 2; i++) {
        const size_t count = (UINT8)firmware[lists[i]] | (size_t)(UINT8)firmware[lists[i] + 1] << 8;
        for (size_t j = 1; j <= count; j++) {
            const size_t entry = lists[i] + j * 4;
            const size_t offset = (UINT8)firmware[entry] | (size_t)(UINT8)firmware[entry + 1] << 8;
            const size_t size = (UINT8)firmware[entry + 3];
            for (size_t k = offset; k < offset + size && k < data.size(); k++)
                data[k] = '\0';
        }
    }
    const std::string hash = sha2(firmware.substr(headerOffset, 0x80) + data, false);
    putSignature(firmware, weakKeySignature(TCG_HASH_ALGORITHM_ID_SHA256, hash));
}

static std::string signedFirmware()
{
    std::string firmware = unsignedFirmware(weakTestKey());
    sign(firmware);
    return firmware;
}

// The flash of a controller, with the pointer to its firmware at 1000h
static UByteArray chip(const std::string & firmware)
{
    std::string flash(0x1000, '\xFF');
    put(flash, 0, 0x1000, 4);
    return toBytes(flash + firmware + std::string(0x800, '\xFF'));
}

TEST_CASE("Firmware of a Thunderbolt controller is an item as long as its signed part")
{
    const UByteArray image = chip(signedFirmware());
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(image).empty());
    REQUIRE(countItems(model, Types::ThunderboltFirmware) == 1);
    const UModelIndex item = firstItem(model, Types::ThunderboltFirmware);
    CHECK(model.subtype(item) == Subtypes::IntelControllerFirmware);
    CHECK(str(model.name(item)) == "Intel Thunderbolt controller firmware");
    CHECK(str(model.text(item)) == "Alpine Ridge C 33.05");
    CHECK(model.base(item) == 0x1000);
    CHECK(model.fullSize(item) == firmwareSize);
    const std::string info = str(model.info(item));
    CHECK(info.find("Device ID: 15DAh (Alpine Ridge C)\n"
                    "Version: 33.05\n"
                    "Host controller: Yes\n"
                    "Flash size: 100000h (1048576)\n"
                    "Board vendor: 00D4h (Acme)\n"
                    "Board model: B050h (Board 7)\n"
                    "Signature date: 2018-02-13\n"
                    "Signature: valid")
          != std::string::npos);
    CHECK(parser.getMessages().empty());
    CHECK(str(parser.getSecurityInfo()).find("Intel Thunderbolt controller firmware found at base 1000h\n")
          != std::string::npos);

    // The firmware of the USB-C controller lies in it
    REQUIRE(countItems(model, Types::UsbcControllerFirmware) == 1);
    const UModelIndex usbc = firstItem(model, Types::UsbcControllerFirmware);
    CHECK(model.parent(usbc) == item);
    CHECK(model.base(usbc) == 0x2610);
}

TEST_CASE("The signature of Thunderbolt firmware covers all but the places of its two lists")
{
    for (int i = 0; i < 2; i++) {
        CAPTURE(i);
        std::string firmware = unsignedFirmware(weakTestKey());
        if (i == 1) {
            put(firmware, secondListOffset, 2, 4);
            put(firmware, secondListOffset + 8, 0x220 | 1 << 24, 4); // Inside of the DROM, which is left out too
        }
        sign(firmware);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(chip(firmware)) == U_SUCCESS);
        const UModelIndex item = firstItem(model, Types::ThunderboltFirmware);
        REQUIRE(item.isValid());
        const char* const ranges[] = { "0h+9h",     "Ah+206h",    "23Ah+DD6h", "1014h+80h",
                                       "1094h+7Ch", "1218h+1F8h", "1514h+2ECh" };
        std::string expected;
        for (size_t j = 0; j < sizeof(ranges) / sizeof(ranges[0]); j++)
            expected += std::string("SHA-256 signature valid ") + ranges[j] + " own 1414h+100h\n";
        CHECK(ownProtections(model, item) == expected);
    }
}

TEST_CASE("A changed byte of Thunderbolt firmware makes its signature invalid, unless a list leaves it out")
{
    const struct {
        size_t offset;
        bool valid;
        const char* line;
    } cases[] = {
        { 0x9, true, "Version: 33.04\n" },          // In the second list
        { 0xA, false, "Version: 32.05\n" },         // Next to it
        { 0x20F, false, "Board vendor: " },         // The label in front of the DROM
        { dromOffset + 1, true, "Board vendor: " }, // The number of the unit
        { 0x23A, false, "Board vendor: " },         // Behind the DROM
        { headerOffset + 0x14, false, "Signature date: 2018-02-12\n" },
        { 0x1700, false, "Version: " },
        { 0x17FF, false, "Version: " },
        { signatureOffset + 8, false, "Version: " },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string firmware = signedFirmware();
        firmware[cases[i].offset] ^= 1;
        const UByteArray image = chip(firmware);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        const UModelIndex item = firstItem(model, Types::ThunderboltFirmware);
        // The label is one of the two that tell the format
        if (cases[i].offset == 0x20F) {
            CHECK_FALSE(item.isValid());
            continue;
        }
        REQUIRE(item.isValid());
        const std::string info = str(model.info(item));
        CHECK(info.find(cases[i].line) != std::string::npos);
        CHECK((info.find("Signature: valid") != std::string::npos) == cases[i].valid);
        CHECK((info.find("Signature: invalid") != std::string::npos) == !cases[i].valid);
        const std::string text = "Intel Thunderbolt controller firmware signature is invalid";
        CHECK(hasMessage(parser, text) == !cases[i].valid);
    }
}

TEST_CASE("The labels of Thunderbolt firmware can have other fillings, and the second list another name")
{
    for (int i = 0; i < 4; i++) {
        CAPTURE(i);
        std::string firmware = unsignedFirmware(weakTestKey());
        if (i == 0)
            firmware.replace(headerOffset - 0x14, 0x10, std::string("CSS ") + std::string(12, '\xFF'));
        else if (i == 1)
            putLabel(firmware, secondListOffset - 0x10, "SKIPLIST");
        else if (i == 2)
            putLabel(firmware, 0x1500 + 0x200, "CSS"); // A second one doesn't count
        else
            putLabel(firmware, secondListOffset - 0x10, "skipping"); // Another label, so there is no second list
        sign(firmware);
        firmware[9] ^= 1;
        const UByteArray image = chip(firmware);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        const UModelIndex item = firstItem(model, Types::ThunderboltFirmware);
        REQUIRE(item.isValid());
        const std::string result = i == 3 ? "Signature: invalid" : "Signature: valid";
        CHECK(str(model.info(item)).find(result) != std::string::npos);
    }
}

TEST_CASE("The signature of Thunderbolt firmware with a 3072-bit key is made with PSS and SHA-384")
{
    for (int i = 0; i < 2; i++) {
        CAPTURE(i);
        std::string firmware = unsignedFirmware(bytesOfHex(thunderboltTestKey));
        putSignature(firmware, bytesOfHex(thunderboltTestSignature));
        if (i == 1)
            firmware[0x800] ^= 1;
        const UByteArray image = chip(firmware);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        const UModelIndex item = firstItem(model, Types::ThunderboltFirmware);
        REQUIRE(item.isValid());
        const std::string line = i == 0 ? "Signature: valid" : "Signature: invalid";
        CHECK(str(model.info(item)).find(line) != std::string::npos);
        CHECK(ownProtections(model, item).find("SHA-384 signature " + line.substr(11) + " 0h+9h own 1414h+180h\n")
              == 0);
    }
}

// The info of firmware with this description of the board
static std::string infoWithDrom(const std::string & description)
{
    std::string firmware = unsignedFirmware(weakTestKey());
    firmware.replace(dromOffset, description.size(), description);
    putPlace(firmware, 0, dromOffset, 0x80);
    putPlace(firmware, 5, signatureOffset - 4 + 0xFF, 5);
    sign(firmware);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(chip(firmware)) == U_SUCCESS);
    const UModelIndex item = firstItem(model, Types::ThunderboltFirmware);
    REQUIRE(item.isValid());
    CHECK(parser.getMessages().empty());
    const std::string info = str(model.info(item));
    CHECK(info.find("Signature: valid") != std::string::npos);
    return info;
}

TEST_CASE("A description of the board with a wrong checksum isn't shown, as retimers have other data there")
{
    const size_t offsets[] = { 9, dromDataOffset, 20,
                               0x29 }; // The checksum, and the first and last byte it covers
    for (size_t i = 0; i < sizeof(offsets) / sizeof(offsets[0]); i++) {
        CAPTURE(i);
        std::string description = drom();
        description[offsets[i]] ^= 1;
        CHECK(infoWithDrom(description).find("Board") == std::string::npos);
    }
    // One that states more bytes than there are
    CHECK(infoWithDrom(dromOf(std::string("\x01\xFF\x0F", 3))).find("Board") == std::string::npos);
    // The number of the unit isn't covered by it, and isn't shown, as it tells one machine from another
    std::string description = drom();
    description.replace(1, 8, "\x91\x92\x93\x94\x95\x96\x97\x98");
    const std::string info = infoWithDrom(description);
    CHECK(info.find("Board vendor: 00D4h (Acme)\nBoard model: B050h (Board 7)\n") != std::string::npos);
    CHECK(info.find("9192") == std::string::npos);
    CHECK(info.find("9291") == std::string::npos);
}

TEST_CASE("The description of a board in its third revision has the numbers of vendor and model in an entry")
{
    const std::string names("\x03\x81\x58\x07\x01"
                            "Acme\x00\x0A\x02"
                            "Board 7\x00",
                            20);
    const std::string product("\x0F\x09\x20\x04\xD4\x00\x50\xB0\x01\x02\x00\x00\x00\x00\x00", 15);
    const std::string start("\x03\x26\x00", 3);
    CHECK(infoWithDrom(dromOf(start + names + product))
              .find("Board vendor: 00D4h (Acme)\nBoard model: B050h (Board 7)\n")
          != std::string::npos);
    // Without that entry only the names are left, and without the names only the numbers
    CHECK(infoWithDrom(dromOf(std::string("\x03\x17\x00", 3) + names))
              .find("Board vendor: Acme\nBoard model: Board 7\n")
          != std::string::npos);
    CHECK(infoWithDrom(dromOf(std::string("\x03\x12\x00", 3) + product))
              .find("Board vendor: 00D4h\nBoard model: B050h\n")
          != std::string::npos);
    // An entry too short for its own size ends the list
    CHECK(infoWithDrom(dromOf(std::string("\x03\x27\x00\x01", 4) + names + product)).find("Board")
          == std::string::npos);
}

TEST_CASE("Firmware of a retimer says that it isn't for a host controller")
{
    std::string firmware = unsignedFirmware(weakTestKey());
    put(firmware, 5, 0x15EE, 2);
    put(firmware, 0x10, 0x14, 1);
    sign(firmware);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(chip(firmware)) == U_SUCCESS);
    const UModelIndex item = firstItem(model, Types::ThunderboltFirmware);
    REQUIRE(item.isValid());
    CHECK(str(model.text(item)) == "Retimer 33.05");
    CHECK(str(model.info(item)).find("Host controller: No\n") != std::string::npos);
}

TEST_CASE("Thunderbolt firmware for an unknown device shows its number, and an unknown kind of key isn't verified")
{
    for (int i = 0; i < 3; i++) {
        CAPTURE(i);
        std::string firmware = unsignedFirmware(weakTestKey());
        put(firmware, 5, 0x1133, 2);
        if (i == 1)
            put(firmware, headerOffset + 0x1C, 0x20, 4); // A 1024-bit key
        else if (i == 2)
            put(firmware, keyOffset + 0x100, 3, 4); // Another exponent
        sign(firmware);
        const UByteArray image = chip(firmware);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        const UModelIndex item = firstItem(model, Types::ThunderboltFirmware);
        REQUIRE(item.isValid());
        CHECK(str(model.text(item)) == "33.05");
        const std::string info = str(model.info(item));
        CHECK(info.find("Device ID: 1133h\n") != std::string::npos);
        const std::string result =
            i == 0 ? "Signature: valid" : "Signature: not verified, the kind of its key is unknown";
        CHECK(info.find(result) != std::string::npos);
        CHECK(parser.getMessages().empty());
    }
}

TEST_CASE("A list of Thunderbolt firmware that is too long, or leads out of the signed part, makes it invalid")
{
    for (int i = 0; i < 6; i++) {
        CAPTURE(i);
        std::string firmware = unsignedFirmware(weakTestKey());
        size_t listOffset = secondListOffset;
        if (i < 2) {
            // The last byte, or one more
            const size_t size = i == 0 ? 1 : 2;
            put(firmware, secondListOffset + 4, (firmwareSize - 1) | size << 24, 4);
        }
        else if (i < 4) {
            // As many places as the header has room for, or one more, of no bytes
            put(firmware, headerOffset + 0x80, 0, 4);
            const size_t count = i == 2 ? 20 : 21;
            put(firmware, headerOffset + 0x2C, count, 4);
        }
        else {
            // The longest second list, or a longer one, behind the rest
            putLabel(firmware, secondListOffset - 0x10, "unused");
            listOffset = firmwareSize + 0x10;
            firmware.resize(firmwareSize + 0x1000, '\0');
            putLabel(firmware, firmwareSize, "skip list");
            const size_t count = i == 4 ? 0x200 : 0x201;
            put(firmware, listOffset, count, 4);
            put(firmware, headerOffset + 0x18, 0xA1 + firmware.size() / 4, 4);
        }
        sign(firmware, listOffset);
        const UByteArray image = chip(firmware);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        const UModelIndex item = firstItem(model, Types::ThunderboltFirmware);
        REQUIRE(item.isValid());
        const std::string result = i % 2 == 0 ? "Signature: valid" : "Signature: invalid";
        CHECK(str(model.info(item)).find(result) != std::string::npos);
    }
}

TEST_CASE("Data that only look like Thunderbolt firmware stay padding, without a message")
{
    const struct {
        size_t offset;
        UINT64 value;
        size_t size;
    } cases[] = {
        { 0x75, 0, 4 },          // The parameters lead to the start,
        { 0x75, 0xFFFFFFFF, 4 }, // out of the data,
        { 0x75, 0x700, 4 },      // or to no label
        { 0x10E, 0x8, 4 },       // So does the DROM
        { 0x10E, 0xFFFFFFF0, 4 },
        { 0x600, 0x20435241, 8 },                               // Another label
        { headerOffset - 0x14, 0x58, 1 },                       // No signed header
        { headerOffset, 7, 4 },                                 // One of another type,
        { headerOffset + 0x10, 0x8087, 4 },                     // of another vendor,
        { headerOffset + 4, 0xFFFFFFFF, 4 },                    // longer than all of it,
        { headerOffset + 0x18, 0x40000000, 4 },                 // or for more than there is
        { headerOffset + 0x18, 0xA1 + signatureOffset / 4, 4 }, // or of its signature
        { headerOffset + 0x18, 0xA1 + 0x900 / 4, 4 },           // A signed part that ends in front of its header
        { headerOffset + 0x18, 0xA1 + 0x2001 / 4 + 1, 4 },      // or four bytes behind the data
        { keyOffset - 0x14, 0x58, 1 },                          // No key
        { signatureOffset - 0x14, 0x58, 1 },                    // No signature
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string firmware = signedFirmware();
        put(firmware, cases[i].offset, cases[i].value, cases[i].size);
        const UByteArray image = chip(firmware);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        CHECK(countItems(model, Types::ThunderboltFirmware) == 0);
        CHECK(parser.getMessages().empty());
    }
}

TEST_CASE("A label in front of the start of Thunderbolt firmware isn't one of its own")
{
    std::string firmware = signedFirmware();
    put(firmware, 0x75, 0, 4);
    std::string flash(0x1000, '\xFF');
    putLabel(flash, 0xFF0, "ARC PARM");
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(flash + firmware)) == U_SUCCESS);
    CHECK(countItems(model, Types::ThunderboltFirmware) == 0);
}

TEST_SUITE_END();

}
