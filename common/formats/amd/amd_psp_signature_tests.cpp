/* amd_psp_signature_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the files the directories of AMD flash images list.
 */

#include <algorithm>
#include <cstddef>
#include <string>
#include <utility>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/parsed_image.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../buildoutcome.h"
#include "../../buildsession.h"
#include "../../crypto/sha2.h"
#include "../../ffsparser.h"
#include "../../parsercontext.h"
#include "../../rawarea.h"
#include "../../third-party/zlib/zlib.h"
#include "../../treemodel.h"
#include "amd_efs.h"
#include "amd_psp_directory.h"
#include "amd_psp_file.h"
#include "amd_psp_signature.h"

namespace {

TEST_SUITE_BEGIN("amd_psp_signature");

// RSASSA-PSS signatures with SHA-256 of the key and files below, made with the published test key of
// manifestKeyModulus. Big-endian
static const char keySignature[] =
    "6FC8E558C577EF0398A3B6F65D4F105D9D7B5B253D6F9F42916B67A825D92C6A553BDBE008C44EB4B6A309B9203707D5"
    "1C6E1C4DC302856B859DA6A1423E05A7C0AAED2D9FDFB6DE850A43B6689B14FAA9C5D2D77F52646565F2B71AE37B8FC6"
    "0639CADC0829AC2C8465DCFCDBE45E51538B78CB4730E406C284CEE95B264D277AAD2F4736E5224D66D1A05A24D417BE"
    "262E8C0BBE84DDD645000C03B168C60D092B8C997DCC2A3C8BB6E78EC7EC70C2A8E801BDA66CFC32FF17A234D3397EE5"
    "3419988F97C8881AD4750AC58FD7D49C2E13A2EF3B7F67957BBE386BD520F729B649461122747EACF93FCA0DABD76D6E"
    "912C386DD7883053335DA8CD79C3D793";
static const char plainSignature[] =
    "7BB91A60F72735A0A1ECE077856A58CAC436365F769D63141C87CE53C264356E5FE66D31F67B1C49DBEEA2BF0B3EA352"
    "4C76C7D4D7C014224540F2D375D5BBF9AAE4C84CB9279542EB1C71DD3FC4FCD70A5D2E1063C542577AA495715DAB97FF"
    "C40F6E7AD960D20FB5494B1E6C851B4A0C454BD0B20FE4A64803184F5A1CC9672AF9F59AD453BD60D2AAAF77CD5CEAEE"
    "8EA2B7E03B556EB5B38448CA384E9BB1B8DF60B7E034B1E0E760C5E923B74788852D008E1F30AE8DE5E7310F70293236"
    "BDE4ED1F9BC2C4F53C549B1D5137110A14D7C2B39FC345660E8CC5C5E0C6C0F68899F847A25F2848EE8D7288C4475E8E"
    "7D3CF0E192D440CACBDCCB1F8F44EC8F";
static const char encryptedSignature[] =
    "9F248667B10E65D76F9A23529915B4E2A23F6D9D8EA37438AC7769E0BF6407AEC05EA7BC13D05B5A685BFA38D858619D"
    "BEFF10260243DC2D87D059976FF43430EB62DDA8649E7F3C617C8EF104F8B21E20DF14F770A62B3B243343607393350A"
    "7392BB69CA13920F333C3A47E60FBB258B477B80F5016DFE6FB8A1FCE12178CC9B3CE4728ECDD953FC51428F34EA3C4C"
    "B46E62B8A1D11CDBBBE768A2CE3A187137198ADEE63FCBE0B7FF090508D095886C5056B8FCFD94CCE0A74C79B6AA6108"
    "5210C58FFA8F77D0222C1D5A8D9F9062CA059648008A7D16899C4D0C63B3D80E00F1F3151D7FAC3247DCD700483E44C2"
    "E1FBCBB108FCE1648B28CF533AEDFB75";
static const char plainBiosSignature[] =
    "81F56D847BE2C5EA217961773F57A51432F322A7119F4823F80D41D1B0771262E2812A6B0829E0690877CDD8A0E59D50"
    "1FC918EBD4070BFA89555F07F328863014021D27FDF20D457CC5FA6345F03483CFC51CBE2FA7581BD46967F0289AE5C0"
    "2F72279324321B5A50BCD751520B5F861BD069B0D11947F5FCF134843E0E54AC128D1AEFBB7240506BE39ABD619E35EF"
    "8F8E34E067596D81637D7D3ADD47ED93E1458ED7F6A3397CDC544D1CC9F8DD0873E8D4E374F7760E00A4905822C1FF64"
    "182ED72A5C1665174ECF2DBAEAE9D9108256EBC1735F81CCA45E49BC308C9B1CC6EF752D05DBBC89B61729C66C4D45DF"
    "E7A588C6AC1FD3CCB975B00A8316D5E6";
static const char packedBiosSignature[] =
    "5A2B90447C2E8AE392BCE9B2D1033F6ECAFDD6B68D2143721052B0B978918D02B30E8AFFCEF6FDE5BE2AFEA9A18AB3EF"
    "E913AC159B57FC7B28444573A05AF36E34C7B064C10D29FE089E64CD79753F8506BD1AFFC47F96240771684CE63111C7"
    "5AC4C692EDCA28D4BBEBCA2E573EC2E1ACA9DD8F4144DC827E279CB3B495D31FE34DC38D1D07D6C93759F21F6C214624"
    "8B7AE5D5D4127D230560BFB2E321311E6510268E4271F3A56D91818DA0F2830FA6680EEC8E7EF9C9B9BA29846E3651CA"
    "C491CC74DB724FE4B8225395B6C2F672608D7480A9217A2FEC1252E2D87C51377751EE6066CE6CDEE2497678473B8902"
    "923413EC1B4F6019903FB586DD622405";
static const char packedFirstSignature[] =
    "3F7449C7610D41A951D2B5858CD65305A2C8D3384E52EAA2C51C33C70E3A5C1243F7D8DBDCC36915CD585DBCE3E5F51D"
    "CFC4CE0B3132AAF625BA0CD0EC52F5A958D14D6450B840B93D1E6B729C84ADF56C4A2777E7B100ADC7EE7E772F95FE5C"
    "D158A96E6B1CB27CAB235220668B6BA73FE7D0EAC506144297A8D5186613C592509E4209A7B48133B8DA0DB95C249C4C"
    "2257633D5086BF0E277D69F98C89E2B00A9572B7DC6148F686E7FD6BAF5A26CDF2017DFEFEB8C2A3056C42E37EADCA57"
    "245955EA69E0BD8EFF3360A377FF81383224033158B813A973E89D5F0AB45741EF62031D645877B993FA327C5703AC3C"
    "CABF6490BA60A3823CC1B3935A9A36F2";
static const char unpackedSignature[] =
    "78ABA1172CCBA7D729FC83B465F5B5A9FE37B1FBD973F360BC63CC1A34B798A786A9929491F27CA7A9235CB4F9E9341B"
    "B71724B815432116102543830BF2CE83F31A7F1649FF8780935725AA877CC90E0A3F209A925D40E406179ECA29853982"
    "A69174C2E1289054151BA22BE2B88C03D674B136E7FD43ABB4BD16AC9FA8C6513CECDAD636751BD29ED61D24DBCE743A"
    "48BAB177248EAD2FE44EC540401338028755E3EE96AD0BC02644240CC66D4AEEACDADFD30D2C2303FE95ADBC0E15A788"
    "874F93364E84CFFFEB102C676364B83D36070FF4DA22620E2A64A298027C3C1CF4822444805488A9A626BF3BF94F7736"
    "668D919BA0CF2BCBFD5FFA37D4FA160B";
static const char storedSignature[] =
    "8BDA45759E25BB95BC7A8FCC8C9DEDE11AF119F3AF2E7F058AE6D8E43E1626D966285761252FDEA76399D525F3D76D3F"
    "3364FC74E6C998128112E65A5E7D4272F39107D8F151D7E9AA233B48C200540D3C78FC5CA144AE34336C6AC1F4A913FB"
    "CEF3700B6F1613660056FB1EF4EEB359AA28207B90B5611229301CC0CA8432365A4B4EE4A90874F7C3AB73C97E752A20"
    "4851726A53F93311FD9EBFD5AD9B9A1BBC07986AC07CF94C352182517815A962F13132EAD8352C1CD86DFCE6BD330F0B"
    "198A1FDBF8933D88B2176724FD42B43238B2F2FBD47BAB3A93AF02DE6E5C9A16E6F95A00E5BC63F4B598E6766DD1316C"
    "1F900F09B68F609C04FEB221FF78DBC2";

// The IDs of the keys are 16 times one letter: R the root, S the one that signs the files
static std::string pspKey(const char id, const char certifyingId, const UINT32 usage)
{
    std::string key(sizeof(AMD_PSP_KEY_HEADER), '\0');
    put(key, 0, AMD_PSP_KEY_VERSION, 4);
    key.replace(offsetof(AMD_PSP_KEY_HEADER, KeyId), 16, 16, id);
    key.replace(offsetof(AMD_PSP_KEY_HEADER, CertifyingKeyId), 16, 16, certifyingId);
    put(key, offsetof(AMD_PSP_KEY_HEADER, Usage), usage, 4);
    put(key, offsetof(AMD_PSP_KEY_HEADER, ExponentBits), 2048, 4);
    put(key, offsetof(AMD_PSP_KEY_HEADER, ModulusBits), 2048, 4);
    std::string exponent(0x100, '\0');
    put(exponent, 0, 65537, 4);
    const std::string modulus = bytesOfHex(manifestKeyModulus);
    return key + exponent + std::string(modulus.rbegin(), modulus.rend());
}

static std::string littleEndianSignature(const char* signature)
{
    const std::string bytes = bytesOfHex(signature);
    return std::string(bytes.rbegin(), bytes.rend());
}

static std::string signingKey()
{
    return pspKey('S', 'R', 2) + littleEndianSignature(keySignature);
}

// The size in the header leaves room behind the signature of the plain file
static std::string fileHeader(const UINT32 signedSize, const UINT32 compressedSize, const bool isCompressed)
{
    std::string header(AMD_PSP_FILE_HEADER_SIZE, '\0');
    put(header, offsetof(AMD_PSP_FILE_HEADER, Signature), AMD_PSP_FILE_HEADER_SIGNATURE, 4);
    put(header, offsetof(AMD_PSP_FILE_HEADER, SignedSize), signedSize, 4);
    put(header, offsetof(AMD_PSP_FILE_HEADER, Signed), 1, 4);
    header.replace(offsetof(AMD_PSP_FILE_HEADER, KeyId), 16, 16, 'S');
    put(header, offsetof(AMD_PSP_FILE_HEADER, Compressed), isCompressed, 4);
    put(header, offsetof(AMD_PSP_FILE_HEADER, CompressedSize), compressedSize, 4);
    put(header, offsetof(AMD_PSP_FILE_HEADER, SizeInFlash), 0x300, 4);
    return header;
}

static std::string plainFile()
{
    return fileHeader(0x40, 0, false) + std::string(0x40, 'p');
}

// Stored without compression, so that every version of zlib makes the same stream
static std::string zlibStream(const std::string & data, const int level = Z_NO_COMPRESSION)
{
    uLongf size = compressBound((uLong)data.size());
    std::string stream(size, '\0');
    REQUIRE(compress2(reinterpret_cast<Bytef*>(&stream[0]), &size, reinterpret_cast<const Bytef*>(data.data()),
                      (uLong)data.size(), level)
            == Z_OK);
    return stream.substr(0, size);
}

// An AMD image of 256 KB with these files in its PSP directory, 1000h bytes for each
static std::string amdImageWithFiles(const std::vector<std::string> & files)
{
    const UINT32 imageAddress = 0xFFFC0000;
    const UINT32 firstFile = 0x24000;
    std::string bytes(0x40000, '\xFF');
    std::vector<std::string> entries;
    for (size_t i = 0; i < files.size(); i++) {
        const UINT32 offset = firstFile + (UINT32)i * 0x1000;
        entries.push_back(
            pspEntry((UINT8)(AMD_FW_PSP_SMU_FIRMWARE), (UINT32)files[i].size(), imageAddress + offset));
        bytes.replace(offset, files[i].size(), files[i]);
    }
    const std::string directory = amdDirectory(AMD_PSP_DIRECTORY_HEADER_SIGNATURE, entries);
    bytes.replace(0x21000, directory.size(), directory);
    put(bytes, AMD_EMBEDDED_FIRMWARE_OFFSET, AMD_EMBEDDED_FIRMWARE_SIGNATURE, 4);
    put(bytes, AMD_EMBEDDED_FIRMWARE_OFFSET + offsetof(AMD_EMBEDDED_FIRMWARE, PSP_Directory),
        imageAddress + 0x21000, 4);
    return bytes;
}

static std::string infoAndRecords(const TreeModel & model, const UINT32 base)
{
    const UModelIndex file = model.findByBase(base);
    REQUIRE(model.type(file) == Types::PspFile);
    const std::string info = str(model.info(file));
    const size_t start = std::min(info.find("\nSign"), info.find("\nKey ID"));
    std::string text;
    if (start != std::string::npos)
        text = info.substr(start);
    return text + "\n" + ownProtections(model, file);
}

TEST_CASE("The keys of an AMD image are shown, and their signatures verified with the key that certifies them")
{
    std::vector<std::string> files;
    files.push_back(pspKey('R', 'R', 0));
    files.push_back(signingKey());
    files.push_back(signingKey());
    files.back()[offsetof(AMD_PSP_KEY_HEADER, Usage)] = 8;
    files.push_back(pspKey('T', 'U', 0x27) + std::string(0x100, 's'));
    files.push_back(files.front());
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(amdImageWithFiles(files))) == U_SUCCESS);

    const std::string signer = "Certified by: 52525252525252525252525252525252\n";
    const std::string own = " 0h+240h own 240h+100h\n";
    const std::string rootResult = "Signature: not verified\n  the hash of the key is in the processor\n"
                                   "SHA-256 signature not verified 0h+240h\n";
    CHECK(infoAndRecords(model, 0x24000)
          == "\nKey ID: 52525252525252525252525252525252\nKey usage: 0h (AMD code)\nKey size: 2048 bits\n"
             "Certified by: itself, a root key\n"
              + rootResult);
    CHECK(infoAndRecords(model, 0x25000)
          == "\nKey ID: 53535353535353535353535353535353\nKey usage: 2h (AMD and BIOS code)\nKey size: 2048 bits\n"
              + signer
              + "Signature: valid\nSHA-256 signature valid"
              + own);
    CHECK(infoAndRecords(model, 0x26000)
          == "\nKey ID: 53535353535353535353535353535353\nKey usage: 8h (platform secure boot)\n"
             "Key size: 2048 bits\n"
              + signer
              + "Signature: invalid\nSHA-256 signature invalid"
              + own);
    CHECK(infoAndRecords(model, 0x27000)
          == "\nKey ID: 54545454545454545454545454545454\nKey usage: 27h\nKey size: 2048 bits\n"
             "Certified by: 55555555555555555555555555555555\n"
             "Signature: not verified, its key isn't in the image\n"
             "SHA-256 signature not verified 0h+340h\n");
    CHECK(messageCount(parser, "Signature of the PSP key is invalid") == 1);
    // The copy of the root key is shown once
    const std::string security = str(parser.getSecurityInfo());
    const size_t first = security.find("Key ID: 52525252");
    CHECK(security.find("Key ID: 52525252", first + 1) == std::string::npos);
    CHECK(security.find("Key ID: 52525252525252525252525252525252\nKey usage: 0h (AMD code)\n"
                        "Certified by: itself, a root key\nRSA public key:\nB9D12BAED86EB560")
          != std::string::npos);
}

