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
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include "../../../tests/unit/cbfs_images.h"
#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/parsed_image.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../compression/tiano.h"
#include "../../ffsparser.h"
#include "../../databases.h"
#include "../../iteminfo.h"
#include "../../messages.h"
#include "../../parsercontext.h"
#include "../../parserinvariants.h"
#include "../../rawarea.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "../../utility.h"
#include "uefi_file.h"
#include "uefi_section.h"
#include "uefi_volume.h"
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

TEST_CASE("A compressed section that unpacks to different data as Tiano and as EFI 1.1 says so")
{
    const struct {
        std::string text;
        bool isAmbiguous;
    } cases[] = { { "cbcbacaa", true }, { ffsSection(EFI_SECTION_RAW, "Text"), false } };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const UByteArray stream = tianoCompress(toBytes(cases[i].text), COMPRESSION_ALGORITHM_TIANO);
        const std::string section = compressedSection(stream, (UINT32)cases[i].text.size());
        const std::vector<std::string> files(1, ffsFile(0x41, EFI_FV_FILETYPE_FREEFORM, section));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(ffsVolume(files))) == U_SUCCESS);
        const std::string info = str(model.info(firstItem(model, Types::Section))) + "\n";
        CHECK(info.find("\nCompression algorithm: Tiano\n") != std::string::npos);
        CHECK((info.find("\nAlso unpacks as: EFI 1.1, to different data\n") != std::string::npos)
              == cases[i].isAmbiguous);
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

// Of the unpacked size in the header of a stream
static const size_t LZMA_SIZE_OFFSET = 5;

// A section of LZMA data: a compressed one, or a GUIDed one
static std::string sectionOfStream(const std::string & stream, const bool isGuided, const UINT32 unpackedSize)
{
    if (isGuided)
        return lzmaSection(stream);
    std::string section = compressedSection(toBytes(stream), unpackedSize);
    section[sizeof(EFI_COMMON_SECTION_HEADER) + offsetof(EFI_COMPRESSION_SECTION, CompressionType)] =
        EFI_CUSTOMIZED_COMPRESSION;
    return section;
}

TEST_CASE("A section whose LZMA stream ends early shows the data it has, and says that some are missing")
{
    const std::string inner =
        ffsSection(EFI_SECTION_RAW, "Text") + ffsSection(EFI_SECTION_RAW, std::string(60, 'c'));
    const UINT32 statedSize = (UINT32)inner.size() + 0x1000;
    std::string stream = lzmaStream(inner, 1, true);
    put(stream, LZMA_SIZE_OFFSET, statedSize, sizeof(UINT64));
    for (int i = 0; i < 2; i++) {
        CAPTURE(i);
        const std::string section = sectionOfStream(stream, i == 1, statedSize);
        const UByteArray image =
            toBytes(ffsVolume(std::vector<std::string>(1, ffsFile(0x41, EFI_FV_FILETYPE_FREEFORM, section))));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        const std::string message =
            "Compressed data is damaged: the LZMA stream ends before the size in its header";
        CHECK(messageCount(parser, message) == 1);
        CHECK(messageLevel(parser, message) == MessageLevels::Error);
        CHECK_FALSE(hasMessage(parser, "Decompressed size stored in header"));
        const UModelIndex index = firstItem(model, Types::Section);
        REQUIRE(index.isValid());
        CHECK(model.uncompressedData(index) == toBytes(inner));
        CHECK(model.rowCount(index) == 2);
    }
}

