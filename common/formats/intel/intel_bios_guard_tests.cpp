/* intel_bios_guard_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Tests of the BIOS Guard scripts.
 */

#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffsparser.h"
#include "../../parserinvariants.h"
#include "../../records.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "../../utility.h"
#include "../uefi/uefi_file.h"
#include "../uefi/uefi_section.h"
#include "intel_bios_guard.h"

namespace {

TEST_SUITE_BEGIN("intel_bios_guard");

// Of the script below, made with the published test key. Big-endian
static const char* scriptSignature =
    "755F34184EE5903E92A2840AE08BF03A678D4FB6E7EBC387C6D23B851A8D1D02CA9E3CE2AFF16CCDABCB37698DC6C927"
    "AAA501B399D0EF574B4AE94008D3A2A09EAD20D1BCEBD9E56E1ED99A27757E37D969722293B4643B5C26F67DB2CA92E5"
    "B653F18BF8369AF0EBEB356D828B279F66D9D9C2793120897B190D768BF0A8D8D3779F37D0AE7F91CAFB128539B50DD8"
    "8B204F0D403368D264B528155CE929824D57EC2F2817579B1F4086FE12F7FDA87B453CF14406D9C57D94227255DB5388"
    "38D9A1CC12519E90A4BA6A2F4A60FA98752402A5218E5AE01430C7853B69051CC18DE41450F94A41CF9EA0CD4D89F048"
    "4A7117E1A1B0484F549936FA1E8EF6CE";

static const size_t SCRIPT_SIZE = 3 * BIOS_GUARD_INSTRUCTION_SIZE;

static std::string scriptWithHeader()
{
    std::string header(sizeof(BIOS_GUARD_HEADER), '\0');
    put(header, offsetof(BIOS_GUARD_HEADER, VersionMajor), 2, 2);
    header.replace(offsetof(BIOS_GUARD_HEADER, Platform), 10, "MeteorLake");
    put(header, offsetof(BIOS_GUARD_HEADER, Attributes), BIOS_GUARD_ATTRIBUTE_SIGNED, 4);
    put(header, offsetof(BIOS_GUARD_HEADER, ScriptVersionMajor), 2, 2);
    put(header, offsetof(BIOS_GUARD_HEADER, ScriptSize), SCRIPT_SIZE, 4);
    put(header, offsetof(BIOS_GUARD_HEADER, BiosSvn), 0x12345678, 4);
    put(header, offsetof(BIOS_GUARD_HEADER, EcSvn), 0xFFFFFFFF, 4);
    return header + bytesOfHex("01000000000000005100080000000001FF00000000000000");
}

static std::string certificate(const UINT32 keyType, const UINT32 signatureType, const std::string & modulus,
                               const std::string & signature)
{
    std::string header(sizeof(BIOS_GUARD_CERTIFICATE_HEADER), '\0');
    put(header, offsetof(BIOS_GUARD_CERTIFICATE_HEADER, KeyType), keyType, 4);
    put(header, offsetof(BIOS_GUARD_CERTIFICATE_HEADER, SignatureType), signatureType, 4);
    std::string exponent(4, '\0');
    put(exponent, 0, 0x10001, 4);
    return header + std::string(modulus.rbegin(), modulus.rend()) + exponent + signature;
}

static std::string testCertificate()
{
    return certificate(1, 1, bytesOfHex(manifestKeyModulus), bytesOfHex(scriptSignature));
}

TEST_CASE("A signed BIOS Guard script is an item with the certificate as its tail")
{
    const std::string script = scriptWithHeader();
    const std::string signedScript = script + testCertificate();
    const UByteArray image = imageWithControllerFirmware("data" + signedScript + "data");
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(image).empty());
    CHECK(messageCount(parser, "BIOS Guard") == 0);
    REQUIRE(countItems(model, Types::BiosGuardScript) == 1);
    const UModelIndex index = firstItem(model, Types::BiosGuardScript);
    CHECK(str(model.name(index)) == "BIOS Guard script");
    CHECK(str(model.text(index)) == "MeteorLake");
    CHECK(str(itemTypeToUString(Types::BiosGuardScript)) == "BIOS Guard script");
    CHECK(model.headerSize(index) == sizeof(BIOS_GUARD_HEADER));
    CHECK(model.bodySize(index) == SCRIPT_SIZE);
    CHECK(model.tailSize(index) == signedScript.size() - script.size());
    CHECK(str(model.info(index))
              .find("Version: 2.0\nPlatform: MeteorLake\nAttributes: 00000001h (signed)\nScript version: 2.0\n"
                    "Script size: 18h (24)\nBIOS SVN: 12345678h\nEC SVN: FFFFFFFFh\nVendor info: 00000000h\n")
          != std::string::npos);
    CHECK(str(model.info(index)).find("Signature scheme: RSA-2048 with SHA256\nSignature: valid")
          != std::string::npos);
    CHECK(ownProtections(model, index) == "SHA-256 signature valid 0h+48h own 48h+20Ch\n");
    const std::string security = str(parser.getSecurityInfo());
    CHECK(security.find("BIOS Guard script found at base ") != std::string::npos);
    CHECK(security.find("Platform: MeteorLake\n") != std::string::npos);
    CHECK(security.find(std::string(manifestKeyModulus, 64)) != std::string::npos);
}