TEST_CASE("A root key that names no certifier has no signature to verify, and only the processor knows it")
{
    std::string key = pspKey('R', 'R', 0);
    key.replace(offsetof(AMD_PSP_KEY_HEADER, CertifyingKeyId), 16, 16, '\0');
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(amdImageWithFiles(std::vector<std::string>(1, key)))) == U_SUCCESS);
    CHECK(infoAndRecords(model, 0x24000)
          == "\nKey ID: 52525252525252525252525252525252\nKey usage: 0h (AMD code)\nKey size: 2048 bits\n"
             "Certified by: none, a root key\n"
             "Signature: not verified\n  the hash of the key is in the processor\n"
             "SHA-256 signature not verified 0h+240h\n");
}

// Makes LMS signatures of RFC 8554 with a tree of 32 leaves and W8. The key is made here from its name, and is
// good for tests only
class LmsSigner {
public:
    explicit LmsSigner(const char name) : seed(32, name), identifier(16, name)
    {
        nodes.resize(2 * LEAVES);
        for (UINT32 leaf = 0; leaf < LEAVES; leaf++) {
            std::string ends = prefix(leaf, 0x8080);
            for (UINT32 chain = 0; chain < CHAINS; chain++)
                ends += walked(leaf, chain, 0, LAST_STEP);
            nodes[LEAVES + leaf] = hashOf(prefix(LEAVES + leaf, 0x8282) + hashOf(ends));
        }
        for (UINT32 node = LEAVES - 1; node > 0; node--)
            nodes[node] = hashOf(prefix(node, 0x8383) + nodes[2 * node] + nodes[2 * node + 1]);
    }

