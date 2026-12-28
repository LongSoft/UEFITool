/* uefi_section_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the parser of the sections of files.
 */

#include <cstddef>
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../compression/tiano.h"
#include "../../ffsparser.h"
#include "../../databases.h"
#include "../../parserinvariants.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "../../utility.h"
#include "uefi_file.h"
#include "uefi_section.h"
#include "../../crypto/sha2.h"

namespace {

TEST_SUITE_BEGIN("uefi_section");

// The PKCS#1 v1.5 signature with SHA-256 of a raw section of 32 bytes of 'r', made with the published test key of
// manifestKeyModulus and the exponent 65537. Big-endian
static const char* rawSectionSignature =
    "61358E9773BA434786977BF9DCFA92139EE2A9F84FE7BC7C0D2A6015C092BBB18972C65FAE08C803C04AE81CC6D3B271"
    "934B9AD381A65B3DD5D64A8B1EBF0D42B3DC9FF15F37BCBDF32E7046806F4D5E1C1F281E3BFEC9D8D573BCEF0605A9FA"
    "C4F65615948D0FF834E171F9385B43B6A2561793A6FEAA19F4D09430FB69B8E97B773450AA9A1FC88554BFABD844CB8C"
    "CFFE997B599E2A5F3530303435C31E2E5EE099D3F9625B45A8891040E402A766AF508542E15A557154E3166B35A4CD7E"
    "29C4016DB58824A8225AD7821E41D30446BB1400A2F10C691B6D2D24ADC065C7C6619352D13EA968D79DD75C095D3FE9"
    "B475521FA8CDF728ED4314768032DC38";

// The info of a GUIDed section signed with RSA2048/SHA256, of the hash type and signature given, over a raw
// section, and below it what the signature covers
static std::string rsa2048SectionInfo(const UByteArray & hashType, const char data, const std::string & signature,
                                      const bool hasWinCertificate = false)
{
    const std::string signedData = ffsSection(EFI_SECTION_RAW, std::string(0x20, data));
    const UByteArray & sectionGuid =
        hasWinCertificate ? EFI_FIRMWARE_CONTENTS_SIGNED_GUID : EFI_CERT_TYPE_RSA2048_SHA256_GUID;
    std::string body(sectionGuid.constData(), sizeof(EFI_GUID));
    std::string certificate;
    if (hasWinCertificate) {
        certificate =
            std::string(8, '\0') + std::string(EFI_CERT_TYPE_RSA2048_SHA256_GUID.constData(), sizeof(EFI_GUID));
        put(certificate, 0, sizeof(WIN_CERTIFICATE_UEFI_GUID) + sizeof(EFI_CERT_BLOCK_RSA2048_SHA256), 4);
        put(certificate, 4, 0x0200, 2);
        put(certificate, 6, WIN_CERT_TYPE_EFI_GUID, 2);
    }
    std::string fields(4, '\0');
    put(fields, 0, sizeof(EFI_GUID_DEFINED_SECTION) + certificate.size() + sizeof(EFI_CERT_BLOCK_RSA2048_SHA256),
        2);
    put(fields, 2, EFI_GUIDED_SECTION_PROCESSING_REQUIRED, 2);
    body += fields
        + certificate
        + std::string(hashType.constData(), sizeof(EFI_GUID))
        + bytesOfHex(manifestKeyModulus)
        + signature
        + signedData;
    const std::string section = ffsSection(EFI_SECTION_GUID_DEFINED, body);
    std::vector<std::string> files(1, ffsFile(0x41, EFI_FV_FILETYPE_FREEFORM, section));
    const UByteArray image = toBytes(ffsVolume(files));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(image).empty());
    const UModelIndex index = firstItem(model, Types::Section);
    REQUIRE(index.isValid());
    std::string messages;
    const std::vector<Message> found = parser.getMessages();
    for (size_t i = 0; i < found.size(); i++)
        messages += "message: " + str(found[i].text) + "\n";
    return str(model.info(index)) + "\n" + ownProtections(model, index) + messages;
}