TEST_CASE("The signature of a BIOS Guard script covers its header and its instructions")
{
    const size_t offsets[] = { offsetof(BIOS_GUARD_HEADER, VendorInfo),
                               sizeof(BIOS_GUARD_HEADER) + BIOS_GUARD_INSTRUCTION_SIZE + 4 };
    for (size_t i = 0; i < sizeof(offsets) / sizeof(offsets[0]); i++) {
        CAPTURE(i);
        std::string script = scriptWithHeader();
        script[offsets[i]] ^= 0x10;
        const UByteArray image = imageWithControllerFirmware(script + testCertificate());
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        REQUIRE(countItems(model, Types::BiosGuardScript) == 1);
        const UModelIndex index = firstItem(model, Types::BiosGuardScript);
        CHECK(str(model.info(index)).find("Signature: invalid") != std::string::npos);
        CHECK(ownProtections(model, index) == "SHA-256 signature invalid 0h+48h own 48h+20Ch\n");
        const std::vector<Message> messages = parser.getMessages();
        size_t found = 0;
        for (size_t j = 0; j < messages.size(); j++) {
            if (messages[j].number != BiosGuardMessages::SignatureInvalid)
                continue;
            found++;
            CHECK(str(messages[j].text) == "BIOS Guard script signature is invalid");
            CHECK(messages[j].level == MessageLevels::Error);
            CHECK(messages[j].index == index);
        }
        CHECK(found == 1);
    }
}