    std::string publicKey() const { return number(LMS_TYPE) + number(OTS_TYPE) + identifier + nodes[1]; }

    std::string sign(const std::string & message, const UINT32 leaf) const
    {
        const std::string randomizer(32, 'c');
        std::string digest = hashOf(prefix(leaf, 0x8181) + randomizer + message);
        UINT32 checksum = 0;
        for (size_t i = 0; i < digest.size(); i++)
            checksum += LAST_STEP - (UINT8)digest[i];
        digest += number(checksum).substr(2);
        std::string signature = number(leaf) + number(OTS_TYPE) + randomizer;
        for (UINT32 chain = 0; chain < CHAINS; chain++)
            signature += walked(leaf, chain, 0, (UINT8)digest[chain]);
        signature += number(LMS_TYPE);
        for (UINT32 node = LEAVES + leaf; node > 1; node /= 2)
            signature += nodes[node ^ 1]; // The other one of the pair
        return signature;
    }

private:
    static const UINT32 LMS_TYPE = 5; // SHA-256, height 5
    static const UINT32 OTS_TYPE = 4; // SHA-256, W8
    static const UINT32 LEAVES = 32;
    static const UINT32 CHAINS = 34;
    static const UINT32 LAST_STEP = 255;
    std::string seed;
    std::string identifier;
    std::vector<std::string> nodes; // The root is number 1, the leaves are the last ones

    static std::string number(const UINT32 value)
    {
        std::string bytes(4, '\0');
        for (int i = 0; i < 4; i++)
            bytes[(size_t)i] = (char)(value >> (24 - 8 * i));
        return bytes;
    }

    std::string prefix(const UINT32 of, const UINT32 domain) const
    {
        return identifier + number(of) + number(domain).substr(2);
    }

    static std::string hashOf(const std::string & bytes)
    {
        std::string hash(32, '\0');
        sha256(bytes.data(), (unsigned long)bytes.size(), &hash[0]);
        return hash;
    }

    std::string walked(const UINT32 leaf, const UINT32 chain, const UINT32 from, const UINT32 to) const
    {
        std::string value = hashOf(seed + number(leaf) + number(chain));
        for (UINT32 step = from; step < to; step++)
            value = hashOf(prefix(leaf, chain) + (char)step + value);
        return value;
    }
};

static std::string lmsKey(const LmsSigner & signer, const char id, const char certifyingId, const UINT32 usage)
{
    std::string key(offsetof(AMD_PSP_KEY_HEADER, ExponentBits), '\0');
    const bool isRoot = certifyingId == '\0';
    const UINT32 version = isRoot ? AMD_PSP_KEY_VERSION : AMD_PSP_KEY_VERSION_LMS;
    put(key, 0, version, 4);
    key.replace(offsetof(AMD_PSP_KEY_HEADER, KeyId), 16, 16, id);
    key.replace(offsetof(AMD_PSP_KEY_HEADER, CertifyingKeyId), 16, 16, certifyingId);
    put(key, offsetof(AMD_PSP_KEY_HEADER, Usage), usage, 4);
    return key + signer.publicKey();
}

// The root key of an image, with two root keys for hash-based signatures behind it
static std::string rootWithLmsKeys(const LmsSigner & first, const LmsSigner & second)
{
    return pspKey('R', 'R', 0) + lmsKey(first, 'L', '\0', 0) + lmsKey(second, 'M', '\0', 0);
}

TEST_CASE("An LMS key is verified with the root key for such signatures that follows the RSA one")
{
    const LmsSigner first('1');
    const LmsSigner second('2');
    const LmsSigner own('3');
    const std::string key = lmsKey(own, 'B', 'M', AMD_PSP_KEY_USAGE_SECURE_BOOT);
    const std::string unknown = lmsKey(own, 'B', 'N', AMD_PSP_KEY_USAGE_SECURE_BOOT);
    std::vector<std::string> files;
    files.push_back(rootWithLmsKeys(first, second));
    files.push_back(key + second.sign(key, 7));
    files.push_back(key + first.sign(key, 7)); // Another key than the one it names
    files.push_back(unknown + second.sign(unknown, 0));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(amdImageWithFiles(files))) == U_SUCCESS);

    const std::string start = "\nKey ID: 42424242424242424242424242424242\nKey usage: 8h (platform secure boot)\n"
                              "Key type: LMS with SHA-256, height 5\nCertified by: ";
    const std::string signer = "4D4D4D4D4D4D4D4D4D4D4D4D4D4D4D4D\nSignature: ";
    const std::string own_ = " 0h+70h own 70h+50Ch\n";
    CHECK(infoAndRecords(model, 0x25000) == start + signer + "valid\nSHA-256 signature valid" + own_);
    CHECK(infoAndRecords(model, 0x26000) == start + signer + "invalid\nSHA-256 signature invalid" + own_);
    CHECK(infoAndRecords(model, 0x27000)
          == start
              + "4E4E4E4E4E4E4E4E4E4E4E4E4E4E4E4E\nSignature: not verified, its key isn't in the image\n"
              + "SHA-256 signature not verified 0h+57Ch\n");
    CHECK(messageCount(parser, "Signature of the PSP key is invalid") == 1);
    const std::string security = str(parser.getSecurityInfo());
    CHECK(security.find("Key 4C4C4C4C4C4C4C4C4C4C4C4C4C4C4C4C, LMS with SHA-256, height 5, usage 0h\n"
                        "Key 4D4D4D4D4D4D4D4D4D4D4D4D4D4D4D4D, LMS with SHA-256, height 5, usage 0h\n")
          != std::string::npos);
    CHECK(security.find("Certified by: 4D4D4D4D4D4D4D4D4D4D4D4D4D4D4D4D\nLMS public key:\n0000000500000004")
          != std::string::npos);
}