TEST_CASE("Data behind the end of an LZMA stream in a section are a warning, unless they are blank")
{
    const std::string inner = ffsSection(EFI_SECTION_RAW, std::string(60, 'c'));
    const struct {
        std::string rest;
        bool isReported;
    } cases[] = {
        { std::string(), false },
        { std::string(0x20, '\0'), false },
        { std::string(0x20, '\xFF'), false },
        { std::string(0x1F, '\0') + "x", true },
    };
    for (size_t i = 0; i < 2 * sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const std::string section =
            sectionOfStream(lzmaStream(inner) + cases[i / 2].rest, i % 2 == 1, (UINT32)inner.size());
        const UByteArray image =
            toBytes(ffsVolume(std::vector<std::string>(1, ffsFile(0x41, EFI_FV_FILETYPE_FREEFORM, section))));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        const std::string message = "Section has 20h (32) bytes behind the end of its LZMA stream";
        const size_t expected = cases[i / 2].isReported ? 1 : 0;
        CHECK(messageCount(parser, message) == expected);
        if (expected != 0)
            CHECK(messageLevel(parser, message) == MessageLevels::Warning);
        CHECK_FALSE(hasMessage(parser, "Compressed data is damaged"));
        CHECK(model.uncompressedData(firstItem(model, Types::Section)) == toBytes(inner));
    }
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

TEST_CASE("The leaked key that a GUIDed section is signed with is reported")
{
    const std::string signature = bytesOfHex(rawSectionSignature);
    const std::string modulus = bytesOfHex(manifestKeyModulus);
    const std::string message = "\nmessage: GUIDed section is signed with a leaked key (Test key, not secret), "
                                "anyone can sign a modified one\n";
    for (int isLeaked = 0; isLeaked < 2; isLeaked++) {
        CAPTURE(isLeaked);
        std::string leaked = modulus;
        leaked[0x80] ^= (char)(1 - isLeaked);
        const LeakedTestKey key("uefi_section_tests.pem",
                                rsa2048PublicKeyPem(reinterpret_cast<const UINT8*>(leaked.data())));
        for (int hasWinCertificate = 0; hasWinCertificate < 2; hasWinCertificate++) {
            CAPTURE(hasWinCertificate);
            const std::string info =
                rsa2048SectionInfo(EFI_HASH_ALGORITHM_SHA256_GUID, 'r', signature, hasWinCertificate != 0);
            CHECK((info.find(message) != std::string::npos) == (isLeaked != 0));
            CHECK((info.find("\nSigning key is leaked: Test key, not secret") != std::string::npos)
                  == (isLeaked != 0));
        }
    }
}

// A GUIDed section whose data offset and attributes are followed by these bytes. The offset counts from there
static std::string guidedSection(const UByteArray & guid, const UINT16 attributes, const std::string & bytes,
                                 const size_t dataOffset = 0)
{
    std::string header(sizeof(EFI_GUID_DEFINED_SECTION), '\0');
    header.replace(0, sizeof(EFI_GUID), std::string(guid.constData(), sizeof(EFI_GUID)));
    put(header, offsetof(EFI_GUID_DEFINED_SECTION, DataOffset),
        sizeof(EFI_COMMON_SECTION_HEADER) + header.size() + dataOffset, 2);
    put(header, offsetof(EFI_GUID_DEFINED_SECTION, Attributes), attributes, 2);
    return ffsSection(EFI_SECTION_GUID_DEFINED, header + bytes);
}

static std::string winCertificate(const UINT16 type, const UByteArray & subtype)
{
    std::string certificate(sizeof(WIN_CERTIFICATE), '\0');
    put(certificate, offsetof(WIN_CERTIFICATE, Length), sizeof(WIN_CERTIFICATE_UEFI_GUID), 4);
    put(certificate, offsetof(WIN_CERTIFICATE, CertificateType), type, 2);
    return certificate + std::string(subtype.constData(), sizeof(EFI_GUID));
}

static std::string withByteAt(std::string bytes, const size_t offset, const char value)
{
    bytes[offset] = value;
    return bytes;
}

TEST_CASE("Sections that fail after they were unpacked count for the limit of unpacked data as well")
{
    const UINT16 processing = EFI_GUIDED_SECTION_PROCESSING_REQUIRED;
    // The end of each stream is damaged, behind most of its data
    const std::string raw = ffsSection(EFI_SECTION_RAW, std::string(0x10000, 'z') + noiseOf(0x100, 1));
    std::string lzma =
        lzmaSectionOf(raw).substr(sizeof(EFI_COMMON_SECTION_HEADER) + sizeof(EFI_GUID_DEFINED_SECTION));
    lzma.resize(lzma.size() - 8);
    const std::string zlib = zlibSection(raw);
    std::string brotli = brotliStream(raw, 9);
    brotli.resize(brotli.size() - 8);
    const struct {
        std::string section;
        UINT32 message;
    } cases[] = {
        { guidedSection(EFI_GUIDED_SECTION_LZMA, processing, lzma), SectionMessages::LzmaUnpackFailed },
        { withByteAt(zlib, zlib.size() - 1, (char)~zlib[zlib.size() - 1]), SectionMessages::ZlibUnpackFailed },
        { brotliSection(brotli, raw.size(), 0), SectionMessages::BrotliUnpackFailed },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string sections;
        for (int j = 0; j < 5; j++)
            sections = padTo(sections + cases[i].section, ALIGN4(sections.size() + cases[i].section.size()), '\0');
        const UByteArray body = toBytes(sections);
        for (size_t limited = 0; limited < 2; limited++) {
            CAPTURE(limited);
            TreeModel model;
            ParserContext context(&model);
            context.reset(body);
            if (limited == 1)
                context.unpackingBudget = raw.size() * 5 / 2;
            const UModelIndex file = model.addItem(0, Types::File, EFI_FV_FILETYPE_FREEFORM, "File", UString(),
                                                   UString(), UByteArray(), body, UByteArray());
            REQUIRE(parseSections(context, body, file, false) == U_SUCCESS);
            CHECK(model.rowCount(file) == 5);
            size_t failed = 0;
            size_t stopped = 0;
            const std::vector<Message> messages = context.getMessages();
            for (size_t j = 0; j < messages.size(); j++) {
                failed += messages[j].number == cases[i].message;
                stopped += messages[j].number == RawAreaMessages::TooMuchUnpackedData;
            }
            CHECK(stopped == limited);
            CHECK((failed == 5) == (limited == 0));
            CHECK((failed >= 1 && failed <= 3) == (limited == 1));
        }
    }
}

TEST_CASE("A section with an unknown compression doesn't count for the limit of unpacked data")
{
    const std::string raw = ffsSection(EFI_SECTION_RAW, std::string(0x1000, 'z'));
    const std::string lzma =
        lzmaSectionOf(raw).substr(sizeof(EFI_COMMON_SECTION_HEADER) + sizeof(EFI_GUID_DEFINED_SECTION));
    const struct {
        UINT8 type;
        size_t counted;
    } cases[] = { { EFI_CUSTOMIZED_COMPRESSION, raw.size() }, { 0x55, 0 } };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string section = compressedSection(toBytes(lzma), (UINT32)raw.size());
        section[offsetof(EFI_COMPRESSION_SECTION, CompressionType) + sizeof(EFI_COMMON_SECTION_HEADER)] =
            (char)cases[i].type;
        const UByteArray body = toBytes(section);
        TreeModel model;
        ParserContext context(&model);
        context.reset(body);
        const UINT64 budget = context.unpackingBudget;
        const UByteArray header(sizeof(EFI_FFS_FILE_HEADER), '\0');
        const UModelIndex file = model.addItem(0, Types::File, EFI_FV_FILETYPE_FREEFORM, "File", UString(),
                                               UString(), header, body, UByteArray());
        REQUIRE(parseSections(context, body, file, false) == U_SUCCESS);
        CHECK(budget - context.unpackingBudget == cases[i].counted);
    }
}

