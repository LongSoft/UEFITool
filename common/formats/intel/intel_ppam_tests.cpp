/* intel_ppam_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the parser of Intel's PPAM modules and their manifests.
 */

#include <string>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffsparser.h"
#include "../../parserinvariants.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "../uefi/uefi_file.h"
#include "../uefi/uefi_section.h"
#include "intel_ppam.h"

namespace {

TEST_SUITE_BEGIN("intel_ppam");

static const UINT32 MODULE_VERSION = 0x637C8959;
static const size_t MODULE_SIZE = 0x1100;

static std::string guidOf(const UByteArray & guid)
{
    return std::string(guid.constData(), guid.size());
}

// A module of spec version 1.1: its two headers, then its code
static std::string module()
{
    std::string bytes(MODULE_SIZE, '\xCC');
    bytes.replace(0, 0x1000, std::string(0x1000, '\0'));
    put(bytes, 4, 1, 4);
    put(bytes, 8, 0x47, 4);
    put(bytes, 0x0C, 0x1000, 4);
    put(bytes, 0x10, 0x38, 4);
    put(bytes, 0x14, 0x1080, 4);
    put(bytes, 0x800, 1, 1);
    put(bytes, 0x801, 1, 1);
    put(bytes, 0x804, MODULE_SIZE, 4);
    put(bytes, 0x808, 0x4000, 4);
    put(bytes, 0x80C, 0x20000, 4);
    bytes.replace(0x820, 16, bytesOfHex("EF508FBAD62CB14DA8CCAAC6FE4B2D40"));
    put(bytes, 0x830, 0x57, 8);
    put(bytes, 0x838, 7, 8);
    bytes.replace(0x840, 16, guidOf(INTEL_PPAM_VENDOR_GUID));
    put(bytes, 0x850, 3, 4);
    put(bytes, 0x854, MODULE_VERSION, 4);
    return bytes;
}

// The manifest's fields, then its hashes of the module given; the SHA-384 hash only when asked for
static std::string manifest(const std::string & hashed, const bool withSha384)
{
    std::string bytes(0x30, '\0');
    bytes.replace(0, 13, INTEL_PPAM_MANIFEST_NAME);
    put(bytes, 0x0E, 1, 2);
    bytes.replace(0x10, 16, guidOf(INTEL_PPAM_VENDOR_GUID));
    put(bytes, 0x24, MODULE_VERSION, 4);
    put(bytes, 0x28, MODULE_VERSION, 4);
    put(bytes, 0x2C, INTEL_PPAM_MANIFEST_PREPRODUCTION, 2);
    const std::string sha384 = withSha384 ? sha2(hashed, true) : std::string(48, '\0');
    return bytes + std::string(20, '\0') + sha2(hashed, false) + sha384 + std::string(32 + 64, '\0');
}

// The manifest with the header of a signed one, inside the test signature, which signed other data
static std::string signedManifest(const std::string & fields)
{
    const std::string signature = pkcs7SignatureHolding(fields);
    std::string header(12, '\0');
    put(header, 0, 1, 4);
    put(header, 4, header.size(), 4);
    put(header, 8, signature.size(), 4);
    return header + signature;
}

static std::string moduleFile(const std::string & bytes)
{
    return ffsFileWithGuid(guidOf(INTEL_PPAM_MODULE_FILE_GUID), EFI_FV_FILETYPE_FREEFORM,
                           ffsSection(EFI_SECTION_RAW, bytes));
}

static std::string manifestFile(const std::string & bytes)
{
    return ffsFileWithGuid(guidOf(INTEL_PPAM_MANIFEST_FILE_GUID), EFI_FV_FILETYPE_FREEFORM,
                           ffsSection(EFI_SECTION_RAW, bytes));
}

static bool holds(const std::string & text, const std::string & part)
{
    return text.find(part) != std::string::npos;
}

TEST_CASE("A PPAM module shows the fields of its two headers")
{
    const UByteArray image = toBytes(ffsVolume({ moduleFile(module()) }));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex item = firstItem(model, Types::PpamModule);
    REQUIRE(item.isValid());
    CHECK(str(model.name(item)) == "PPAM module");
    CHECK(str(itemTypeToUString(Types::PpamModule)) == "PPAM module");
    CHECK(model.headerSize(item) == INTEL_PPAM_HEADER_SIZE);
    CHECK(model.bodySize(item) == MODULE_SIZE - INTEL_PPAM_HEADER_SIZE);
    CHECK(holds(str(model.info(item)),
                "\nSpec version: 1.1\nVersion: 637C8959h\nVendor: Intel\n"
                "Identifier: BA8F50EF-2CD6-4DB1-A8CC-AAC6FE4B2D40\n"
                "Static image size: 1100h (4352)\nMemory per processor: 4000h (16384)\n"
                "Additional memory: 20000h (131072)\nEntry point offset: 1080h"));
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("A module whose size doesn't fit its section, or that is shorter than its headers, isn't a PPAM module")
{
    std::string tooLarge = module();
    put(tooLarge, 0x804, MODULE_SIZE + 1, 4);
    std::string tooSmall = module();
    put(tooSmall, 0x804, INTEL_PPAM_HEADER_SIZE - 1, 4);
    const std::string cutShort = module().substr(0, INTEL_PPAM_HEADER_SIZE - 1);
    const std::string samples[] = { tooLarge, tooSmall, cutShort };
    for (size_t i = 0; i < 3; i++) {
        CAPTURE(i);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(ffsVolume({ moduleFile(samples[i]) }))) == U_SUCCESS);
        CHECK_FALSE(firstItem(model, Types::PpamModule).isValid());
    }
}