TEST_CASE("Checking many LMS signatures ends where the image has no more hashing to give")
{
    const LmsSigner root('1');
    const std::string key = lmsKey(LmsSigner('3'), 'B', 'L', AMD_PSP_KEY_USAGE_SECURE_BOOT);
    std::vector<std::string> files(20, key + root.sign(key, 7));
    files[0] = rootWithLmsKeys(root, root);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(amdImageWithFiles(files))) == U_SUCCESS);
    int counts[] = { 0, 0 };
    const char* const results[] = { "Signature: valid\n", "Signature: not verified, there is too much to hash\n" };
    for (UINT32 i = 1; i < files.size(); i++) {
        for (int j = 0; j < 2; j++)
            counts[j] += (int)(infoAndRecords(model, 0x24000 + i * 0x1000).find(results[j]) != std::string::npos);
    }
    CHECK(counts[0] > 0);
    CHECK(counts[1] > 0);
    CHECK(counts[0] + counts[1] == 19);
}

TEST_CASE("Data that only starts like an LMS key isn't called one")
{
    const std::string key = lmsKey(LmsSigner('3'), 'B', 'M', AMD_PSP_KEY_USAGE_SECURE_BOOT);
    const size_t lmsType = offsetof(AMD_PSP_KEY_HEADER, ExponentBits) + 3;
    const size_t oneTimeType = offsetof(AMD_PSP_KEY_HEADER, ModulusBits) + 3;
    CHECK(isPspKey(toBytes(key)));
    CHECK_FALSE(isPspKey(toBytes(key.substr(0, key.size() - 1))));
    const std::pair<size_t, char> changes[] = { std::make_pair(lmsType, '\4'), std::make_pair(lmsType, '\12'),
                                                std::make_pair(oneTimeType, '\0'),
                                                std::make_pair(oneTimeType, '\5'), std::make_pair(0, '\2') };
    for (size_t i = 0; i < sizeof(changes) / sizeof(changes[0]); i++) {
        CAPTURE(i);
        std::string changed = key;
        changed[changes[i].first] = changes[i].second;
        CHECK_FALSE(isPspKey(toBytes(changed)));
    }
}

TEST_CASE("The signatures of PSP files are verified over the bytes they were made of")
{
    const std::string plain = plainFile();
    const std::string signature = bytesOfHex(plainSignature);
    const std::string unpacked(0x80, 'u');
    const std::string stream = zlibStream(unpacked);
    std::string packed = fileHeader(0x80, (UINT32)stream.size(), true) + stream;
    packed.resize(0x190, '\0');
    const std::string signedStream = zlibStream(plain + littleEndianSignature(plainSignature));
    std::string oldFile = fileHeader((UINT32)signedStream.size(), 0, true) + signedStream;
    put(oldFile, offsetof(AMD_PSP_FILE_HEADER, SizeInFlash), oldFile.size(), 4);
    const std::string packedFirst = fileHeader((UINT32)stream.size(), (UINT32)stream.size(), true) + stream;
    std::string encrypted = plain + bytesOfHex(encryptedSignature);
    put(encrypted, offsetof(AMD_PSP_FILE_HEADER, Encrypted), AMD_PSP_FILE_ENCRYPTED, 4);
    std::string changed = plain + signature;
    changed[0x100] ^= 1;
    std::string damaged = oldFile;
    damaged[0x200] ^= 1;
    std::string damagedUnpacked = packed + bytesOfHex(unpackedSignature);
    damagedUnpacked[0x100] ^= 1;
    const struct {
        std::string description;
        std::string file;
        const char* expected;
    } cases[] = {
        { "behind the data", plain + signature, "valid\nSHA-256 signature valid 0h+140h own 140h+100h\n" },
        { "at the end of the file", plain + std::string(0xC0, 'x') + signature,
          "valid\nSHA-256 signature valid 0h+140h own 200h+100h\n" },
        { "lowest byte first", plain + littleEndianSignature(plainSignature),
          "valid\nSHA-256 signature valid 0h+140h own 140h+100h\n" },
        { "of the unpacked data", packed + bytesOfHex(unpackedSignature),
          "valid\nSHA-256 signature valid 0h+190h own 190h+100h\n" },
        { "of the unpacked data, at the end of the file",
          packed + std::string(0x70, '\0') + bytesOfHex(unpackedSignature),
          "valid\nSHA-256 signature valid 0h+190h own 200h+100h\n" },
        { "of the packed data", packed + bytesOfHex(storedSignature),
          "valid\nSHA-256 signature valid 0h+190h own 190h+100h\n" },
        { "of data packed before it was signed", packedFirst + bytesOfHex(packedFirstSignature),
          "valid\nSHA-256 signature valid 0h+18Bh own 18Bh+100h\n" },
        { "in the packed data", oldFile, "valid\nSHA-256 signature valid 0h+34Bh\n" },
        { "of encrypted data", encrypted, "valid\nSHA-256 signature valid 0h+140h own 140h+100h\n" },
        { "of other data", changed, "invalid\nSHA-256 signature invalid 0h+140h own 140h+100h\n" },
        { "cut off", (plain + signature).substr(0, 0x200),
          "not verified, the end of the file is missing\nSHA-256 signature not verified 0h+200h\n" },
        { "damaged", damaged,
          "not verified, the file can't be unpacked\nSHA-256 signature not verified 0h+34Bh\n" },
        { "of unpacked data, damaged", damagedUnpacked,
          "not verified, the file can't be unpacked\nSHA-256 signature not verified 0h+290h\n" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(cases[i].description);
        std::vector<std::string> files(1, signingKey());
        files.push_back(cases[i].file);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(amdImageWithFiles(files))) == U_SUCCESS);
        const std::string expected = cases[i].expected;
        CHECK(infoAndRecords(model, 0x25000)
              == "\nSigning key ID: 53535353535353535353535353535353\nSignature: " + expected);
        const int invalidMessages = cases[i].description == "of other data" ? 1 : 0;
        CHECK(messageCount(parser, "Signature of the PSP file is invalid") == invalidMessages);
        const int damageMessages = cases[i].description.find("damaged") != std::string::npos ? 1 : 0;
        CHECK(messageCount(parser, "Signed PSP file can't be unpacked") == damageMessages);
    }
}

TEST_CASE("What a damaged PSP file unpacks to counts for the limit of hashed data")
{
    const size_t unpackedSize = 0x800;
    const std::string stream = zlibStream(std::string(unpackedSize, 'u'));
    // Damage of the header leaves nothing to unpack, and that of the checksum at the end is found behind all data
    const size_t damaged[] = { 0, stream.size() - 1 };
    UINT64 left[] = { 0, 0 };
    for (size_t i = 0; i < sizeof(damaged) / sizeof(damaged[0]); i++) {
        CAPTURE(i);
        std::string packed = fileHeader(unpackedSize, (UINT32)stream.size(), true) + stream;
        packed[AMD_PSP_FILE_HEADER_SIZE + damaged[i]] ^= 1;
        packed.resize((packed.size() + 15) / 16 * 16, '\0');
        packed += bytesOfHex(unpackedSignature);
        put(packed, offsetof(AMD_PSP_FILE_HEADER, SizeInFlash), packed.size(), 4);
        std::vector<std::string> files(1, signingKey());
        files.push_back(packed);
        const UByteArray image = toBytes(amdImageWithFiles(files));
        TreeModel model;
        ParserContext context(&model);
        context.reset(image);
        UModelIndex root;
        REQUIRE(parseImage(context, image, 0, UModelIndex(), root) == U_SUCCESS);
        verifyPspSignatures(context);
        left[i] = context.hashingBudget;
        CHECK(infoAndRecords(model, 0x25000).find("Signature: not verified, the file can't be unpacked")
              != std::string::npos);
    }
    CHECK(left[0] - left[1] == unpackedSize);
}