TEST_CASE("The compressed sections of an image tell the format of a short one that fits both")
{
    // Its EFI 1.1 stream is a Tiano stream of other data too, and packing either data again gives it
    const std::string small = ffsSection(EFI_SECTION_RAW, "abbcadeec");
    const std::string large =
        ffsSection(EFI_SECTION_RAW, std::string(300, 'b') + "Some other text, and some more");
    const UINT8 algorithms[] = { COMPRESSION_ALGORITHM_EFI11, COMPRESSION_ALGORITHM_TIANO };
    for (size_t i = 0; i < 2; i++) {
        CAPTURE(i);
        std::vector<std::string> files;
        files.push_back(
            ffsFile(0x41, EFI_FV_FILETYPE_FREEFORM,
                    compressedSection(tianoCompress(toBytes(large), algorithms[i]), (UINT32)large.size())));
        files.push_back(
            ffsFile(0x42, EFI_FV_FILETYPE_FREEFORM,
                    compressedSection(tianoCompress(toBytes(small), algorithms[i]), (UINT32)small.size())));
        TreeModel model;
        FfsParser parser(&model);
        const UByteArray image = toBytes(ffsVolume(files));
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        const UModelIndex volume = firstItem(model, Types::Volume);
        for (int file = 0; file < 2; file++) {
            CAPTURE(file);
            const UModelIndex section = model.index(0, 0, model.index(file, 0, volume));
            COMPRESSED_SECTION_BODY_RECORD record;
            REQUIRE(model.record(section, record));
            CHECK(record.algorithm == algorithms[i]);
            CHECK(compressionOfSection(&model, section) == algorithms[i]);
            const std::string & packedText = file == 0 ? large : small;
            CHECK(model.uncompressedData(section) == toBytes(packedText));
        }
    }
}

TEST_CASE("A damaged compressed section shows what could be unpacked of it, and what is wrong")
{
    // The header states less data than the stream holds, so the last match goes past their end
    const std::string inner =
        ffsSection(EFI_SECTION_RAW, "Text") + ffsSection(EFI_SECTION_RAW, std::string(60, 'c'));
    UByteArray stream = tianoCompress(toBytes(inner), COMPRESSION_ALGORITHM_TIANO);
    stream.data()[4] = (char)(inner.size() - 10);
    const std::string files[] = { ffsFile(0x41, EFI_FV_FILETYPE_FREEFORM,
                                          compressedSection(stream, (UINT32)inner.size())) };
    TreeModel model;
    FfsParser parser(&model);
    const UByteArray image = toBytes(ffsVolume(std::vector<std::string>(files, files + 1)));
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(image).empty());
    CHECK(hasMessage(parser, "Compressed data is damaged: a match goes on past the end of the data"));
    // One message about it is enough
    CHECK_FALSE(hasMessage(parser, "Decompressed size stored in header"));
    const UModelIndex section = model.index(0, 0, model.index(0, 0, firstItem(model, Types::Volume)));
    CHECK(model.uncompressedData(section) == toBytes(inner.substr(0, inner.size() - 10)));
    CHECK(model.rowCount(section) >= 1);
}