TEST_CASE("A module smaller than its section leaves the rest as padding")
{
    const std::string bytes = module() + std::string(0x20, '\xAB');
    const UByteArray image = toBytes(ffsVolume({ moduleFile(bytes) }));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex item = firstItem(model, Types::PpamModule);
    REQUIRE(item.isValid());
    CHECK(model.headerSize(item) + model.bodySize(item) == MODULE_SIZE);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("The brute-force search looks for items in the code of a PPAM module")
{
    std::string bytes = module().substr(0, INTEL_PPAM_HEADER_SIZE) + std::string(0x1000, '\0') + peWithSection();
    put(bytes, 0x804, bytes.size(), 4);
    const UByteArray image = toBytes(ffsVolume({ moduleFile(bytes) }));
    TreeModel model;
    FfsParser parser(&model);
    parser.setBruteForce(true);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex item = firstItem(model, Types::PpamModule);
    REQUIRE(item.isValid());
    CHECK(firstItem(model, Types::ExecutableImage, item).isValid());
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("An unsigned PPAM manifest shows its fields, and its hashes of the module in its volume are valid")
{
    const std::string moduleBytes = module();
    const UByteArray image =
        toBytes(ffsVolume({ moduleFile(moduleBytes), manifestFile(manifest(moduleBytes, true)) }));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex item = firstItem(model, Types::PpamManifest);
    REQUIRE(item.isValid());
    CHECK(str(model.name(item)) == "PPAM manifest");
    CHECK(model.subtype(item) == Subtypes::UnsignedPpamManifest);
    CHECK(str(itemSubtypeToUString(Types::PpamManifest, model.subtype(item))) == "Unsigned");
    CHECK(model.headerSize(item) == sizeof(INTEL_PPAM_MANIFEST_HEADER));
    CHECK(model.bodySize(item) == sizeof(INTEL_PPAM_MANIFEST_HASHES));
    CHECK(holds(str(model.info(item)),
                "\nManifest version: 1\nVendor: Intel\nPPAM ID: 0\nPPAM version: 637C8959h\nSVN: 637C8959h\n"
                "Flags: 0001h (preproduction)\n"));
    CHECK(holds(str(model.info(item)), "\nModule SHA-256: valid\nModule SHA-384: valid"));
    CHECK_FALSE(holds(str(model.info(item)), "Signature"));
    CHECK(holds(str(parser.getSecurityInfo()), "Intel PPAM manifest found at base "));
    CHECK(parser.getMessages().empty());
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("A PPAM manifest without a SHA-384 hash has only its SHA-256 hash verified")
{
    const std::string moduleBytes = module();
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(
        parser.parse(toBytes(ffsVolume({ manifestFile(manifest(moduleBytes, false)), moduleFile(moduleBytes) })))
        == U_SUCCESS);
    const std::string info = str(model.info(firstItem(model, Types::PpamManifest)));
    CHECK(holds(info, "\nModule SHA-256: valid"));
    CHECK_FALSE(holds(info, "SHA-384"));
}

TEST_CASE("A PPAM manifest with the hashes of another module has invalid hashes, and says so")
{
    std::string changed = module();
    changed[0x1010] = '\x90';
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(ffsVolume({ moduleFile(changed), manifestFile(manifest(module(), true)) })))
            == U_SUCCESS);
    const UModelIndex item = firstItem(model, Types::PpamManifest);
    const std::string info = str(model.info(item));
    CHECK(holds(info, "\nModule SHA-256: invalid\n"));
    CHECK(holds(info, "\nModule SHA-384: invalid\n"));
    CHECK(holds(info, "Computed hash: "));
    CHECK(countMessages(parser, "PPAM module has an invalid hash in its manifest", item) == 1);
    // Vendors ship a newer module with the manifest of an older one, so this is no proof of damage
    CHECK(messageLevel(parser, "PPAM module has an invalid hash in its manifest") == MessageLevels::Warning);
    CHECK(messagePosition(parser, PpamMessages::ModuleHashInvalid) >= 0);
}

TEST_CASE("A PPAM manifest without one module in its volume isn't verified")
{
    const std::string moduleBytes = module();
    const std::string manifestBytes = manifest(moduleBytes, false);
    const struct {
        std::vector<std::string> files;
        const char* line;
    } cases[] = {
        { { manifestFile(manifestBytes) }, "Module hash: not verified, its volume has no module" },
        { { moduleFile(moduleBytes), moduleFile(moduleBytes), manifestFile(manifestBytes) },
          "Module hash: not verified, its volume has several modules" },
    };
    for (size_t i = 0; i < 2; i++) {
        CAPTURE(i);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(ffsVolume(cases[i].files))) == U_SUCCESS);
        const std::string info = str(model.info(firstItem(model, Types::PpamManifest)));
        CHECK(holds(info, cases[i].line));
        CHECK_FALSE(holds(info, "SHA-256"));
    }
}