TEST_CASE("The size of a signature tells its hash, also when the key that made it isn't in the image")
{
    std::string file = plainFile() + std::string(AMD_PSP_SIGNATURE_SIZE_RSA4096, 's');
    file.replace(offsetof(AMD_PSP_FILE_HEADER, KeyId), 16, 16, 'X');
    put(file, offsetof(AMD_PSP_FILE_HEADER, SignatureType), AMD_PSP_SIGNATURE_TYPE_RSA4096, 4);
    put(file, offsetof(AMD_PSP_FILE_HEADER, SizeInFlash), file.size(), 4);
    std::vector<std::string> files;
    files.push_back(pspKey('T', 'U', 2) + std::string(AMD_PSP_SIGNATURE_SIZE_RSA4096, 's'));
    files.push_back(file);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(amdImageWithFiles(files))) == U_SUCCESS);
    const std::string reason = "\nSignature: not verified, its key isn't in the image\n";
    const std::string key = infoAndRecords(model, 0x24000);
    CHECK(key.find(reason + "SHA-384 signature not verified 0h+440h\n") != std::string::npos);
    const std::string signedFile = infoAndRecords(model, 0x25000);
    CHECK(signedFile.find(reason + "SHA-384 signature not verified 0h+340h\n") != std::string::npos);
}

TEST_CASE("A PSP file that isn't signed, is encrypted or has an unknown key isn't called invalid")
{
    const std::string signature = bytesOfHex(plainSignature);
    for (int i = 0; i < 7; i++) {
        CAPTURE(i);
        std::string file = plainFile() + signature;
        // Neither the usual signature in the header nor the flag
        if (i == 6) {
            file.replace(offsetof(AMD_PSP_FILE_HEADER, Signature), 4, "ABCD");
            put(file, offsetof(AMD_PSP_FILE_HEADER, Signed), 0, 4);
        }
        // Not the number that means encrypted, so the signature is verified, and it covers this field
        if (i == 5)
            put(file, offsetof(AMD_PSP_FILE_HEADER, Encrypted), 0x21F00, 4);
        if (i == 0)
            put(file, offsetof(AMD_PSP_FILE_HEADER, Signed), 0, 4);
        if (i == 1)
            put(file, offsetof(AMD_PSP_FILE_HEADER, Encrypted), 1, 4);
        if (i >= 2 && i < 5)
            file.replace(offsetof(AMD_PSP_FILE_HEADER, KeyId), 16, 16, 'X');
        if (i == 3 || i == 4)
            file.replace(offsetof(AMD_PSP_FILE_HEADER, Signature), 4, "ABCD");
        // Without the usual signature in the header, only a key of the image proves that the file is signed
        if (i == 4)
            file.replace(offsetof(AMD_PSP_FILE_HEADER, KeyId), 16, 16, 'S');
        std::vector<std::string> files(1, signingKey());
        files.push_back(file);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(amdImageWithFiles(files))) == U_SUCCESS);
        const std::string whole = "SHA-256 signature not verified 0h+240h\n";
        const std::string expected[] = {
            "\nSignature: not set\n",
            "\nSigning key ID: 53535353535353535353535353535353\nSignature: not verified, the file is encrypted\n"
                + whole,
            "\nSigning key ID: 58585858585858585858585858585858\n"
            "Signature: not verified, its key isn't in the image\n"
                + whole,
            "\n",
            "\nSigning key ID: 53535353535353535353535353535353\nSignature: invalid\n"
            "SHA-256 signature invalid 0h+140h own 140h+100h\n",
            "\nSigning key ID: 53535353535353535353535353535353\nSignature: invalid\n"
            "SHA-256 signature invalid 0h+140h own 140h+100h\n",
            "\n",
        };
        CHECK(infoAndRecords(model, 0x25000) == expected[i]);
        const bool invalid = i == 4 || i == 5;
        const int invalidMessages = invalid ? 1 : 0;
        CHECK(messageCount(parser, "Signature of the PSP file is invalid") == invalidMessages);
    }
}

static std::string storedKey(const char id, const std::string & modulus, const UINT32 bits)
{
    std::string key(sizeof(AMD_PSP_STORED_KEY_HEADER), '\0');
    put(key, offsetof(AMD_PSP_STORED_KEY_HEADER, Size), key.size() + modulus.size(), 4);
    put(key, offsetof(AMD_PSP_STORED_KEY_HEADER, Usage), 2, 4);
    put(key, offsetof(AMD_PSP_STORED_KEY_HEADER, Exponent), 65537, 4);
    key.replace(offsetof(AMD_PSP_STORED_KEY_HEADER, KeyId), 16, 16, id);
    put(key, offsetof(AMD_PSP_STORED_KEY_HEADER, KeyBits), bits, 4);
    return key + modulus;
}

// A file that is a store of these keys, the last of which can be left out of the size of the store
static std::string keyStoreFile(const std::vector<std::string> & keys, const bool withLast)
{
    std::string store(sizeof(AMD_PSP_KEY_STORE_HEADER), '\0');
    for (size_t i = 0; i < keys.size(); i++)
        store += keys[i];
    size_t size = store.size();
    if (!withLast)
        size -= keys.back().size();
    put(store, offsetof(AMD_PSP_KEY_STORE_HEADER, Size), size, 4);
    put(store, offsetof(AMD_PSP_KEY_STORE_HEADER, Signature), AMD_PSP_KEY_STORE_SIGNATURE, 4);
    std::string header = fileHeader((UINT32)store.size(), 0, false);
    header.replace(offsetof(AMD_PSP_FILE_HEADER, KeyId), 16, 16, 'R');
    put(header, offsetof(AMD_PSP_FILE_HEADER, SizeInFlash), header.size() + store.size(), 4);
    return header + store;
}

TEST_CASE("PSP files are verified with keys from a store and with keys inside of other files")
{
    const std::string modulus = bytesOfHex(manifestKeyModulus);
    const std::string key(modulus.rbegin(), modulus.rend());
    const std::string signer = storedKey('S', key, 2048);
    const std::vector<std::string> otherKey(1, storedKey('Q', key, 2048));
    // A key that didn't make the signature can have the same ID, and is in the store more than once
    std::vector<std::string> sameId = otherKey;
    sameId.insert(sameId.end(), 5, storedKey('S', std::string(key.size(), '\xC3'), 2048));
    sameId.push_back(signer);
    std::vector<std::string> two = otherKey;
    two.push_back(signer);
    std::vector<std::string> wrongSize = otherKey;
    wrongSize.push_back(storedKey('S', key, 4096));
    const struct {
        std::string description;
        std::string holder;
        bool isStore;
        bool isFound;
    } cases[] = {
        { "a store", keyStoreFile(sameId, true), true, true },
        { "another file", std::string(0x205, 'c') + signingKey() + "code", false, true },
        { "a store that ends in front of the key", keyStoreFile(two, false), true, false },
        { "a store with a key of another size", keyStoreFile(wrongSize, true), true, false },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(cases[i].description);
        std::vector<std::string> files(1, cases[i].holder);
        files.push_back(plainFile() + bytesOfHex(plainSignature));
        // A file without the usual signature in its header gets a result once its key is found
        files.push_back(files.back());
        files.back().replace(offsetof(AMD_PSP_FILE_HEADER, Signature), 4, "ABCD");
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(amdImageWithFiles(files))) == U_SUCCESS);
        std::string expected = "Signature: not verified, its key isn't in the image\n"
                               "SHA-256 signature not verified 0h+240h\n";
        if (cases[i].isFound) {
            expected = "Signature: valid\n";
            // The store is signed, by a key that isn't in the image
            if (!cases[i].isStore)
                expected += "Source of its key: an item without a signature\n";
            expected += "SHA-256 signature valid 0h+140h own 140h+100h\n";
        }
        CHECK(infoAndRecords(model, 0x25000) == "\nSigning key ID: 53535353535353535353535353535353\n" + expected);
        CHECK((infoAndRecords(model, 0x26000).find("Signature: invalid") != std::string::npos)
              == cases[i].isFound);
        const std::string security = str(parser.getSecurityInfo());
        CHECK((security.find("Key 51515151515151515151515151515151, 2048 bits, usage 2h\n") != std::string::npos)
              == cases[i].isStore);
    }
}