TEST_CASE("The type of its certificate tells the key and hash of a BIOS Guard script")
{
    const std::string small(0x100, '\x5A');
    const std::string large(0x180, '\x5A');
    const struct {
        std::string behind;
        size_t tailSize;
        const char* info;
    } cases[] = {
        { certificate(1, 1, small, small), 0x20C, "Signature scheme: RSA-2048 with SHA256\n" },
        { certificate(2, 3, large, large), 0x30C, "Signature scheme: RSA-3072 with SHA256\n" },
        { certificate(3, 5, large, large), 0x30C, "Signature scheme: RSA-3072 with SHA384\n" },
        { certificate(1, 3, large, large), 0,
          "Signature: not verified\n  no known certificate follows the script" },
        { certificate(4, 5, large, large), 0,
          "Signature: not verified\n  no known certificate follows the script" },
        { std::string(), 0, "Signature: not verified\n  no known certificate follows the script" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const UByteArray image = imageWithControllerFirmware(scriptWithHeader() + cases[i].behind);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        REQUIRE(countItems(model, Types::BiosGuardScript) == 1);
        const UModelIndex index = firstItem(model, Types::BiosGuardScript);
        CHECK(model.tailSize(index) == cases[i].tailSize);
        CHECK(str(model.info(index)).find(cases[i].info) != std::string::npos);
        CHECK(ownProtections(model, index).empty() == (cases[i].tailSize == 0));
    }
}

TEST_CASE("A BIOS Guard script without the attribute has no signature")
{
    std::string script = scriptWithHeader();
    script[offsetof(BIOS_GUARD_HEADER, Attributes)] = 0;
    const UByteArray image = imageWithControllerFirmware(script + testCertificate());
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    REQUIRE(countItems(model, Types::BiosGuardScript) == 1);
    const UModelIndex index = firstItem(model, Types::BiosGuardScript);
    CHECK(model.tailSize(index) == 0);
    CHECK(str(model.info(index)).find("Signature") == std::string::npos);
}

TEST_CASE("Data that only starts like a BIOS Guard script is none")
{
    const size_t scriptStart = sizeof(BIOS_GUARD_HEADER);
    const struct {
        size_t offset;
        std::string bytes;
    } cases[] = {
        { offsetof(BIOS_GUARD_HEADER, VersionMinor), "\x01" },
        { offsetof(BIOS_GUARD_HEADER, Platform), std::string(1, '\0') },
        { offsetof(BIOS_GUARD_HEADER, Platform) + 1, "\x1F" },
        { offsetof(BIOS_GUARD_HEADER, Platform) + 1, "\x7F" },
        { offsetof(BIOS_GUARD_HEADER, Platform) + 12, "A" }, // Behind the zero that ends the name
        { offsetof(BIOS_GUARD_HEADER, DataSize), "\x01" },   // A part of an update package
        { offsetof(BIOS_GUARD_HEADER, ScriptSize), std::string(1, '\0') },
        { offsetof(BIOS_GUARD_HEADER, ScriptSize), "\x14" },
        { offsetof(BIOS_GUARD_HEADER, ScriptSize), "\x10" }, // It ends with another instruction
        { offsetof(BIOS_GUARD_HEADER, ScriptSize) + 3, "\x7F" },
        { scriptStart + SCRIPT_SIZE - 1, "\x01" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string script = scriptWithHeader();
        script.replace(cases[i].offset, cases[i].bytes.size(), cases[i].bytes);
        const UByteArray image = imageWithControllerFirmware(script + testCertificate());
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        CHECK(countItems(model, Types::BiosGuardScript) == 0);
    }
}

static std::string instruction(const UINT16 number, const UINT8 first = 0, const UINT8 second = 0,
                               const UINT32 third = 0)
{
    std::string bytes(sizeof(BIOS_GUARD_INSTRUCTION), '\0');
    put(bytes, offsetof(BIOS_GUARD_INSTRUCTION, Number), number, 2);
    bytes[offsetof(BIOS_GUARD_INSTRUCTION, First)] = (char)first;
    bytes[offsetof(BIOS_GUARD_INSTRUCTION, Second)] = (char)second;
    put(bytes, offsetof(BIOS_GUARD_INSTRUCTION, Third), third, 4);
    return bytes;
}

// A script without a signature, which states the size of its data
static std::string scriptOf(const std::string & instructions, const UINT32 dataSize = 0)
{
    std::string header = scriptWithHeader().substr(0, sizeof(BIOS_GUARD_HEADER));
    header[offsetof(BIOS_GUARD_HEADER, Attributes)] = 0;
    put(header, offsetof(BIOS_GUARD_HEADER, ScriptSize), instructions.size(), 4);
    put(header, offsetof(BIOS_GUARD_HEADER, DataSize), dataSize, 4);
    return header + instructions;
}

TEST_CASE("The info of a BIOS Guard script lists its instructions")
{
    const std::string code = instruction(0x01)
        + instruction(0x51, 7, 0, 0x1000)
        + instruction(0x10, 0, 1, 2)
        + instruction(0x61, 10, 1)
        + instruction(0x77, 1, 2, 0x20)
        + instruction(0x92, 0, 0, 3)
        + instruction(0xA1, 5, 0, 6)
        + instruction(0x18, 1, 2, 3)
        + instruction(0x14, 0, 9)
        + instruction(0xFF);
    const UByteArray image = imageWithControllerFirmware(scriptOf(code));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex index = firstItem(model, Types::BiosGuardScript);
    REQUIRE(index.isValid());
    const std::string wanted = "Vendor info: 00000000h\n"
                               "Instructions:\n"
                               "  0  begin\n"
                               "  1  set R7, 1000h\n"
                               "  2  write F0, B1, R2\n"
                               "  3  load word R10, B1\n"
                               "  4  compare B1, B2, 20h\n"
                               "  5  jump if not equal to 3\n"
                               "  6  log 5h, 6h\n"
                               "  7  unknown 18h: 1h, 2h, 3h\n"
                               "  8  unknown 14h: 0h, 9h, 0h\n" // It has no second operand
                               "  9  end";
    CHECK(str(model.info(index)).find(wanted) != std::string::npos);
}

TEST_CASE("The three numbers of a known BIOS Guard script tell what it copies")
{
    const std::string start = instruction(0x01) + instruction(0x51, 8, 0, 0xE00000);
    const std::string end = instruction(0x51, 7, 0, 0xA00000) + instruction(0x00) + instruction(0xFF);
    const UByteArray script = toBytes(start + instruction(0x51, 9, 0, 0x400000) + end);
    UByteArray known;
    REQUIRE(biosGuardScriptHash(script, known));
    UByteArray sameKind;
    REQUIRE(biosGuardScriptHash(toBytes(start + instruction(0x51, 9, 0, 0x1000) + end), sameKind));
    CHECK(sameKind == known);

    BiosGuardCopy copy = { };
    REQUIRE(findBiosGuardCopy(script, known, copy));
    CHECK(copy.source == 0xE00000);
    CHECK(copy.target == 0xA00000);
    CHECK(copy.size == 0x400000);

    const std::string others[] = {
        start + instruction(0x51, 9, 0, 0x400000) + instruction(0x51, 7, 0, 0xA00000) + instruction(0xFF),
        start + instruction(0x51, 9, 1, 0x400000) + end,  // Another operand
        start + instruction(0x51, 10, 0, 0x400000) + end, // Another register
        instruction(0x01) + instruction(0xFF),
    };
    for (size_t i = 0; i < sizeof(others) / sizeof(others[0]); i++) {
        CAPTURE(i);
        CHECK_FALSE(findBiosGuardCopy(toBytes(others[i]), known, copy));
    }
}

TEST_CASE("What a script copies becomes two ranges of the image, the boot block as the second one")
{
    const UINT32 base = 0x1000;
    const UINT32 regionSize = 0x8000;
    const BiosGuardCopy copies[] = { { 0x6000, 0x4000, 0x2000 }, { 0x4000, 0x6000, 0x2000 } };
    for (size_t i = 0; i < sizeof(copies) / sizeof(copies[0]); i++) {
        CAPTURE(i);
        COPIED_RANGES_RECORD ranges = { };
        REQUIRE(biosGuardCopiedRanges(copies[i], base, regionSize, ranges));
        CHECK(ranges.first == 0x5000);
        CHECK(ranges.second == 0x7000);
        CHECK(ranges.size == 0x2000);
        CHECK(ranges.certain);
    }
    const BiosGuardCopy others[] = {
        { 0x6000, 0x4000, 0x2001 },     // Runs past the region and over the other range
        { 0x7000, 0x1000, 0x2000 },     // Runs past the region
        { 0x4000, 0x5000, 0x2000 },     // One over the other
        { 0x4000, 0x6000, 0 },          // Nothing
        { 0xFFFFF000, 0x4000, 0x2000 }, // Its end isn't a number of 32 bits
    };
    for (size_t i = 0; i < sizeof(others) / sizeof(others[0]); i++) {
        CAPTURE(i);
        COPIED_RANGES_RECORD ranges = { };
        CHECK_FALSE(biosGuardCopiedRanges(others[i], base, regionSize, ranges));
    }
}

TEST_CASE("A BIOS Guard package whose data aren't with it is an item, also with another one behind it")
{
    const std::string code = instruction(0x01) + instruction(0x51, 7, 0, 0x1000) + instruction(0xFF);
    std::string package = scriptOf(code, 0x400000);
    package[offsetof(BIOS_GUARD_HEADER, Attributes)] = BIOS_GUARD_ATTRIBUTE_SIGNED;
    package += testCertificate();
    const UByteArray image = imageWithControllerFirmware(package + package + "_END_");
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(image).empty());
    CHECK(messageCount(parser, "BIOS Guard") == 0);
    CHECK(countItems(model, Types::BiosGuardScript) == 2);
    const UModelIndex index = firstItem(model, Types::BiosGuardScript);
    REQUIRE(index.isValid());
    CHECK(model.fullSize(index) == package.size());
    const std::string info = str(model.info(index));
    CHECK(info.find("\nData size: 400000h (4194304), not in the package\n") != std::string::npos);
    CHECK(info.find("\nSignature: not verified, the data aren't in the package\n") != std::string::npos);
    CHECK(ownProtections(model, index).find("signature not verified") != std::string::npos);
}

TEST_CASE("A BIOS Guard package with its data, or without them but with an unknown instruction, is no item")
{
    const std::string begin = instruction(0x01);
    const std::string end = instruction(0xFF);
    const std::string packages[] = {
        scriptOf(begin + end, 0x10) + std::string(0x10, 'd'),
        scriptOf(begin + instruction(0x18) + end, 0x400000),
        scriptOf(begin + instruction(0x90, 0, 0, 3) + end, 0x400000), // A jump behind the end
        scriptOf(begin + instruction(0x14, 0, 9) + end, 0x400000),    // An operand that has no meaning
    };
    for (size_t i = 0; i < sizeof(packages) / sizeof(packages[0]); i++) {
        CAPTURE(i);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(imageWithControllerFirmware(packages[i])) == U_SUCCESS);
        CHECK(countItems(model, Types::BiosGuardScript) == 0);
    }
}