TEST_CASE("A compressed section whose header states another size than its data unpacks to says so")
{
    // The stream is whole, so the size is the one thing wrong with the section
    const std::string inner =
        ffsSection(EFI_SECTION_RAW, "Text") + ffsSection(EFI_SECTION_RAW, std::string(60, 'c'));
    const UByteArray stream = tianoCompress(toBytes(inner), COMPRESSION_ALGORITHM_TIANO);
    const std::string files[] = { ffsFile(0x41, EFI_FV_FILETYPE_FREEFORM,
                                          compressedSection(stream, (UINT32)inner.size() + 0x10)) };
    TreeModel model;
    FfsParser parser(&model);
    const UByteArray image = toBytes(ffsVolume(std::vector<std::string>(files, files + 1)));
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(image).empty());
    CHECK(hasMessage(parser, "Decompressed size stored in header 58h (88) differs from actual 48h (72)"));
    CHECK_FALSE(hasMessage(parser, "Compressed data is damaged"));
    const UModelIndex section = model.index(0, 0, model.index(0, 0, firstItem(model, Types::Volume)));
    const std::string info = str(model.info(section));
    CHECK(info.find("\nDecompressed size: 58h (88)\nActual decompressed size: 48h (72)\nCompression algorithm: ")
          != std::string::npos);
    CHECK(model.uncompressedData(section) == toBytes(inner));
    CHECK(model.rowCount(section) == 2);
}

TEST_CASE("A raw section that holds a TE image is named for it and parsed as one")
{
    const std::string te = teSection(0, 0x28, 0).substr(sizeof(EFI_COMMON_SECTION_HEADER));
    std::vector<std::string> files(1, ffsFile(0x41, EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, te)));
    const UByteArray image = toBytes(ffsVolume(files));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(image).empty());
    const UModelIndex section = firstItem(model, Types::Section);
    REQUIRE(section.isValid());
    CHECK(model.subtype(section) == EFI_SECTION_RAW);
    CHECK(str(model.name(section)) == "Raw section with TE image");
    CHECK(model.records(section, RecordKinds::TeImageSection).size() == 1);
}

TEST_CASE("A Freeform section that holds an executable shows its headers, and keeps its GUID as its name")
{
    const std::string subtype(sizeof(EFI_GUID), '\x5A');
    const std::string pe = pe32Section(0, 0x0102, 0x10).substr(4);
    const std::string bodies[] = { pe, optionRom(2) };
    for (size_t i = 0; i < sizeof(bodies) / sizeof(bodies[0]); i++) {
        CAPTURE(i);
        std::vector<std::string> files(
            1,
            ffsFile(0x41, EFI_FV_FILETYPE_FREEFORM,
                    ffsSection(EFI_SECTION_FREEFORM_SUBTYPE_GUID, subtype + bodies[i])));
        const UByteArray image = toBytes(ffsVolume(files));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        const UModelIndex section = firstItem(model, Types::Section);
        REQUIRE(section.isValid());
        CHECK(model.subtype(section) == EFI_SECTION_FREEFORM_SUBTYPE_GUID);
        CHECK(str(model.name(section)) == "5A5A5A5A-5A5A-5A5A-5A5A-5A5A5A5A5A5A");
        const bool executable = i == 0;
        CHECK((str(model.info(section)).find("PE signature: 00004550h\nMachine type: x86\n") != std::string::npos)
              == executable);
        CHECK(model.records(section, RecordKinds::Pe32ImageSection).empty() == !executable);
        const bool holdsRom = i == 1;
        const int children = holdsRom ? 1 : 0;
        CHECK(model.rowCount(section) == children);
        if (holdsRom)
            CHECK(model.type(model.index(0, 0, section)) == Types::OptionRom);
        CHECK(countMessages(parser, std::string(), section) == 0);
    }
}