TEST_CASE("The signature of a PSP file says when its key comes from an unsigned or changed item")
{
    const std::string notSigned = "Source of its key: an item without a signature\n";
    std::string changedKey = signingKey();
    changedKey[offsetof(AMD_PSP_KEY_HEADER, Usage)] ^= 1;
    const std::string rootKey = pspKey('R', 'R', 0);
    std::string unsignedFile = fileHeader((UINT32)signingKey().size(), 0, false) + signingKey();
    put(unsignedFile, offsetof(AMD_PSP_FILE_HEADER, Signed), 0, 4);
    put(unsignedFile, offsetof(AMD_PSP_FILE_HEADER, SizeInFlash), unsignedFile.size(), 4);
    const struct {
        std::string description;
        std::vector<std::string> holders;
        std::string line;
    } cases[] = {
        { "a key with the signature of a root key", { rootKey, signingKey() }, "" },
        // Only the processor can verify it, like a root key
        { "a key whose certifier is missing", { signingKey() }, "" },
        { "a key whose signature is invalid",
          { rootKey, changedKey },
          "Source of its key: an item whose signature is invalid\n" },
        { "a file without a signature", { rootKey, std::string(0x205, 'c') + signingKey() }, notSigned },
        { "a file whose header says that it isn't signed", { rootKey, unsignedFile }, notSigned },
        { "one whose certifier is missing and one that is invalid",
          { rootKey, pspKey('S', 'U', 2), changedKey },
          "" },
        { "one without a signature and one that is invalid",
          { rootKey, std::string(0x205, 'c') + signingKey(), changedKey },
          notSigned },
        { "one that is verified and one without a signature",
          { rootKey, std::string(0x205, 'c') + signingKey(), signingKey() },
          "" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(cases[i].description);
        std::vector<std::string> files = cases[i].holders;
        files.push_back(plainFile() + bytesOfHex(plainSignature));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(amdImageWithFiles(files))) == U_SUCCESS);
        const UINT32 place = 0x24000 + (UINT32)cases[i].holders.size() * 0x1000;
        CHECK(infoAndRecords(model, place)
              == "\nSigning key ID: 53535353535353535353535353535353\nSignature: valid\n"
                  + cases[i].line
                  + "SHA-256 signature valid 0h+140h own 140h+100h\n");
    }
}

TEST_CASE("The signature of a PSP file says how much of the unpacked data it leaves out")
{
    // As long as the stream of the signed data alone, whose size is in the signed header
    const size_t signedStreamSize = zlibStream(std::string(0x80, 'u')).size();
    std::string stream = zlibStream(std::string(0x80, 'u') + std::string(0x20, 'v'), Z_BEST_COMPRESSION);
    REQUIRE(stream.size() <= signedStreamSize);
    stream.resize(signedStreamSize, '\0');
    std::string file = fileHeader(0x80, (UINT32)stream.size(), true) + stream;
    file.resize(0x190, '\0');
    file += bytesOfHex(unpackedSignature);
    std::string changed = file;
    changed[file.size() - 1] ^= 1;

    const std::string inner = plainFile() + littleEndianSignature(plainSignature) + std::string(0x30, 'v');
    const std::string innerStream = zlibStream(inner);
    std::string oldFile = fileHeader((UINT32)innerStream.size(), 0, true) + innerStream;
    put(oldFile, offsetof(AMD_PSP_FILE_HEADER, SizeInFlash), oldFile.size(), 4);
    const std::string oldRange = str(usprintf("0h+%Xh\n", (UINT32)oldFile.size()));
    const struct {
        std::string file;
        std::string expected;
    } cases[] = {
        { file,
          "valid\nNot signed: the last 20h (32) unpacked bytes\n"
          "SHA-256 signature valid 0h+190h own 190h+100h\n" },
        { changed, "invalid\nSHA-256 signature invalid 0h+190h own 190h+100h\n" },
        { oldFile, "valid\nNot signed: the last 30h (48) unpacked bytes\nSHA-256 signature valid " + oldRange },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        TreeModel model;
        FfsParser parser(&model);
        const std::vector<std::string> files = { pspKey('S', 'S', 2), cases[i].file };
        REQUIRE(parser.parse(toBytes(amdImageWithFiles(files))) == U_SUCCESS);
        CHECK(infoAndRecords(model, 0x25000)
              == "\nSigning key ID: 53535353535353535353535353535353\nSignature: " + cases[i].expected);
    }
}

TEST_CASE("Data that only starts like a PSP key isn't called one")
{
    const std::string key = signingKey();
    std::string otherSize = key;
    put(otherSize, offsetof(AMD_PSP_KEY_HEADER, ExponentBits), 4096, 4);
    std::string otherExponent = key;
    put(otherExponent, sizeof(AMD_PSP_KEY_HEADER), 3, 4);
    const std::string files[] = { otherSize, otherExponent, key.substr(0, 0x23F) };
    for (size_t i = 0; i < sizeof(files) / sizeof(files[0]); i++) {
        CAPTURE(i);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(amdImageWithFiles(std::vector<std::string>(1, files[i])))) == U_SUCCESS);
        CHECK(infoAndRecords(model, 0x24000) == "\n");
    }
}

TEST_CASE("The parts of a PSP file have signatures of their own, and the whole file has none")
{
    std::string table(0x10, '\0');
    put(table, 4, 0x210, 4);
    put(table, 8, 1, 4);
    put(table, 12, 0x510, 4);
    const std::string file = pspFileWithHeader(table, true, true)
        + pspFileWithHeader(std::string(0x100, '\xA1'), true, true)
        + pspFileWithHeader(std::string(0x100, '\xA2'), true, true);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(amdImageWithPspFile(file, (UINT32)file.size()))) == U_SUCCESS);
    const UModelIndex item = firstItem(model, Types::PspFile);
    REQUIRE(model.rowCount(item) == 3);
    CHECK(str(model.info(item)).find("Signature: ") == std::string::npos);
    CHECK(ownProtections(model, item).empty());
    for (int i = 0; i < 3; i++) {
        CAPTURE(i);
        const UModelIndex part = model.index(i, 0, item);
        CHECK(str(model.info(part)).find("Signature: not verified, its key isn't in the image")
              != std::string::npos);
    }
}

static const UINT16 RESET_IMAGE = 1;
static const UINT16 COMPRESSED = 8;

static std::string biosEntry(const UINT8 type, const UINT16 flags, const UINT32 size, const UINT64 address)
{
    std::string entry(sizeof(AMD_BIOS_DIRECTORY_ENTRY), '\0');
    entry[0] = (char)type;
    put(entry, offsetof(AMD_BIOS_DIRECTORY_ENTRY, Flags), flags, 2);
    put(entry, offsetof(AMD_BIOS_DIRECTORY_ENTRY, Size), size, 4);
    put(entry, 8, address, 8);
    put(entry, offsetof(AMD_BIOS_DIRECTORY_ENTRY, Destination), 0x9000000, 8);
    return entry;
}

// The level 2 BIOS directory of the image below lists the key at 26000h, the signature at 27000h, a BIOS at 2F000h
// that doesn't start the processor, and the signed BIOS at 28000h
static const UINT32 SECOND_TABLE = 0x25000;
static const UINT32 SIGNATURE_ENTRY = SECOND_TABLE + 0x10 + 1 * sizeof(AMD_BIOS_DIRECTORY_ENTRY);
static const UINT32 BIOS_ENTRY = SECOND_TABLE + 0x10 + 3 * sizeof(AMD_BIOS_DIRECTORY_ENTRY);