TEST_CASE("What is wrong with a packed or signed section is told, and what can't be unpacked is left as it is")
{
    typedef std::vector<UINT32> Numbers;
    const UINT16 processing = EFI_GUIDED_SECTION_PROCESSING_REQUIRED;
    const std::string raw = ffsSection(EFI_SECTION_RAW, "data");
    const std::string lzma =
        lzmaSectionOf(raw).substr(sizeof(EFI_COMMON_SECTION_HEADER) + sizeof(EFI_GUID_DEFINED_SECTION));
    const UByteArray tiano = tianoCompress(toBytes(raw), COMPRESSION_ALGORITHM_TIANO);
    const std::string zlib = zlibSection(raw);
    const std::string brotli = brotliSection(brotliStream(raw, 9), raw.size(), 0);
    const std::string broken(0x20, 'x');
    const UByteArray & rsa2048 = EFI_CERT_TYPE_RSA2048_SHA256_GUID;
    const UByteArray & withCertificate = EFI_FIRMWARE_CONTENTS_SIGNED_GUID;
    // Without a signature nothing says that it is wrong
    const std::string emptyBlock(sizeof(EFI_CERT_BLOCK_RSA2048_SHA256), '\0');
    const std::string certificate = winCertificate(WIN_CERT_TYPE_EFI_GUID, rsa2048);
    const UByteArray unknownGuid(sizeof(EFI_GUID), '\x5A');
    const struct {
        std::string name;
        std::string section;
        Numbers numbers;
        int items; // In the section
    } cases[] = {
        { "CRC32", crc32Section(raw), { }, 1 },
        { "CRC32 without its attribute",
          withByteAt(crc32Section(raw), 0x16, 0),
          { SectionMessages::Crc32WithoutAuthStatus },
          1 },
        { "wrong CRC32",
          withByteAt(crc32Section(raw), crc32Section(raw).size() - 1, 'b'),
          { SectionMessages::Crc32Invalid },
          1 },
        { "LZMA", guidedSection(EFI_GUIDED_SECTION_LZMA, processing, lzma), { }, 1 },
        { "LZMA that needs no processing",
          guidedSection(EFI_GUIDED_SECTION_LZMA, 0, lzma),
          { SectionMessages::CompressedWithoutProcessing },
          1 },
        { "LZMA behind a copy of the header of its first section",
          guidedSection(EFI_GUIDED_SECTION_LZMA, processing, std::string(4, '\xFF') + lzma),
          { SectionMessages::GuidedNotProcessed },
          0 },
        { "broken LZMA",
          guidedSection(EFI_GUIDED_SECTION_LZMA, processing, broken),
          { SectionMessages::LzmaUnpackFailed },
          0 },
        { "broken LZMA with a filter",
          guidedSection(EFI_GUIDED_SECTION_LZMAF86, processing, broken),
          { SectionMessages::Lzmaf86UnpackFailed },
          0 },
        { "Tiano",
          guidedSection(EFI_GUIDED_SECTION_TIANO, processing,
                        std::string(tiano.constData(), (size_t)tiano.size())),
          { },
          1 },
        { "broken Tiano",
          guidedSection(EFI_GUIDED_SECTION_TIANO, processing, broken),
          { SectionMessages::TianoUnpackFailed },
          0 },
        { "broken gzip",
          guidedSection(EFI_GUIDED_SECTION_GZIP, processing, broken),
          { SectionMessages::GzipUnpackFailed },
          0 },
        { "zlib", zlib, { }, 1 },
        { "zlib in a longer section",
          ffsSection(EFI_SECTION_GUID_DEFINED, zlib.substr(4) + "x"),
          { SectionMessages::AmdZlibSizeInvalid },
          1 },
        { "broken zlib",
          withByteAt(zlib, 0x18 + EFI_AMD_ZLIB_HEADER_SIZE, '\0'),
          { SectionMessages::ZlibUnpackFailed },
          0 },
        { "Brotli", brotli, { }, 1 },
        { "broken Brotli", brotliSection(broken, raw.size(), 0), { SectionMessages::BrotliUnpackFailed }, 0 },
        { "compressed", compressedSection(tiano, (UINT32)raw.size()), { }, 1 },
        { "broken compressed",
          compressedSection(toBytes(broken), (UINT32)raw.size()),
          { SectionMessages::CompressedUnpackFailed },
          0 },
        { "signed", guidedSection(rsa2048, processing, emptyBlock + raw), { SectionMessages::GuidedSigned }, 1 },
        { "signed, with its data behind the certificate",
          guidedSection(rsa2048, processing, emptyBlock + raw, emptyBlock.size()),
          { SectionMessages::GuidedSigned },
          1 },
        { "signed, with its data in the certificate",
          guidedSection(rsa2048, processing, emptyBlock + raw, 1),
          { SectionMessages::GuidedSigned, SectionMessages::SignedDataOffsetInvalid },
          1 },
        { "signed, and needs no processing",
          guidedSection(rsa2048, 0, emptyBlock + raw),
          { SectionMessages::GuidedSigned, SectionMessages::SignedWithoutProcessing },
          1 },
        { "certificate",
          guidedSection(withCertificate, processing, certificate + raw),
          { SectionMessages::GuidedSigned },
          1 },
        { "certificate of another type",
          guidedSection(withCertificate, processing, winCertificate(WIN_CERT_TYPE_EFI_GUID + 1, rsa2048) + raw),
          { SectionMessages::GuidedSigned, SectionMessages::CertificateTypeUnknown },
          1 },
        { "certificate of another subtype",
          guidedSection(withCertificate, processing,
                        winCertificate(WIN_CERT_TYPE_EFI_GUID, EFI_CERT_TYPE_PKCS7_GUID) + raw),
          { SectionMessages::GuidedSigned, SectionMessages::CertificateSubtypeUnknown },
          1 },
        { "unknown GUID", guidedSection(unknownGuid, 0, raw), { }, 1 },
        { "unknown GUID that needs processing",
          guidedSection(unknownGuid, processing, raw),
          { SectionMessages::UnknownGuidNeedsProcessing },
          1 },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(cases[i].name);
        const std::string file = ffsFile(0x41, EFI_FV_FILETYPE_FREEFORM, cases[i].section);
        const UByteArray image = toBytes(ffsVolume({ file }, 0x1000));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        const UModelIndex section = firstItem(model, Types::Section);
        Numbers numbers;
        const std::vector<Message> messages = parser.getMessages();
        for (size_t m = 0; m < messages.size(); m++) {
            CHECK(messages[m].index == section);
            numbers.push_back(messages[m].number);
        }
        CHECK(numbers == cases[i].numbers);
        CHECK(model.rowCount(section) == cases[i].items);
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("The info of a section with a CRC32 tells whether it is right")
{
    const std::string section = crc32Section(ffsSection(EFI_SECTION_RAW, "data"));
    for (int isWrong = 0; isWrong < 2; isWrong++) {
        CAPTURE(isWrong);
        std::string changed = section;
        changed[section.size() - 1] ^= (char)isWrong;
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(ffsVolume({ ffsFile(0x41, EFI_FV_FILETYPE_FREEFORM, changed) }, 0x1000)))
                == U_SUCCESS);
        const std::string info = str(model.info(firstItem(model, Types::Section))) + "\n";
        const std::string start = "Checksum type: CRC32\nChecksum: " + str(usprintf("%02X", (UINT8)section[0x1B]));
        const size_t place = info.find(start);
        REQUIRE(place != std::string::npos);
        const char* const results[] = { "h, valid", "h, invalid, should be " };
        CHECK(info.find(results[isWrong], place) == place + start.size() + 6);
    }
}