TEST_CASE("A file whose last section is padded to 4 bytes says so")
{
    const std::string fiveBytes = ffsSection(EFI_SECTION_RAW, std::string(1, 'p'));
    std::vector<std::string> files;
    files.push_back(ffsFile(0x51, EFI_FV_FILETYPE_FREEFORM, fiveBytes + std::string(3, '\0')));
    files.push_back(ffsFile(0x52, EFI_FV_FILETYPE_FREEFORM, fiveBytes));
    files.push_back(ffsFile(0x53, EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, std::string(4, 'q'))));
    files.push_back(ffsFile(0x54, EFI_FV_FILETYPE_FREEFORM, fiveBytes + std::string(2, '\0')));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(ffsVolume(files))) == U_SUCCESS);
    const UModelIndex volume = firstItem(model, Types::Volume);
    REQUIRE(model.rowCount(volume) >= 4);

    const UModelIndex padded = model.index(0, 0, volume);
    CHECK(model.records(padded, RecordKinds::LastSectionPadding).size() == 1);
    LAST_SECTION_PADDING_RECORD padding = { };
    REQUIRE(model.record(padded, padding));
    CHECK(padding.alignment == 4);
    // A last section that ends its file, or ends on a 4-byte boundary, shows nothing about padding
    CHECK(model.records(model.index(1, 0, volume), RecordKinds::LastSectionPadding).empty());
    CHECK(model.records(model.index(2, 0, volume), RecordKinds::LastSectionPadding).empty());
    // Bytes after the last section that the end of the file cuts short of a 4-byte boundary aren't that padding
    CHECK(model.records(model.index(3, 0, volume), RecordKinds::LastSectionPadding).empty());
}

