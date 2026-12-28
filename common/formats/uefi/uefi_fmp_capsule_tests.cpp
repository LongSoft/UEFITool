/* uefi_fmp_capsule_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of capsules for UEFI's firmware management protocol.
 */

#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffsparser.h"
#include "../../messages.h"
#include "../../parserinvariants.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "uefi_capsule.h"
#include "uefi_file.h"
#include "uefi_fmp_capsule.h"
#include "uefi_section.h"

namespace {

TEST_SUITE_BEGIN("uefi_fmp_capsule");

// Sizes of the parts of the test capsules
#define TEST_CAPSULE_HEADER_SIZE 0x20
#define TEST_LIST_SIZE           0x10
#define TEST_SIGNATURE_SIZE      0x53

static std::string authentication(const char* certificateType,
                                  const std::string & signature = std::string(TEST_SIGNATURE_SIZE, 'C'),
                                  const UINT64 monotonicCount = 5)
{
    std::string data(8, '\0');
    put(data, 0, monotonicCount, 8);
    std::string certificate(8, '\0');
    certificate += bytesOfHex(certificateType) + signature;
    put(certificate, 0, certificate.size(), 4);
    put(certificate, 4, 0x0200, 2);
    put(certificate, 6, WIN_CERT_TYPE_EFI_GUID, 2);
    return data + certificate;
}

static const char* pkcs7Type = "9DD2AF4ADF68EE498AA9347D375665A7";

static std::string versionHeader()
{
    std::string header(0x14, '\0'); // With 4 bytes behind the fields
    header.replace(0, 4, "MSS1");
    put(header, 4, header.size(), 4);
    put(header, 8, 0x1234, 4);
    put(header, 12, 0x1000, 4);
    return header;
}

static std::string payloadOf(const UINT32 version, const std::string & image, const std::string & vendorCode = "")
{
    const size_t headerSize = version == 3 ? 48 : 40;
    std::string header(headerSize, '\0');
    put(header, 0, version, 4);
    header.replace(4, 16, std::string(16, '\x22'));
    put(header, 20, 1, 1);
    put(header, 24, image.size(), 4);
    put(header, 28, vendorCode.size(), 4);
    put(header, 32, 7, 8); // Hardware instance
    if (version == 3)
        put(header, 40, 1, 8); // Has an authentication
    return header + image + vendorCode;
}

static std::string capsuleOf(const std::string & payload, const UINT16 drivers = 0, const UINT16 payloads = 1)
{
    std::string list(TEST_LIST_SIZE, '\0');
    put(list, 0, 1, 4);
    put(list, 4, drivers, 2);
    put(list, 6, payloads, 2);
    put(list, 8, TEST_LIST_SIZE, 8);
    std::string header(TEST_CAPSULE_HEADER_SIZE, '\0');
    header.replace(0, 16, std::string(EFI_FMP_CAPSULE_GUID.constData(), 16));
    put(header, 16, TEST_CAPSULE_HEADER_SIZE, 4);
    put(header, 24, header.size() + list.size() + payload.size(), 4);
    return header + list + payload;
}

static std::string volumeImage()
{
    return ffsVolume({ ffsFile(0x31, EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, "data")) }, 0x1000);
}

static bool holds(const std::string & text, const std::string & part)
{
    return text.find(part) != std::string::npos;
}

TEST_CASE("The payload of an FMP capsule is an item with the image below it")
{
    const std::string image = volumeImage();
    const UByteArray capsule =
        toBytes(capsuleOf(payloadOf(2, authentication(pkcs7Type) + versionHeader() + image)));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(capsule) == U_SUCCESS);
    const UModelIndex capsuleItem = firstItem(model, Types::Capsule);
    REQUIRE(capsuleItem.isValid());
    CHECK(model.headerSize(capsuleItem) == TEST_CAPSULE_HEADER_SIZE + TEST_LIST_SIZE);
    CHECK(holds(str(model.info(capsuleItem)), "\nEmbedded drivers: 0\nPayloads: 1"));

    const UModelIndex payload = model.index(0, 0, capsuleItem);
    CHECK(model.rowCount(capsuleItem) == 1);
    CHECK(model.type(payload) == Types::FmpPayload);
    CHECK(str(itemTypeToUString(model.type(payload))) == "FMP payload");
    CHECK(str(model.name(payload)) == "FMP payload");
    CHECK(model.bodySize(payload) == image.size());
    CHECK(model.tailSize(payload) == 0);
    CHECK(holds(str(model.info(payload)),
                "\nHeader version: 2\nImage type ID: 22222222-2222-2222-2222-222222222222\nImage index: 1\n"
                "Hardware instance: 7h\nMonotonic count: 5\nCertificate type: PKCS#7\n"
                "Signature: not verified, it can't be read\nFirmware version: 1234h (4660)\n"
                "Lowest supported version: 1000h (4096)"));
    CHECK(commonResult(model, IntegrityMechanisms::FmpSignature) == IntegrityResults::NotVerified);

    const UModelIndex imageItem = model.index(0, 0, payload);
    CHECK(model.type(imageItem) == Types::Image);
    CHECK(model.type(model.index(0, 0, imageItem)) == Types::Volume);
    CHECK(parser.getMessages().empty());
    CHECK(ParserInvariants(&model).verify(capsule).empty());
}