// An AMD image with a level 1 BIOS directory at 22000h that leads to the level 2 one
static std::string amdImageWithSignedBios(const std::string & bios, const UINT32 size, const UINT16 flags,
                                          const std::string & signature,
                                          const std::string & key = pspKey('B', 'B',
                                                                           AMD_PSP_KEY_USAGE_SECURE_BOOT))
{
    const UINT32 imageAddress = 0xFFFC0000;
    std::vector<std::string> entries;
    entries.push_back(biosEntry(AMD_BIOS_RTM_PUBKEY, 0, (UINT32)key.size(), imageAddress + 0x26000));
    entries.push_back(biosEntry(AMD_BIOS_SIG, 0, (UINT32)signature.size(), imageAddress + 0x27000));
    entries.push_back(biosEntry(AMD_BIOS_BIN, 0, 0x100, imageAddress + 0x2F000));
    entries.push_back(biosEntry(AMD_BIOS_BIN, flags, size, imageAddress + 0x28000));
    const std::string second = amdDirectory(AMD_BHDL2_HEADER_SIGNATURE, entries);
    std::string image(0x40000, '\xFF');
    image.replace(SECOND_TABLE, second.size(), second);
    image.replace(0x26000, key.size(), key);
    image.replace(0x27000, signature.size(), signature);
    image.replace(0x28000, bios.size(), bios);
    placeAmdDirectories(
        image, std::vector<std::string>(1, biosEntry(AMD_BIOS_L2_PTR, 0, 0x400, imageAddress + SECOND_TABLE)), 0);
    return image;
}

// The BIOS is behind its signature, the tables are in front of it
static std::string rangesOfSignedBios(const std::string & result, const UINT32 biosSize)
{
    const std::string range = "SHA-256 signature " + result;
    return str(usprintf("%s\n%s 1000h+%Xh\n", result.c_str(), range.c_str(), biosSize))
        + range
        + " FFFFB000h+28h\n"
        + range
        + " FFFFE000h+70h\n";
}

// The processor starts at the last 16 bytes, so a jump has to be there
static std::string biosOfSize(const size_t size)
{
    return std::string(size - 16, 'b') + "\x90\x90\xE9" + std::string(13, 'j');
}

static std::string packedBios(const std::string & bios)
{
    const std::string stream = zlibStream(bios, Z_BEST_COMPRESSION);
    std::string packed(sizeof(AMD_COMPRESSED_BIOS_HEADER), '\0');
    put(packed, offsetof(AMD_COMPRESSED_BIOS_HEADER, CompressedSize), stream.size(), 4);
    return packed + stream;
}

TEST_CASE("The signature of the BIOS covers the unpacked BIOS and the tables of both directories")
{
    const std::string bios = biosOfSize(0x1000);
    const std::string packed = packedBios(bios);
    std::string broken = packed;
    broken.replace(0x100, 4, "zzzz");
    const std::string signer = "\nSigning key ID: 42424242424242424242424242424242\nSignature: ";
    const struct {
        std::string description;
        std::string bios;
        UINT16 flags;
        std::string signature;
        std::string expected;
        int invalid;
    } cases[] = {
        { "plain", bios, RESET_IMAGE, littleEndianSignature(plainBiosSignature),
          signer + rangesOfSignedBios("valid", 0x1000), 0 },
        { "packed", packed, RESET_IMAGE | COMPRESSED, littleEndianSignature(packedBiosSignature),
          signer + rangesOfSignedBios("valid", (UINT32)packed.size()), 0 },
        { "of another BIOS", bios, RESET_IMAGE, littleEndianSignature(packedBiosSignature),
          signer + rangesOfSignedBios("invalid", 0x1000), 1 },
        { "not set", bios, RESET_IMAGE, std::string(0x100, '\xFF'), "\nSignature: not set\n", 0 },
        { "zeros", bios, RESET_IMAGE, std::string(0x100, '\0'), "\nSignature: not set\n", 0 },
        { "not unpacked", broken, RESET_IMAGE | COMPRESSED, littleEndianSignature(packedBiosSignature),
          signer + "not verified, the BIOS can't be unpacked\n", 0 },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(cases[i].description);
        TreeModel model;
        FfsParser parser(&model);
        const std::string image =
            amdImageWithSignedBios(cases[i].bios, (UINT32)bios.size(), cases[i].flags, cases[i].signature);
        REQUIRE(parser.parse(toBytes(image)) == U_SUCCESS);
        CHECK(infoAndRecords(model, 0x27000) == cases[i].expected);
        CHECK(messageCount(parser, "Signature of the BIOS is invalid") == cases[i].invalid);
    }
}

TEST_CASE("The signature of the BIOS can be an LMS signature with its bytes in reverse order")
{
    const LmsSigner signer('3');
    const std::string bios = biosOfSize(0x1000);
    const std::string key = lmsKey(signer, 'B', 'M', AMD_PSP_KEY_USAGE_SECURE_BOOT);
    const std::string empty(signer.sign(std::string(), 0).size(), '\xFF');
    const std::string unsignedImage = amdImageWithSignedBios(bios, 0x1000, RESET_IMAGE, empty, key);
    const std::string signature =
        signer.sign(bios + unsignedImage.substr(0x22000, 0x28) + unsignedImage.substr(SECOND_TABLE, 0x70), 31);
    std::string changed = bios;
    changed[0x123] = 'x';
    const std::string start = "\nSigning key ID: 42424242424242424242424242424242\nSignature: ";
    const struct {
        std::string bios;
        std::string signature;
        std::string expected;
        int invalid;
    } cases[] = {
        { bios, std::string(signature.rbegin(), signature.rend()), start + rangesOfSignedBios("valid", 0x1000),
          0 },
        { bios, signature, start + rangesOfSignedBios("valid", 0x1000), 0 },
        { changed, std::string(signature.rbegin(), signature.rend()),
          start + rangesOfSignedBios("invalid", 0x1000), 1 },
        { bios, empty, "\nSignature: not set\n", 0 },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        TreeModel model;
        FfsParser parser(&model);
        const std::string image =
            amdImageWithSignedBios(cases[i].bios, 0x1000, RESET_IMAGE, cases[i].signature, key);
        REQUIRE(parser.parse(toBytes(image)) == U_SUCCESS);
        CHECK(infoAndRecords(model, 0x27000) == cases[i].expected);
        CHECK(messageCount(parser, "Signature of the BIOS is invalid") == cases[i].invalid);
    }
}

TEST_CASE("A change in a compressed BIOS that is signed breaks its signature, which is a question")
{
    const std::string bios = biosOfSize(0x1000);
    const Parsed before(amdImageWithSignedBios(packedBios(bios), (UINT32)bios.size(), RESET_IMAGE | COMPRESSED,
                                               littleEndianSignature(packedBiosSignature)));
    const UModelIndex binary = before.model.findByBase(0x28000);
    REQUIRE(before.model.type(binary) == Types::PspFile);
    const UModelIndex data = before.model.index(0, 0, binary);
    REQUIRE(before.model.full(data) == toBytes(bios));
    std::string other = bios;
    other.replace(0x100, 0x100, noiseOf(0x100, 7));
    const ImageChange change = { ChangeKinds::Replace, data, toBytes(other), UString() };
    const BuildOutcome outcome = tryChanges(before.image(), std::vector<ImageChange>(1, change));
    CHECK(outcome.refusals.empty());
    REQUIRE(outcome.questions.size() == 1);
    CHECK(outcome.questions[0].risk == RiskKinds::BrokenHash);
    REQUIRE(outcome.questions[0].items.size() == 1);
    CHECK(outcome.questions[0].items[0].index == before.model.findByBase(0x27000));

    const Parsed after(textOf(outcome.image));
    CHECK(after.model.uncompressedData(after.model.findByBase(0x28000)) == toBytes(other));
}