TEST_CASE("An apriori file whose size isn't a multiple of a GUID's is an error, and lists the whole GUIDs")
{
    for (size_t more = 0; more < 2; more++) {
        CAPTURE(more);
        const std::string list = std::string(sizeof(EFI_GUID), '\x11') + std::string(more, '\x22');
        const UByteArray guids[] = { EFI_PEI_APRIORI_FILE_GUID, EFI_DXE_APRIORI_FILE_GUID };
        for (const UByteArray & guid : guids) {
            const std::string file = ffsFileWithGuid(std::string(guid.constData(), sizeof(EFI_GUID)),
                                                     EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, list));
            const UByteArray image = toBytes(ffsVolume({ file }, 0x1000));
            TreeModel model;
            FfsParser parser(&model);
            REQUIRE(parser.parse(image) == U_SUCCESS);
            const UModelIndex section = firstItem(model, Types::Section);
            CHECK(itemsWithMessage(parser, SectionMessages::AprioriSizeInvalid)
                  == std::vector<UModelIndex>(more, section));
            CHECK(str(model.info(section)).find("\nFile list:\n11111111-1111-1111-1111-111111111111")
                  != std::string::npos);
            CHECK(str(model.info(section)).find("22222222") == std::string::npos);
            CHECK(ParserInvariants(&model).verify(image).empty());
        }
    }
}

