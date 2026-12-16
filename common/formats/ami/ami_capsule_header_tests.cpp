/* ami_capsule_header_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the parser of the copy of the Aptio capsule header.
 */

#include <cstdio>
#include <string>
#include <utility>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffs.h"
#include "../../ffsparser.h"
#include "../../keydatabase.h"
#include "../../parserinvariants.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "../../utility.h"
#include "ami_capsule_header.h"
#include "ami_rom_layout.h"

namespace {

TEST_SUITE_BEGIN("ami_capsule_header");

static const size_t COPY_SIZE = 0x800;
static const size_t LAYOUT_OFFSET = 0x458; // Right after a certificate with both key blocks
static const size_t SIGNING_KEY = 0x48;    // The modulus in the first key block
static const size_t ROOT_KEY = 0x258;      // The modulus in the second key block

static std::string area(const UINT32 address, const UINT32 size, const UINT32 type)
{
    std::string bytes(sizeof(AMI_ROM_AREA), '\0');
    put(bytes, offsetof(AMI_ROM_AREA, Address), address, 8);
    put(bytes, offsetof(AMI_ROM_AREA, Offset), address & 0xFFFFF, 4);
    put(bytes, offsetof(AMI_ROM_AREA, Size), size, 4);
    put(bytes, offsetof(AMI_ROM_AREA, Type), type, 4);
    put(bytes, offsetof(AMI_ROM_AREA, Attributes), 0x20A, 4);
    return bytes;
}

// A copy with an RSA2048/SHA256 certificate whose keys are made of the bytes given, and a map of two areas
static std::string capsuleHeader(const char signingKey, const char rootKey)
{
    std::string header(COPY_SIZE, '\0');
    header.replace(0, sizeof(EFI_GUID), APTIO_SIGNED_CAPSULE_GUID.constData(), sizeof(EFI_GUID));
    put(header, offsetof(EFI_CAPSULE_HEADER, HeaderSize), COPY_SIZE, 4);
    put(header, offsetof(EFI_CAPSULE_HEADER, Flags), 0x10008, 4);
    put(header, offsetof(EFI_CAPSULE_HEADER, CapsuleImageSize), COPY_SIZE + 0x100000, 4);
    put(header, offsetof(APTIO_CAPSULE_HEADER, RomImageOffset), COPY_SIZE, 2);
    put(header, offsetof(APTIO_CAPSULE_HEADER, RomLayoutOffset), LAYOUT_OFFSET, 2);
    const size_t certificate = sizeof(APTIO_CAPSULE_HEADER);
    put(header, certificate, LAYOUT_OFFSET - certificate, 4);
    put(header, certificate + offsetof(WIN_CERTIFICATE, Revision), 0x200, 2);
    put(header, certificate + offsetof(WIN_CERTIFICATE, CertificateType), 0xEF1, 2);
    header.replace(certificate + sizeof(WIN_CERTIFICATE), sizeof(EFI_GUID),
                   EFI_CERT_TYPE_RSA2048_SHA256_GUID.constData(), sizeof(EFI_GUID));
    header.replace(SIGNING_KEY, 0x100, std::string(0x100, signingKey));
    header.replace(ROOT_KEY, 0x100, std::string(0x100, rootKey));
    const std::string map = area(0xFFF00000, 0x100000, AMI_ROM_AREA_VOLUME)
        + area(0xFFE00000, 0x20000, AMI_ROM_AREA_DATA)
        + std::string(sizeof(AMI_ROM_AREA), '\0');
    header.replace(LAYOUT_OFFSET, map.size(), map);
    return header;
}

// A volume with a section of the GUID that holds the data
static UByteArray sectionImage(const UByteArray & guid, const std::string & data)
{
    const std::string subtype(guid.constData(), sizeof(EFI_GUID));
    const std::string section = ffsSection(EFI_SECTION_FREEFORM_SUBTYPE_GUID, subtype + data);
    return toBytes(ffsVolume({ ffsFile(0x31, EFI_FV_FILETYPE_FREEFORM, section) }, 0x1000));
}

TEST_CASE("The copy of the Aptio capsule header shows its certificate, and its map as a ROM layout")
{
    const UByteArray image = sectionImage(AMI_CAPSULE_HEADER_SECTION_GUID, capsuleHeader('\x11', '\x22'));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(parser.getMessages().empty());
    CHECK(ParserInvariants(&model).verify(image).empty());
    const UModelIndex index = firstItem(model, Types::AptioCapsuleHeader);
    REQUIRE(index.isValid());
    CHECK(str(model.name(index)) == "AMI Aptio capsule header");
    CHECK(str(model.info(index))
              .find("\nCapsule GUID: 4A3CA68B-7723-48FB-803D-578CC1FEC44D\nCapsule image size: 100800h (1050624)"
                    "\nFlags: 00010008h\nCertificate type: RSA2048/SHA256")
          != std::string::npos);
    CHECK(model.headerSize(index) == LAYOUT_OFFSET);
    CHECK(model.bodySize(index) == COPY_SIZE - LAYOUT_OFFSET);

    // The map, and the space behind it, which move with the copy
    REQUIRE(model.rowCount(index) == 2);
    const UModelIndex layout = model.index(0, 0, index);
    CHECK(model.type(layout) == Types::AmiRomLayout);
    CHECK(model.rowCount(layout) == 2);
    CHECK(model.type(model.index(1, 0, index)) == Types::Padding);
    CHECK_FALSE(model.fixed(model.index(1, 0, index)));
    CHECK_FALSE(model.fixed(model.parent(index)));
}

TEST_CASE("A copy without a signature or a map shows what it has")
{
    std::string noCertificate = capsuleHeader('\x11', '\x22');
    noCertificate.replace(sizeof(APTIO_CAPSULE_HEADER), LAYOUT_OFFSET - sizeof(APTIO_CAPSULE_HEADER),
                          LAYOUT_OFFSET - sizeof(APTIO_CAPSULE_HEADER), '\0');
    std::string noMap = noCertificate;
    put(noMap, offsetof(APTIO_CAPSULE_HEADER, RomLayoutOffset), 0, 2);
    noMap.replace(LAYOUT_OFFSET, COPY_SIZE - LAYOUT_OFFSET, COPY_SIZE - LAYOUT_OFFSET, '\0');
    // Some have the certificate's header and the GUIDs of the hashes with zeros behind them, and a map with one
    // empty area
    std::string emptyCertificate = capsuleHeader('\0', '\0');
    const size_t hashType = sizeof(APTIO_CAPSULE_HEADER) + sizeof(WIN_CERTIFICATE_UEFI_GUID);
    emptyCertificate.replace(hashType, sizeof(EFI_GUID), EFI_HASH_ALGORITHM_SHA256_GUID.constData(),
                             sizeof(EFI_GUID));
    emptyCertificate.replace(LAYOUT_OFFSET, COPY_SIZE - LAYOUT_OFFSET, COPY_SIZE - LAYOUT_OFFSET, '\0');
    put(emptyCertificate, LAYOUT_OFFSET + offsetof(AMI_ROM_AREA, Address), 0xAA55, 8);
    std::string unknownArea = noCertificate;
    put(unknownArea, LAYOUT_OFFSET + offsetof(AMI_ROM_AREA, Type), 2, 4);
    const struct {
        std::string data;
        const char* certificate;
        size_t headerSize;
        int children;
    } cases[] = {
        { noCertificate, "\nCertificate: not set", LAYOUT_OFFSET, 2 },
        { noMap, "\nCertificate: not set", sizeof(APTIO_CAPSULE_HEADER), 0 },
        { emptyCertificate, "\nCertificate type: RSA2048/SHA256\nSignature: not set", LAYOUT_OFFSET, 2 },
        { unknownArea, "\nCertificate: not set", LAYOUT_OFFSET, 0 },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const UByteArray image = sectionImage(AMI_CAPSULE_HEADER_SECTION_GUID, cases[i].data);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(parser.getMessages().empty());
        CHECK(ParserInvariants(&model).verify(image).empty());
        const UModelIndex index = firstItem(model, Types::AptioCapsuleHeader);
        REQUIRE(index.isValid());
        CHECK(str(model.info(index)).find(cases[i].certificate) != std::string::npos);
        CHECK(model.headerSize(index) == cases[i].headerSize);
        CHECK(model.rowCount(index) == cases[i].children);
    }
}

TEST_CASE("Only a signed Aptio capsule header whose map lies in the section is shown as a copy")
{
    const std::string copy = capsuleHeader('\x11', '\x22');
    std::string unsignedCapsule = copy;
    unsignedCapsule.replace(0, sizeof(EFI_GUID), APTIO_UNSIGNED_CAPSULE_GUID.constData(), sizeof(EFI_GUID));
    std::string mapBehind = copy;
    put(mapBehind, offsetof(APTIO_CAPSULE_HEADER, RomLayoutOffset), COPY_SIZE + 1, 2);
    std::string mapInHeader = copy;
    put(mapInHeader, offsetof(APTIO_CAPSULE_HEADER, RomLayoutOffset), sizeof(APTIO_CAPSULE_HEADER) - 1, 2);
    const struct {
        UByteArray guid;
        std::string data;
        int copies;
    } cases[] = {
        { AMI_CAPSULE_HEADER_SECTION_GUID, copy, 1 },
        { UByteArray(sizeof(EFI_GUID), '\x33'), copy, 0 },
        { AMI_CAPSULE_HEADER_SECTION_GUID, unsignedCapsule, 0 },
        { AMI_CAPSULE_HEADER_SECTION_GUID, mapBehind, 0 },
        { AMI_CAPSULE_HEADER_SECTION_GUID, mapInHeader, 0 },
        { AMI_CAPSULE_HEADER_SECTION_GUID, copy.substr(0, sizeof(APTIO_CAPSULE_HEADER) - 1), 0 },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const UByteArray image = sectionImage(cases[i].guid, cases[i].data);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(countItems(model, Types::AptioCapsuleHeader) == cases[i].copies);
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("A leaked signing or root key in the copy is reported")
{
    const char path[] = "ami_capsule_header_tests.pem";
    std::vector<std::pair<UString, UByteArray>> leaked;
    std::vector<UINT8> key(0x100, 0x11);
    leaked.push_back(std::make_pair(UString("Test key, not secret"), rsa2048PublicKeyPem(key.data())));
    REQUIRE(keyDatabaseExportToFile(path, leaked) == U_SUCCESS);
    initKeyDatabase(path);
    std::remove(path);

    const struct {
        char signingKey;
        char rootKey;
        const char* message;
        const char* info;
    } cases[] = {
        { '\x11', '\x22',
          "Aptio capsule header copy is signed with a leaked key (Test key, not secret), anyone can sign a "
          "modified image",
          "\nSigning key is leaked: Test key" },
        { '\x22', '\x11',
          "Aptio capsule header copy holds a leaked root key (Test key, not secret), anyone can sign capsules for "
          "firmware that trusts it",
          "\nRoot key is leaked: Test key" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const UByteArray image =
            sectionImage(AMI_CAPSULE_HEADER_SECTION_GUID, capsuleHeader(cases[i].signingKey, cases[i].rootKey));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(parser.getMessages().size() == 1);
        CHECK(messageLevel(parser, cases[i].message) == MessageLevels::Warning);
        const UModelIndex index = firstItem(model, Types::AptioCapsuleHeader);
        REQUIRE(index.isValid());
        CHECK(str(model.info(index)).find(cases[i].info) != std::string::npos);
    }
    initKeyDatabase(path); // Which is gone, so that the other tests have no leaked keys
}

TEST_SUITE_END();

}