TEST_CASE("A signed PPAM manifest shows the manifest its signature holds, and the signature of other data is "
          "invalid")
{
    const std::string moduleBytes = module();
    const std::string fields = manifest(moduleBytes, false);
    const std::string bytes = signedManifest(fields);
    const UByteArray image = toBytes(ffsVolume({ moduleFile(moduleBytes), manifestFile(bytes) }));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex item = firstItem(model, Types::PpamManifest);
    REQUIRE(item.isValid());
    CHECK(model.subtype(item) == Subtypes::SignedPpamManifest);
    CHECK(str(itemSubtypeToUString(Types::PpamManifest, model.subtype(item))) == "Signed");
    CHECK(model.headerSize(item) == sizeof(INTEL_PPAM_SIGNED_MANIFEST_HEADER));
    CHECK(model.bodySize(item) == bytes.size() - sizeof(INTEL_PPAM_SIGNED_MANIFEST_HEADER));
    const std::string info = str(model.info(item));
    CHECK(holds(info, "\nManifest version: 1\nVendor: Intel\nPPAM ID: 0\nPPAM version: 637C8959h\n"));
    CHECK(holds(info,
                "\nSigner: TestCert\nIssuer: TestSub\nRoot certificate: not in the signature\n"
                "Signature: invalid\nModule SHA-256: valid"));
    CHECK(countMessages(parser, "PPAM manifest signature is invalid", item) == 1);
    CHECK(messageLevel(parser, "PPAM manifest signature is invalid") == MessageLevels::Error);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("A PPAM manifest signed with a key that its name says is a debug key gets a warning")
{
    const std::string moduleBytes = module();
    const std::string signedBytes = signedManifest(manifest(moduleBytes, false));
    // The test certificate's own name, and one of the same length that says it is a debug key
    const std::string names[] = { "TestCert", "DebugKey" };
    for (size_t i = 0; i < 2; i++) {
        CAPTURE(i);
        std::string bytes = signedBytes;
        const size_t at = bytes.find("TestCert");
        REQUIRE(at != std::string::npos);
        bytes.replace(at, names[i].size(), names[i]);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(ffsVolume({ moduleFile(moduleBytes), manifestFile(bytes) }))) == U_SUCCESS);
        const UModelIndex item = firstItem(model, Types::PpamManifest);
        CHECK(holds(str(model.info(item)), "\nSigner: " + names[i] + "\n"));
        CHECK(countMessages(parser, "PPAM manifest is signed with a debug key", item) == i);
        if (i == 1) {
            CHECK(messageLevel(parser, "PPAM manifest is signed with a debug key") == MessageLevels::Warning);
            CHECK(messagePosition(parser, PpamMessages::DebugSigned) >= 0);
        }
    }
}

TEST_CASE("A manifest file without a manifest, signed or not, holds no PPAM manifest")
{
    std::string misnamed = manifest(module(), false);
    misnamed[0] = 'Q';
    std::string otherVersion = signedManifest(manifest(module(), false));
    put(otherVersion, 0, 2, 4);
    const std::string samples[] = { misnamed, signedManifest(misnamed), otherVersion,
                                    manifest(module(), false).substr(0, 0xF3) };
    for (size_t i = 0; i < 4; i++) {
        CAPTURE(i);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(ffsVolume({ manifestFile(samples[i]) }))) == U_SUCCESS);
        CHECK_FALSE(firstItem(model, Types::PpamManifest).isValid());
    }
}

TEST_SUITE_END();

}