// A block of an update package: a signed script with its data and its certificate. The key is made for tests
static std::string signedBlock(const std::string & instructions, const std::string & data)
{
    std::string block = scriptOf(instructions, (UINT32)data.size());
    block[offsetof(BIOS_GUARD_HEADER, Attributes)] = BIOS_GUARD_ATTRIBUTE_SIGNED;
    block += data;
    const std::string hash = byteString(hashOf(TCG_HASH_ALGORITHM_ID_SHA256, toBytes(block)));
    return block + certificate(1, 1, weakTestKey(), weakKeySignature(TCG_HASH_ALGORITHM_ID_SHA256, hash));
}

static const UINT32 CERTIFICATE_SIZE = 8 + 0x100 + 4 + 0x100;

TEST_CASE("A BIOS Guard block is its script, its data and its certificate")
{
    const std::string code = instruction(0x01) + instruction(0x54, 0, 0, 0x1000) + instruction(0xFF);
    const std::string data(0x1000, 'd');
    const std::string signedOne = signedBlock(code, data);
    const UByteArray bytes = toBytes("front" + signedOne + "behind");
    BiosGuardBlock block;
    REQUIRE(readBiosGuardBlock(ByteReader(bytes), 5, block));
    CHECK(block.dataOffset == 0x30 + 0x18);
    CHECK(block.certificateSize == CERTIFICATE_SIZE);
    CHECK(block.size == signedOne.size());
    CHECK(block.header.DataSize == 0x1000);

    const std::string unsignedOne = scriptOf(code, 0x1000) + data;
    const UByteArray unsignedBytes = toBytes(unsignedOne);
    REQUIRE(readBiosGuardBlock(ByteReader(unsignedBytes), 0, block));
    CHECK(block.certificateSize == 0);
    CHECK(block.size == unsignedOne.size());
}