TEST_CASE("The bytes that align a section are reported unless all of them are 00h or FFh")
{
    const struct {
        std::string bytes;
        bool isShown;
        bool isReported;
    } cases[] = {
        { std::string(3, '\0'), false, false },       { std::string(3, '\xFF'), true, false },
        { std::string("\xFF\xFF\0", 3), true, true }, { std::string("\0\0\xFF", 3), true, true },
        { std::string(3, '\x20'), true, true },
    };
    const std::string fiveBytes = ffsSection(EFI_SECTION_RAW, std::string(1, 'p'));
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const std::string body = fiveBytes + cases[i].bytes + fiveBytes;
        const UByteArray image =
            toBytes(ffsVolume(std::vector<std::string>(1, ffsFile(0x51, EFI_FV_FILETYPE_FREEFORM, body))));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        const UModelIndex file = firstItem(model, Types::File);
        REQUIRE(model.rowCount(file) == 2);
        const UModelIndex section = model.index(0, 0, file);
        const size_t messages = cases[i].isReported ? 1 : 0;
        CHECK(countMessages(parser, "Unexpected bytes found in section alignment area", section) == messages);
        CHECK((str(model.info(section)).find("Alignment bytes: ") != std::string::npos) == cases[i].isShown);
        CHECK(model.alignmentBytes(section) == toBytes(cases[i].bytes));
        // The builder doesn't write such bytes anew
        const size_t pins = cases[i].isShown ? 1 : 0;
        CHECK(pinCount(model, section, PinReasons::NotUnderstood, NotUnderstoodCauses::AlignmentBytes) == pins);
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("The signature of a GUIDed section signed with RSA2048/SHA256 is verified")
{
    const std::string signature = bytesOfHex(rawSectionSignature);
    const UByteArray & sha256 = EFI_HASH_ALGORITHM_SHA256_GUID;
    CHECK(rsa2048SectionInfo(sha256, 'r', signature).find("\nSignature: valid") != std::string::npos);
    const std::string covered = " 228h+24h own 18h+210h\n";
    CHECK(rsa2048SectionInfo(sha256, 'r', signature).find("\nSHA-256 signature valid" + covered)
          != std::string::npos);
    CHECK(rsa2048SectionInfo(sha256, 's', signature).find("\nSHA-256 signature invalid" + covered)
          != std::string::npos);
    CHECK(rsa2048SectionInfo(EFI_CERT_TYPE_RSA2048_SHA256_GUID, 'r', signature)
              .find("\nSHA-256 signature not verified" + covered)
          != std::string::npos);
    CHECK(rsa2048SectionInfo(sha256, 's', signature).find("\nSignature: invalid") != std::string::npos);
    // A section in packed data has no place in the image, and only the message tells that a change broke it
    CHECK(rsa2048SectionInfo(sha256, 's', signature)
              .find("\nmessage: RSA2048/SHA256 signature of the GUIDed section is invalid\n")
          != std::string::npos);
    CHECK(rsa2048SectionInfo(sha256, 'r', signature).find("of the GUIDed section is invalid")
          == std::string::npos);
    CHECK(rsa2048SectionInfo(EFI_CERT_TYPE_RSA2048_SHA256_GUID, 'r', signature)
              .find("\nSignature: not verified, its hash isn't SHA-256")
          != std::string::npos);

    // Sections built with room for a signature that was never made keep erased bytes there
    for (int i = 0; i < 2; i++) {
        CAPTURE(i);
        const char erasedByte = i == 0 ? '\0' : '\xFF';
        const std::string erased(signature.size(), erasedByte);
        const std::string info = rsa2048SectionInfo(sha256, 'r', erased);
        CHECK(info.find("\nSignature: not set") != std::string::npos);
        CHECK(info.find(covered) == std::string::npos);
    }
}

TEST_CASE("The signature of a section signed by a certificate is verified when the certificate is RSA2048/SHA256")
{
    const std::string signature = bytesOfHex(rawSectionSignature);
    const UByteArray & sha256 = EFI_HASH_ALGORITHM_SHA256_GUID;
    const struct {
        char data;
        std::string signature;
        const char* result;
        const char* record; // Or NULL
    } cases[] = {
        { 'r', signature, "\nSignature: valid", "\nSHA-256 signature valid 240h+24h own 18h+228h\n" },
        { 's', signature, "\nSignature: invalid", "\nSHA-256 signature invalid 240h+24h own 18h+228h\n" },
        { 'r', std::string(signature.size(), '\0'), "\nSignature: not set", NULL },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const std::string info = rsa2048SectionInfo(sha256, cases[i].data, cases[i].signature, true);
        CHECK(info.find("\nCertificate subtype: RSA2048/SHA256") != std::string::npos);
        CHECK(info.find(cases[i].result) != std::string::npos);
        if (cases[i].record)
            CHECK(info.find(cases[i].record) != std::string::npos);
        CHECK((info.find("signature of the GUIDed section is invalid") != std::string::npos) == (i == 1));
    }
}

TEST_CASE("An AMI key file that holds a leaked key, or the hash of its modulus, is reported")
{
    // A big-endian modulus whose top bit is set, as the key file and the leaked keys file hold it
    const std::string modulus = std::string(1, '\xC5') + std::string(0xFF, '\x5A');
    const char path[] = "uefi_section_tests.pem";
    std::vector<std::pair<UString, UByteArray>> leaked;
    leaked.push_back(std::make_pair(UString("Test key, not secret"),
                                    rsa2048PublicKeyPem(reinterpret_cast<const UINT8*>(modulus.data()))));
    REQUIRE(keyDatabaseExportToFile(path, leaked) == U_SUCCESS);
    initKeyDatabase(path);
    std::remove(path);

    const std::string keyFile(AMI_FW_KEY_FILE_GUID.constData(), 16);
    const std::string hashFile(AMI_FW_KEY_HASH_FILE_GUID.constData(), 16);
    const struct {
        std::string guid;
        std::string body;
        bool leaked;
    } cases[] = {
        { keyFile, modulus, true },
        { hashFile, sha2(modulus, false), true },
        { hashFile, sha2(std::string(0x100, '\x5A'), false), false },
        { hashFile, modulus, false },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const std::string file =
            ffsFileWithGuid(cases[i].guid, EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, cases[i].body));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(ffsVolume({ file }, 0x1000))) == U_SUCCESS);
        CHECK(
            hasMessage(parser,
                       "AMI firmware key is leaked (Test key, not secret), anyone can sign capsules this firmware "
                       "accepts")
            == cases[i].leaked);
        const UModelIndex section = firstItem(model, Types::Section);
        REQUIRE(section.isValid());
        CHECK((str(model.info(section)).find("\nKey is leaked: Test key") != std::string::npos)
              == cases[i].leaked);
    }
    initKeyDatabase(path); // Which is gone, so that the other tests have no leaked keys
}

TEST_SUITE_END();

}
