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
#include "../../../tests/unit/unit_tests.h"
#include "../../ffsparser.h"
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
static std::string zlibStream(const std::string & data)
{
    uLongf size = compressBound((uLong)data.size());
    std::string stream(size, '\0');
    REQUIRE(compress2(reinterpret_cast<Bytef*>(&stream[0]), &size, reinterpret_cast<const Bytef*>(data.data()),
                      (uLong)data.size(), Z_NO_COMPRESSION)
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
    CHECK(infoAndRecords(model, 0x24000)
          == "\nKey ID: 52525252525252525252525252525252\nKey usage: 0h (AMD code)\nKey size: 2048 bits\n"
             "Certified by: itself, a root key\n");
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
        { "of the packed data", packed + bytesOfHex(storedSignature),
          "valid\nSHA-256 signature valid 0h+190h own 190h+100h\n" },
        { "of data packed before it was signed", packedFirst + bytesOfHex(packedFirstSignature),
          "valid\nSHA-256 signature valid 0h+18Bh own 18Bh+100h\n" },
        { "in the packed data", oldFile, "valid\nSHA-256 signature valid 0h+34Bh\n" },
        { "of encrypted data", encrypted, "valid\nSHA-256 signature valid 0h+140h own 140h+100h\n" },
        { "of other data", changed, "invalid\nSHA-256 signature invalid 0h+140h own 140h+100h\n" },
        { "cut off", (plain + signature).substr(0, 0x200),
          "not verified, the end of the file is missing\nSHA-256 signature not verified 0h+200h\n" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(cases[i].description);
        std::vector<std::string> files(1, signingKey());
        files.push_back(cases[i].file);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(amdImageWithFiles(files))) == U_SUCCESS);
        CHECK(infoAndRecords(model, 0x25000)
              == std::string("\nSigning key ID: 53535353535353535353535353535353\nSignature: ")
                  + cases[i].expected);
        CHECK(messageCount(parser, "Signature of the PSP file is invalid") == (i == 8));
    }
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
        CHECK(messageCount(parser, "Signature of the PSP file is invalid") == (i == 4 || i == 5));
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
        if (cases[i].isFound)
            expected = "Signature: valid\nSHA-256 signature valid 0h+140h own 140h+100h\n";
        CHECK(infoAndRecords(model, 0x25000) == "\nSigning key ID: 53535353535353535353535353535353\n" + expected);
        CHECK((infoAndRecords(model, 0x26000).find("Signature: invalid") != std::string::npos)
              == cases[i].isFound);
        const std::string security = str(parser.getSecurityInfo());
        CHECK((security.find("Key 51515151515151515151515151515151, 2048 bits, usage 2h\n") != std::string::npos)
              == cases[i].isStore);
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

TEST_SUITE_END();
}