TEST_CASE("A BIOS Guard block that is cut off, or whose sizes don't fit, is none")
{
    const std::string code = instruction(0x01) + instruction(0xFF);
    const std::string good = signedBlock(code, std::string(0x40, 'd'));
    std::vector<std::string> blocks;
    blocks.push_back(good.substr(0, good.size() - 1));
    blocks.push_back(good.substr(0, good.size() - CERTIFICATE_SIZE));
    blocks.push_back(scriptOf(code, 0x40) + std::string(0x3F, 'd'));
    blocks.push_back(scriptOf(code, 0xFFFFFFFF) + std::string(0x40, 'd'));
    std::string other = good;
    other[good.size() - CERTIFICATE_SIZE] = 9; // No known type of key
    blocks.push_back(other);
    other = good;
    other[sizeof(BIOS_GUARD_HEADER) + 8] = 1; // The last instruction isn't the end
    blocks.push_back(other);
    for (size_t i = 0; i < blocks.size(); i++) {
        CAPTURE(i);
        const UByteArray bytes = toBytes(blocks[i]);
        BiosGuardBlock block;
        CHECK_FALSE(readBiosGuardBlock(ByteReader(bytes), 0, block));
    }
}

TEST_CASE("The first numbers of a BIOS Guard script tell where its block goes")
{
    const std::string begin = instruction(0x01);
    const std::string flash = instruction(0x55, 0, 0, 0x72F000);
    const std::string buffer = instruction(0x53, 0, 0, 0xF000);
    const std::string other = instruction(0x55, 1, 0, 0x5000) + instruction(0x53, 1, 0, 0x6000);
    const std::string end = instruction(0xFF);
    UINT32 address = 0;
    CHECK(biosGuardBlockAddress(toBytes(begin + other + buffer + flash + end), address));
    CHECK(address == 0x720000);
    address = 0;
    CHECK(biosGuardBlockAddress(toBytes(begin + flash + buffer + instruction(0x55, 0, 0, 0x1000) + end), address));
    CHECK(address == 0x720000);
    CHECK_FALSE(biosGuardBlockAddress(toBytes(begin + flash + end), address));
    CHECK_FALSE(biosGuardBlockAddress(toBytes(begin + buffer + end), address));
    CHECK_FALSE(biosGuardBlockAddress(toBytes(begin + buffer + instruction(0x55, 0, 0, 0xE000) + end), address));
}