TEST_CASE("A BIOS signature without a BIOS that is all there isn't called invalid")
{
    const std::string signature = littleEndianSignature(plainBiosSignature);
    const std::string signer = "\nSigning key ID: 42424242424242424242424242424242\nSignature: not verified, ";
    const UINT32 size = offsetof(AMD_BIOS_DIRECTORY_ENTRY, Size);
    const UINT32 address = offsetof(AMD_BIOS_DIRECTORY_ENTRY, AddressMode);
    std::string images[4];
    for (int i = 0; i < 3; i++)
        images[i] = amdImageWithSignedBios(biosOfSize(0x1000), 0x1000, RESET_IMAGE, signature);
    images[0][BIOS_ENTRY] = (char)AMD_BIOS_APOB_NV;
    // Behind the image. Only entries of a directory that leaves the address mode to them can name such a place
    put(images[1], SECOND_TABLE + offsetof(AMD_PSPBIOS_COMMON_HEADER, AdditionalInfo),
        (UINT64)AMD_ADDR_REL_TABLE << 29, 4);
    put(images[1], BIOS_ENTRY + address, ((UINT64)AMD_ADDR_REL_BIOS << 62) | 0x50000, 8);
    put(images[2], BIOS_ENTRY + size, 0x20000, 4); // Past its end
    // The limit is 16 times the size of the image
    const UINT32 large = 17 * 0x40000;
    images[3] = amdImageWithSignedBios(packedBios(biosOfSize(large)), large, RESET_IMAGE | COMPRESSED, signature);
    const std::string expected[] = { "\n", "\n", signer + "the end of the BIOS is missing\n",
                                     signer + "there is too much to hash\n" };
    for (int i = 0; i < 4; i++) {
        CAPTURE(i);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(images[i])) == U_SUCCESS);
        CHECK(infoAndRecords(model, 0x27000) == expected[i]);
        CHECK(messageCount(parser, "Signature of the BIOS is invalid") == 0);
    }
}

// The level 1 table has an entry more than the signed one, so the signature is invalid for both
TEST_CASE("A BIOS signature that two copies of a directory name is told once, and covers both")
{
    const std::string signature = littleEndianSignature(plainBiosSignature);
    std::string image = amdImageWithSignedBios(biosOfSize(0x1000), 0x1000, RESET_IMAGE, signature);
    image.replace(0x2E000, 0x70, image.substr(SECOND_TABLE, 0x70));
    std::vector<std::string> entries;
    entries.push_back(biosEntry(AMD_BIOS_L2_PTR, 0, 0x400, 0xFFFC0000 + SECOND_TABLE));
    entries.push_back(biosEntry(AMD_BIOS_L2_PTR, 0, 0x400, 0xFFFC0000 + 0x2E000));
    placeAmdDirectories(image, entries, 0);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(image)) == U_SUCCESS);
    const std::string range = "SHA-256 signature invalid ";
    const std::string both = range + "1000h+1000h\n" + range + "FFFFB000h+40h\n";
    CHECK(infoAndRecords(model, 0x27000)
          == "\nSigning key ID: 42424242424242424242424242424242\nSignature: invalid\n"
              + both
              + range
              + "FFFFE000h+70h\n"
              + both
              + range
              + "7000h+70h\n");
    CHECK(messageCount(parser, "Signature of the BIOS is invalid") == 1);
}

TEST_CASE("A BIOS signature behind too many others isn't verified, and its info says so")
{
    static const UINT32 tables = 0x30000;
    static const UINT32 tableSize = 0x80;
    static const UINT32 lastSignature = 0x27800;
    const std::string signature = littleEndianSignature(plainBiosSignature);
    for (UINT32 count = 64; count <= 65; count++) {
        CAPTURE(count);
        std::string image = amdImageWithSignedBios(biosOfSize(0x1000), 0x1000, RESET_IMAGE, signature);
        image.replace(lastSignature, signature.size(), signature);
        std::vector<std::string> entries;
        for (UINT32 i = 0; i < count; i++) {
            const UINT32 place = tables + i * tableSize;
            image.replace(place, 0x70, image.substr(SECOND_TABLE, 0x70));
            entries.push_back(biosEntry(AMD_BIOS_L2_PTR, 0, 0x400, 0xFFFC0000 + place));
        }
        const UINT32 lastTable = tables + (count - 1) * tableSize;
        put(image, lastTable + SIGNATURE_ENTRY - SECOND_TABLE + offsetof(AMD_BIOS_DIRECTORY_ENTRY, Address),
            0xFFFC0000 + lastSignature, 8);
        placeAmdDirectories(image, entries, 0);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(image)) == U_SUCCESS);
        const UModelIndex last = model.findByBase(lastSignature);
        REQUIRE(model.base(last) == lastSignature);
        const std::string info = str(model.info(last));
        const bool isLeftOut = count == 65;
        CHECK((info.find("\nSignature: invalid") == std::string::npos) == isLeftOut);
        CHECK((info.find("\nSignature: not verified\n  the image has too many signed BIOS binaries")
               != std::string::npos)
              == isLeftOut);
        CHECK(hasUnplacedHash(model, last, IntegrityMechanisms::PspBiosSignature) == isLeftOut);
        CHECK(str(model.info(model.findByBase(0x27000))).find("too many") == std::string::npos);
    }
}

TEST_CASE("A BIOS signature that an entry places inside of the BIOS isn't shown at the BIOS")
{
    std::string image = amdImageWithSignedBios(biosOfSize(0x1000), 0x1000, RESET_IMAGE, std::string());
    put(image, SIGNATURE_ENTRY + offsetof(AMD_BIOS_DIRECTORY_ENTRY, AddressMode), 0xFFFC0000 + 0x28800, 8);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(image)) == U_SUCCESS);
    UModelIndex item = model.findByBase(0x28800);
    CHECK(model.base(item) == 0x28000);
    for (; item.isValid(); item = item.parent())
        CHECK(str(model.info(item)).find("Signature: ") == std::string::npos);
    CHECK(messageCount(parser, "Signature of the BIOS is invalid") == 0);
}

TEST_CASE("A file of an unknown type in a BIOS directory is named when it is a key")
{
    const std::string key = signingKey();
    const UINT32 size = (UINT32)key.size();
    const UINT8 unknownType = 0x76;
    std::vector<std::string> entries;
    entries.push_back(biosEntry(unknownType, 0, size, 0xFFFC0000 + 0x26000));
    entries.push_back(biosEntry(unknownType, 0, size, 0xFFFC0000 + 0x27000));
    std::string image(0x40000, '\xFF');
    image.replace(0x26000, size, key);
    image.replace(0x27000, size, std::string(size, 'k'));
    placeAmdDirectories(image, entries, 0);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(image)) == U_SUCCESS);
    CHECK(model.name(model.findByBase(0x22010)) == UString("1 - PSP public key"));
    CHECK(model.name(model.findByBase(0x26000)) == UString("PSP public key"));
    CHECK(model.name(model.findByBase(0x27000)) == UString("unknown"));
}

TEST_CASE("A key isn't called missing when there was too much to hash to look for keys inside of the files")
{
    std::vector<std::string> files(1, pspKey('S', 'R', 0));
    files.push_back(plainFile() + bytesOfHex(plainSignature));
    const std::string withoutKeys = amdImageWithFiles(files);
    std::string bytes = withoutKeys;
    bytes[0x24000 + offsetof(AMD_PSP_KEY_HEADER, KeyId)] ^= 1;
    const UByteArray image = toBytes(bytes);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    for (UINT32 base = 0x24000; base <= 0x25000; base += 0x1000) {
        CAPTURE(base);
        const UModelIndex file = model.findByBase(base);
        CHECK(str(model.info(file)).find("Signature: not verified, its key isn't in the image")
              != std::string::npos);
        CHECK(infoWithoutHashing(model, image, ItemLists::PspFiles, file, verifyPspSignatures)
                  .find("\nSignature: not verified, there is too much to hash\n")
              != std::string::npos);
    }
}

TEST_SUITE_END();
}