TEST_CASE(
    "The PKCS#7 signature of a payload covers its image and the monotonic count, and an invalid one is an error")
{
    // The test signatures sign a text and then a monotonic count of 1
    const std::string signedData = pkcs7SignedData();
    const std::string text = signedData.substr(0, signedData.size() - 8);
    for (int changed = 0; changed < 2; changed++) {
        CAPTURE(changed);
        std::string image = text;
        image[0] ^= (char)changed;
        const std::string certificate = authentication(pkcs7Type, pkcs7TestSignature(true), 1);
        const UByteArray capsule = toBytes(capsuleOf(payloadOf(2, certificate + image)));
        // The image is the signed text, which holds no firmware the parse could find
        TreeModel model;
        FfsParser parser(&model);
        (void)parser.parse(capsule);
        const UModelIndex payload = firstItem(model, Types::FmpPayload);
        REQUIRE(payload.isValid());
        const char* result = changed ? "invalid" : "valid";
        const UINT8 expected = changed ? IntegrityResults::Invalid : IntegrityResults::Valid;
        const std::string signer = "\nSigner: TestCert\nIssuer: TestSub\nRoot certificate: not in the signature\n";
        CHECK(holds(str(model.info(payload)), signer + "Signature: " + result));

        const std::vector<INTEGRITY_RECORD> integrity = integrityOf(model, payload);
        REQUIRE(integrity.size() == 2);
        CHECK(integrity[0].offset == model.base(payload) + model.headerSize(payload));
        CHECK(integrity[0].size == text.size());
        CHECK(integrity[1].offset == model.base(payload) + 40); // Behind the image header of version 2
        CHECK(integrity[1].size == 8);
        for (size_t i = 0; i < integrity.size(); i++) {
            CHECK(integrity[i].mechanism == IntegrityMechanisms::FmpSignature);
            CHECK(integrity[i].algorithm == TCG_HASH_ALGORITHM_ID_SHA256);
            CHECK(integrity[i].group == integrity[0].group);
            CHECK(integrity[i].result == expected);
        }
        CHECK((messagePosition(parser, CapsuleMessages::FmpSignatureInvalid) >= 0) == (changed == 1));
        CHECK(ParserInvariants(&model).verify(capsule).empty());
    }
}

TEST_CASE("The header of a payload ends where its image starts, whatever is in front of that")
{
    const std::string image = volumeImage();
    const std::string certificate = authentication(pkcs7Type);
    const std::string unknown = authentication("22222222222222222222222222222222");
    std::string otherType = certificate;
    put(otherType, 14, WIN_CERT_TYPE_EFI_GUID + 1, 2);
    std::string otherHeader = versionHeader();
    otherHeader.replace(0, 4, "MSS2");
    const struct {
        UINT32 version;
        std::string headers;
        size_t headerSize;
        const char* line;
    } cases[] = {
        { 2, std::string(), 40, "\nHardware instance: 7h" },
        { 3, std::string(), 48, "\nImage capsule support: 1h (authentication)" },
        { 2, certificate, 40 + certificate.size(), "it can't be read" },
        { 3, certificate, 48 + certificate.size(), "it can't be read" },
        { 2, versionHeader(), 40 + versionHeader().size(), "\nLowest supported version: 1000h (4096)" },
        { 2, unknown, 40, "\nHardware instance: 7h" },
        { 2, otherType, 40, "\nHardware instance: 7h" },
        { 2, otherHeader, 40, "\nHardware instance: 7h" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const UByteArray capsule = toBytes(capsuleOf(payloadOf(cases[i].version, cases[i].headers + image)));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(capsule) == U_SUCCESS);
        const UModelIndex payload = firstItem(model, Types::FmpPayload);
        REQUIRE(payload.isValid());
        CHECK(model.headerSize(payload) == cases[i].headerSize);
        const std::string info = str(model.info(payload));
        CHECK(holds(info, cases[i].line));
        CHECK(holds(info, "Certificate type") == (cases[i].headers == certificate));
        CHECK(holds(info, "Firmware version") == (cases[i].headers == versionHeader()));
        CHECK(firstItem(model, Types::Volume).isValid());
        CHECK(ParserInvariants(&model).verify(capsule).empty());
    }
}

TEST_CASE("The hardware instance of a payload has a line only if it is set")
{
    std::string capsule = capsuleOf(payloadOf(2, volumeImage()));
    put(capsule, TEST_CAPSULE_HEADER_SIZE + TEST_LIST_SIZE + 32, 0, 8);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(capsule)) == U_SUCCESS);
    CHECK_FALSE(holds(str(model.info(firstItem(model, Types::FmpPayload))), "Hardware instance"));
}