TEST_CASE("The signature of a BIOS Guard block covers its data")
{
    std::string block = signedBlock(instruction(0x01) + instruction(0xFF), std::string(0x1000, 'd'));
    const size_t signedSize = block.size() - CERTIFICATE_SIZE;
    const UByteArray certificateBytes = toBytes(block.substr(signedSize));
    BiosGuardSignature check = checkBiosGuardSignature(toBytes(block.substr(0, signedSize)), certificateBytes);
    CHECK(check.result == IntegrityResults::Valid);
    CHECK(check.keySize == 0x100);
    CHECK(check.hashAlgorithm == TCG_HASH_ALGORITHM_ID_SHA256);
    CHECK((byteString(check.modulus) == weakTestKey()));
    CHECK(check.exponent == 0x10001);

    block[signedSize - 1] ^= 1;
    check = checkBiosGuardSignature(toBytes(block.substr(0, signedSize)), certificateBytes);
    CHECK(check.result == IntegrityResults::Invalid);

    std::string unknown = byteString(certificateBytes);
    unknown[0] = 9;
    check = checkBiosGuardSignature(toBytes(block.substr(0, signedSize)), toBytes(unknown));
    CHECK(check.result == IntegrityResults::NotVerified);
    CHECK(check.keySize == 0);
}

TEST_CASE("A BIOS Guard script stays with its file outside a volume, which the brute-force search finds")
{
    const std::string section = ffsSection(EFI_SECTION_RAW, scriptWithHeader() + testCertificate());
    const std::string file = ffsFile(0x41, EFI_FV_FILETYPE_FREEFORM, section);
    // The data of a padding file is a raw area, in which the normal parse finds no files
    const std::string data = std::string(8, '\x3C') + file + std::string(8, '\x3C');
    const UByteArray image = toBytes(topVolume({ ffsFile(0xFF, EFI_FV_FILETYPE_PAD, data) }));
    TreeModel normalModel;
    TreeModel model;
    FfsParser normal(&normalModel);
    FfsParser parser(&model);
    REQUIRE(normal.parse(image) == U_SUCCESS);
    parser.setBruteForce(true);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    REQUIRE(countItems(normalModel, Types::BiosGuardScript) == 1);
    // The item of the normal parse is marked for removal, and the one in the file follows it
    CHECK(countItems(model, Types::BiosGuardScript) == 2);
    CHECK(countItems(model, Types::File) == countItems(normalModel, Types::File) + 1);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_SUITE_END();

}