TEST_CASE("Lists of files and of text lines tell how many rows they leave out, the last one too")
{
    const struct {
        const UByteArray & guid;
        std::string data;
        const char* label;
        UINT32 budget;
        const char* rows;
    } cases[] = {
        { EFI_DXE_APRIORI_FILE_GUID, std::string(3 * sizeof(EFI_GUID), '\x11'), "File list", 0, "and 3 more" },
        { EFI_DXE_APRIORI_FILE_GUID, std::string(3 * sizeof(EFI_GUID), '\x11'), "File list", 1,
          "11111111-1111-1111-1111-111111111111\nand 2 more" },
        { EFI_APPLE_ROM_INFO_FILE_GUID, "one\ntwo\nthree", "Apple ROM information", 3, "one\ntwo\nthree" },
        { EFI_APPLE_ROM_INFO_FILE_GUID, "one\ntwo\nthree", "Apple ROM information", 2, "one\ntwo\nand 1 more" },
        { EFI_APPLE_ROM_INFO_FILE_GUID, "one\ntwo\nthree", "Apple ROM information", 1, "one\nand 2 more" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const std::string guid(cases[i].guid.constData(), sizeof(EFI_GUID));
        const std::string file =
            ffsFileWithGuid(guid, EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, cases[i].data));
        const UByteArray image = toBytes(ffsVolume({ file }, 0x1000));
        TreeModel model;
        ParserContext context(&model);
        context.reset(image);
        context.rowBudget = cases[i].budget;
        UModelIndex root;
        REQUIRE(parseImage(context, image, 0, UModelIndex(), root) == U_SUCCESS);
        ItemInfo expected;
        std::vector<UString> rows;
        std::istringstream lines(cases[i].rows);
        for (std::string line; std::getline(lines, line);)
            rows.push_back(uFromLatin1(line.data(), line.size()));
        expected.rows(cases[i].label, rows);
        CHECK(str(model.info(firstItem(model, Types::Section))).find(str(expected.lines())) != std::string::npos);
    }
}

TEST_SUITE_END();

}