TEST_CASE("Vendor code is the tail of the payload, and data behind it is padding")
{
    const std::string image = volumeImage();
    const UByteArray capsule = toBytes(capsuleOf(payloadOf(2, image, "vendor")) + "behind");
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(capsule) == U_SUCCESS);
    const UModelIndex capsuleItem = firstItem(model, Types::Capsule);
    REQUIRE(model.rowCount(capsuleItem) == 2);
    const UModelIndex payload = model.index(0, 0, capsuleItem);
    CHECK(model.bodySize(payload) == image.size());
    CHECK(model.tailSize(payload) == 6);
    CHECK(holds(str(model.info(payload)), "\nVendor code size: 6h (6)"));
    const UModelIndex behind = model.index(1, 0, capsuleItem);
    CHECK(model.type(behind) == Types::Padding);
    CHECK(model.bodySize(behind) == 6);
    CHECK(ParserInvariants(&model).verify(capsule).empty());
}

TEST_CASE("A capsule of another shape is parsed as an image, with a warning")
{
    const std::string payload = payloadOf(2, volumeImage());
    std::string capsules[4] = { capsuleOf(payload, 1, 1), capsuleOf(payload, 0, 2), capsuleOf(payload, 0, 0),
                                capsuleOf(payload) };
    put(capsules[3], TEST_CAPSULE_HEADER_SIZE, 2, 4); // Version of the list
    for (int i = 0; i < 4; i++) {
        CAPTURE(i);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(capsules[i])) == U_SUCCESS);
        CHECK_FALSE(firstItem(model, Types::FmpPayload).isValid());
        CHECK(firstItem(model, Types::Volume).isValid());
        CHECK(messageLevel(parser, "FMP capsule") == MessageLevels::Warning);
        CHECK(messagePosition(parser, CapsuleMessages::FmpKindUnsupported) >= 0);
        CHECK(ParserInvariants(&model).verify(toBytes(capsules[i])).empty());
    }
}

TEST_CASE("A payload that doesn't fit in the capsule is an error")
{
    const size_t payload = TEST_CAPSULE_HEADER_SIZE + TEST_LIST_SIZE;
    const struct {
        size_t offset;
        UINT64 value;
        size_t size;
    } cases[] = {
        { TEST_CAPSULE_HEADER_SIZE + 8, TEST_LIST_SIZE - 1, 8 }, // Offset of the payload
        { TEST_CAPSULE_HEADER_SIZE + 8, 0x10000, 8 },
        { TEST_CAPSULE_HEADER_SIZE + 8, 0xFFFFFFFFFFFFFFF0ULL, 8 },
        { TEST_CAPSULE_HEADER_SIZE + 8, 0x100000000ULL + TEST_LIST_SIZE, 8 },
        { TEST_CAPSULE_HEADER_SIZE + 8, 0x1028, 8 }, // Too close to the end for its header
        { payload + 24, 0x1001, 4 },                 // Size of the image
        { payload + 24, 0xFFFFFFFF, 4 },
        { payload + 28, 1, 4 }, // Size of the vendor code
        { payload + 28, 0xFFFFFFFF, 4 },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string capsule = capsuleOf(payloadOf(2, volumeImage()));
        put(capsule, cases[i].offset, cases[i].value, cases[i].size);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(capsule)) == U_SUCCESS);
        CHECK_FALSE(firstItem(model, Types::FmpPayload).isValid());
        CHECK(firstItem(model, Types::Volume).isValid());
        CHECK(messageLevel(parser, "FMP capsule") == MessageLevels::Error);
        CHECK(messagePosition(parser, CapsuleMessages::FmpPayloadInvalid) >= 0);
        CHECK(ParserInvariants(&model).verify(toBytes(capsule)).empty());
    }
}

TEST_CASE("A payload whose header has another version is parsed as an image, with a warning")
{
    const UINT32 versions[] = { 0, 1, 4 };
    for (int i = 0; i < 3; i++) {
        CAPTURE(i);
        std::string capsule = capsuleOf(payloadOf(2, volumeImage()));
        put(capsule, TEST_CAPSULE_HEADER_SIZE + TEST_LIST_SIZE, versions[i], 4);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(capsule)) == U_SUCCESS);
        CHECK_FALSE(firstItem(model, Types::FmpPayload).isValid());
        CHECK(messagePosition(parser, CapsuleMessages::FmpKindUnsupported) >= 0);
    }
}

TEST_CASE("Headers in front of the image that run past it belong to the image")
{
    std::string certificate = authentication(pkcs7Type);
    std::string version = versionHeader();
    put(certificate, 8, 0x10000, 4);
    put(version, 4, 0x10000, 4);
    std::string tooShort = versionHeader();
    put(tooShort, 4, 0x0F, 4);
    std::string shortCertificate = authentication(pkcs7Type);
    put(shortCertificate, 8, 0x17, 4);
    const std::string headers[] = { certificate, version, tooShort, shortCertificate };
    for (int i = 0; i < 4; i++) {
        CAPTURE(i);
        TreeModel model;
        FfsParser parser(&model);
        const UByteArray capsule = toBytes(capsuleOf(payloadOf(2, headers[i] + volumeImage())));
        REQUIRE(parser.parse(capsule) == U_SUCCESS);
        CHECK(model.headerSize(firstItem(model, Types::FmpPayload)) == 40);
        CHECK(ParserInvariants(&model).verify(capsule).empty());
    }
}

TEST_SUITE_END();

}
