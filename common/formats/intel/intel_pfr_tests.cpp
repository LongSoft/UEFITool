/* intel_pfr_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the parser of Intel's signed firmware resilience blocks.
 */

#include <cstddef>
#include <string>
#include <utility>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../crypto/sha2.h"
#include "../../ffsparser.h"
#include "../../messages.h"
#include "../../parsercontext.h"
#include "../../parserinvariants.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "../../utility.h"
#include "../uefi/uefi_file.h"
#include "intel_boot_guard.h"
#include "intel_pfr.h"

namespace {

TEST_SUITE_BEGIN("intel_pfr");

TEST_CASE("Intel's signed firmware resilience blocks are items with their content as the subtype")
{
    const std::string volume = ffsVolume(std::vector<std::string>(), 0x1000);
    const std::string platform = std::string("\x1D\xCE\xB3\x02\x03\x00\x02\x21", 8) + std::string(0xF8, '\xFF');
    const std::string volumes =
        std::string("\xD4\xC2\xE7\xA8\x00\x00\x01\x00\x00\x00\x02\x00", 12) + std::string(0xF4, '\xFF');
    const struct {
        std::string block;
        const char* subtype;
        const char* info;
    } cases[] = {
        { pfrBlock(1, platform), "Platform firmware manifest",
          "Content: Platform firmware manifest\nContent type: 1h\n"
          "Content SHA-256 hash: not set\nContent SHA-384 hash: valid\n"
          "SVN: 3\nRevision: 2.33" },
        { pfrBlock(1, volumes), "Firmware volume manifest",
          "Content: Firmware volume manifest\nContent type: 1h\n"
          "Content SHA-256 hash: not set\nContent SHA-384 hash: valid\n"
          "SVN: 0\nRevision: 1.0\n"
          "Volume type: 2h" },
        { pfrBlock(6, std::string(0x100, 'a')), "Attestation firmware manifest",
          "Content: Attestation firmware manifest\nContent type: 6h\n"
          "Content SHA-256 hash: not set\nContent SHA-384 hash: valid" },
        // An update capsule holds pages of the flash, so the volume in this one isn't parsed
        { pfrBlock(2, volume), "PCH update capsule",
          "Content: PCH update capsule\nContent type: 2h\n"
          "Content SHA-256 hash: not set\nContent SHA-384 hash: valid" },
        // Blocks of other types hold other firmware
        { pfrBlock(0, volume), "Controller update capsule",
          "Content: Controller update capsule\nContent type: 0h\n"
          "Content SHA-256 hash: not set\nContent SHA-384 hash: valid" },
        { pfrBlock(3, std::string(0x100, 'a')), "BMC firmware manifest", "Content: BMC firmware manifest\n" },
        { pfrBlock(4, std::string(0x100, 'a')), "BMC update capsule", "Content: BMC update capsule\n" },
        { pfrBlock(5, std::string(0x100, 'a')), "Unknown",
          "Content type: 5h\nContent SHA-256 hash: not set\nContent SHA-384 hash: valid" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const UByteArray image = toBytes(std::string(0x40, '\xFF') + cases[i].block + std::string(0x40, '\xFF'));
        TreeModel model;
        FfsParser parser(&model);
        (void)parser.parse(image);
        CHECK(ParserInvariants(&model).verify(image).empty());
        const UModelIndex block = firstItem(model, Types::PfrBlock);
        REQUIRE(block.isValid());
        CHECK(model.offset(block) == 0x40);
        const int headerSize = i < 2 ? 0x420 : 0x400;
        CHECK(model.headerSize(block) == headerSize);
        CHECK(model.fullSize(block) == cases[i].block.size());
        CHECK(str(model.name(block)) == "Intel PFR block");
        CHECK(str(itemSubtypeToUString(Types::PfrBlock, model.subtype(block))) == cases[i].subtype);
        CHECK(str(model.text(block)) == "");
        CHECK(str(model.info(block)).find(cases[i].info) != std::string::npos);
        const int volumeCount = i == 4 ? 1 : 0;
        CHECK(countItems(model, Types::Volume) == volumeCount);
    }

    // A manifest of nothing but ranges, of which the first ones are read
    {
        const std::string range = std::string("\x01\x03", 2) + std::string(0xE, '\0');
        std::string content = platform.substr(0, 0x20);
        for (int i = 0; i < 300; i++)
            content += range;
        TreeModel model;
        FfsParser parser(&model);
        (void)parser.parse(toBytes(std::string(0x40, '\xFF') + pfrBlock(1, content)));
        const UModelIndex block = firstItem(model, Types::PfrBlock);
        REQUIRE(block.isValid());
        CHECK(str(model.info(block)).find("Range count: 256\n") != std::string::npos);
    }

    // Changed content fails the check, and a first tag alone, or a block running past the data, is no block
    std::string changed = cases[0].block;
    changed[0x4F0] = 'b';
    std::string untagged = cases[0].block;
    untagged[0x80]++;
    const std::string others[] = { changed, untagged, cases[0].block.substr(0, 0x4F0) };
    for (size_t i = 0; i < 3; i++) {
        CAPTURE(i);
        TreeModel model;
        FfsParser parser(&model);
        (void)parser.parse(toBytes(std::string(0x40, '\xFF') + others[i]));
        const UModelIndex block = firstItem(model, Types::PfrBlock);
        REQUIRE(block.isValid() == (i == 0));
        if (i == 0)
            CHECK(str(model.info(block)).find("Content SHA-384 hash: invalid") != std::string::npos);
    }
}

// What the certificate of a device has to say about it: the extension of TCG's DICE with its vendor, model,
// version, security version, layer and the SHA-384 hash of its firmware
static const std::string deviceFirmwareHash(48, '\x5A');

static std::string deviceCertificateInfo()
{
    return bytesOfHex("0606678105050401"
                      "0101FF"
                      "047D"
                      "307B"
                      "3079"
                      "8004")
        + "ACME"
        + bytesOfHex("8107")
        + "Model 1"
        + bytesOfHex("8210")
        + "0123456789ABCDEF"
        + bytesOfHex("830103"
                     "840101"
                     "A63F"
                     "303D"
                     "0609608648016503040202"
                     "0430")
        + deviceFirmwareHash
        + bytesOfHex("890F")
        + "Firmware Digest";
}

static std::string pfrMeasurement(const UINT8 index, const UINT8 kind, const std::string & value,
                                  const UINT8 possible = 1)
{
    std::string measurement(8, '\0');
    put(measurement, 0, possible, 1);
    put(measurement, 4, index, 1);
    put(measurement, 5, kind, 1);
    put(measurement, 6, value.size() / possible, 2);
    return measurement + value;
}

// The manifest of a device with a 384-bit key: its fields, the data of its certificate and its measurements
static std::string attestationManifest(const std::string & certificate,
                                       const std::vector<std::string> & measurements)
{
    std::string manifest(0xBC, '\0');
    put(manifest, 0x2E, 2, 1);          // Bus
    put(manifest, 0x2F, 0x10, 1);       // Address
    put(manifest, 0x30, 6, 1);          // I3C
    put(manifest, 0x38, 0x08F07B47, 4); // Curve
    put(manifest, 0xBA, certificate.size(), 2);
    manifest += certificate;
    std::string count(4, '\0');
    put(count, 0, measurements.size(), 1);
    manifest += count;
    for (size_t i = 0; i < measurements.size(); i++)
        manifest += measurements[i];
    return manifest + std::string(0x40, '\xFF');
}

TEST_CASE("Each measurement in a firmware resilience attestation manifest is an item")
{
    const std::string hash(48, '\xA1');
    const std::string raw(32, '\xB2');
    std::vector<std::string> measurements;
    measurements.push_back(pfrMeasurement(1, 0x01, hash));
    measurements.push_back(pfrMeasurement(4, 0x83, raw));
    measurements.push_back(pfrMeasurement(5, 0x00, hash + std::string(48, '\xC3'), 2));
    measurements.push_back(pfrMeasurement(0xFF, 0x84, deviceCertificateInfo()));
    measurements.push_back(pfrMeasurement(6, 0x7E, std::string(0x50, '\xD4')));
    const struct {
        const char* name;
        std::string info;
    } items[] = {
        { "Mutable firmware", "Index: 1h\nKind: 1h (hash)\nValue size: 30h (48)\nValue: " + str(hexBytes(hash)) },
        { "Firmware configuration",
          "Index: 4h\nKind: 83h (raw data)\nValue size: 20h (32)\nValue: " + str(hexBytes(raw)) },
        { "Immutable ROM",
          "Index: 5h\nKind: 0h (hash)\nValue size: 30h (48)\nValue: "
              + str(hexBytes(hash))
              + "\nValue: "
              + str(hexBytes(std::string(48, '\xC3'))) },
        { "Measurement manifest",
          "Index: FFh\nKind: 84h (raw data)\nValue size: 8Ah (138)\nVendor: ACME\nModel: Model 1\n"
          "Version: 0123456789ABCDEF\nFirmware SVN: 3\nFirmware SHA-384 hash: "
              + str(hexBytes(deviceFirmwareHash)) },
        // A value of a kind nobody has defined, too long to show
        { "Unknown measurement", "Index: 6h\nKind: 7Eh (hash)\nValue size: 50h (80)" },
    };
    const std::string certificate = deviceCertificateInfo();
    const std::string manifest = attestationManifest(certificate, measurements);
    const UByteArray image = toBytes(std::string(0x40, '\xFF') + pfrBlock(6, manifest));
    TreeModel model;
    FfsParser parser(&model);
    (void)parser.parse(image);
    CHECK(ParserInvariants(&model).verify(image).empty());
    const UModelIndex block = firstItem(model, Types::PfrBlock);
    REQUIRE(block.isValid());
    CHECK(model.headerSize(block) == 0x400 + 0xBC + certificate.size() + 4);
    CHECK(str(model.info(block))
              .find("Content: Attestation firmware manifest\nContent type: 6h\n"
                    "Content SHA-256 hash: not set\nContent SHA-384 hash: valid\n"
                    "Bus: 2\n"
                    "Device address: 10h\nConnection: 6h (I3C)\nKey curve: P-384\nVendor: ACME\nModel: Model 1\n"
                    "Version: 0123456789ABCDEF\nFirmware SVN: 3\nFirmware SHA-384 hash: "
                    + str(hexBytes(deviceFirmwareHash))
                    + "\nMeasurement count: 5")
          != std::string::npos);
    const int count = sizeof(items) / sizeof(items[0]);
    REQUIRE(model.rowCount(block) == count + 1);
    for (int i = 0; i < count; i++) {
        CAPTURE(i);
        const UModelIndex item = model.index(i, 0, block);
        CHECK(str(itemTypeToUString(model.type(item))) == "PFR block entry");
        CHECK(str(itemSubtypeToUString(model.type(item), model.subtype(item))) == "Measurement");
        CHECK(str(model.name(item)) == items[i].name);
        CHECK(str(model.text(item)) == "");
        CHECK(model.headerSize(item) == 8);
        CHECK(model.bodySize(item) == measurements[i].size() - 8);
        CHECK(str(model.info(item)).find(items[i].info) != std::string::npos);
    }
    CHECK(model.type(model.index(count, 0, block)) == Types::Padding);
}

TEST_CASE("A firmware resilience attestation manifest whose fields don't fit isn't split")
{
    const std::vector<std::string> one(1, pfrMeasurement(1, 1, std::string(48, 'a')));
    const std::string certificate = deviceCertificateInfo();
    const std::string valid = attestationManifest(certificate, one);
    const size_t measurement = 0xBC + certificate.size() + 4;
    std::string cases[7];
    for (int i = 0; i < 7; i++)
        cases[i] = valid;
    put(cases[0], 0x38, 0xC7B88C74, 4);        // A curve whose key has another size
    put(cases[1], 0xBA, 0xFFFF, 2);            // Certificate data past the end
    put(cases[2], measurement - 4, 2, 1);      // More measurements than there are
    put(cases[3], measurement + 6, 0xFFFF, 2); // A value past the end
    put(cases[4], measurement, 0, 1);          // No value
    put(cases[5], measurement + 6, 0, 2);      // A value without bytes
    cases[6] = valid.substr(0, 0xB0);          // The data ends in the fields
    for (int i = 0; i < 7; i++) {
        CAPTURE(i);
        const UByteArray image = toBytes(std::string(0x40, '\xFF') + pfrBlock(6, cases[i]));
        TreeModel model;
        FfsParser parser(&model);
        (void)parser.parse(image);
        CHECK(ParserInvariants(&model).verify(image).empty());
        const UModelIndex block = firstItem(model, Types::PfrBlock);
        REQUIRE(block.isValid());
        CHECK(model.headerSize(block) == 0x400);
        CHECK_FALSE(firstItem(model, Types::PfrBlockEntry).isValid());
        CHECK(str(model.info(block)).find("Vendor") == std::string::npos);
    }

    // Certificate data that isn't what TCG defines is left out, also when it is cut at any byte
    for (size_t size = 0; size < certificate.size(); size++) {
        CAPTURE(size);
        const UByteArray image = toBytes(std::string(0x40, '\xFF')
                                         + pfrBlock(6, attestationManifest(certificate.substr(0, size), one)));
        TreeModel model;
        FfsParser parser(&model);
        (void)parser.parse(image);
        CHECK(countItems(model, Types::PfrBlockEntry) == 1);
        const UModelIndex block = firstItem(model, Types::PfrBlock);
        CHECK(str(model.info(block)).find("Vendor") == std::string::npos);
    }
}

TEST_CASE("Each content hash that a firmware resilience block has is verified")
{
    const std::string content(0x100, 'a');
    UINT8 hash[SHA256_HASH_SIZE];
    sha256(content.data(), (unsigned long)content.size(), hash);
    const std::string right(reinterpret_cast<const char*>(hash), sizeof(hash));
    const std::string none(SHA384_HASH_SIZE, '\0');
    std::string cases[4];
    for (int i = 0; i < 4; i++)
        cases[i] = pfrBlock(7, content);
    cases[1].replace(0x10, right.size(), right);
    cases[2].replace(0x10, right.size(), std::string(right.size(), 'x'));
    cases[3].replace(0x30, none.size(), none);
    const char* const results[] = {
        "Content SHA-256 hash: not set\nContent SHA-384 hash: valid",
        "Content SHA-256 hash: valid\nContent SHA-384 hash: valid",
        "Content SHA-256 hash: invalid\nContent SHA-384 hash: valid",
        "Content SHA-256 hash: not set\nContent SHA-384 hash: not set",
    };
    const std::string valid384 = "SHA-384 hash valid 400h+100h own 30h+30h\n";
    const std::string records[] = {
        valid384,
        "SHA-256 hash valid 400h+100h own 10h+20h\n" + valid384,
        "SHA-256 hash invalid 400h+100h own 10h+20h\n" + valid384,
        "",
    };
    for (int i = 0; i < 4; i++) {
        CAPTURE(i);
        TreeModel model;
        FfsParser parser(&model);
        (void)parser.parse(toBytes(std::string(0x40, '\xFF') + cases[i]));
        const UModelIndex block = firstItem(model, Types::PfrBlock);
        REQUIRE(block.isValid());
        CHECK(str(model.info(block)).find(results[i]) != std::string::npos);
        CHECK(ownProtections(model, block) == records[i]);
        CHECK(hasMessage(parser, "Content hash of the Intel PFR block is invalid") == (i == 2));
        CHECK(hasMessage(parser, "Intel PFR block has no content hash") == (i == 3));
    }
}

// A platform's manifest with the hashes of two flash ranges and the places of the manifests of two volumes
static std::string platformManifest(const std::string & flash, const UINT32 firstPlace, const UINT32 secondPlace)
{
    std::string content = std::string("\x1D\xCE\xB3\x02\x03\x00\x02\x21", 8) + std::string(0x18, '\xFF');
    for (UINT32 i = 0; i < 2; i++) {
        std::string range(0x10, '\0');
        range[0] = 1;
        range[1] = 1;
        range[2] = 2;
        put(range, 0x8, i * 0x1000, 4);
        put(range, 0xC, (i + 1) * 0x1000, 4);
        UINT8 hash[SHA384_HASH_SIZE];
        sha384(flash.data() + i * 0x1000, 0x1000, hash);
        content += range + std::string(reinterpret_cast<const char*>(hash), sizeof(hash));
    }
    for (UINT32 i = 0; i < 2; i++) {
        std::string place(0xC, '\0');
        place[0] = 3;
        place[1] = (char)(i + 1);
        const UINT32 manifestPlace = i == 0 ? firstPlace : secondPlace;
        put(place, 8, manifestPlace, 4);
        content += place;
    }
    return content + std::string(0x40, '\xFF');
}

TEST_CASE("The places in the manifests tell where the flash starts in an image without its descriptor")
{
    const std::string data = std::string(0x1000, '\x5A') + std::string(0x1000, '\x5B');
    const struct {
        UINT32 secondPlace;
        size_t manifests; // How many manifests of volumes are in the image
        size_t cut;       // Bytes of the flash left out of the image
        size_t added;     // Bytes in front of the flash
        const char* first;
        const char* second;
        const char* block;
        const char* warning; // Or NULL
    } cases[] = {
        { 0x4000, 2, 0, 0, "Hash: valid", "Hash: valid", "Flash ranges: valid", NULL },
        { 0x4000, 2, 0, 0x800, "Hash: valid", "Hash: valid", "Flash ranges: valid", NULL },
        { 0x4000, 1, 0, 0, "Hash: valid", "Hash: valid", "Flash ranges: valid", NULL },
        { 0x4000, 2, 0x1000, 0, "Hash: not verified, the image doesn't hold the range", "Hash: valid",
          "Flash ranges: valid, 1 not verified", NULL },
        { 0x4000, 2, 0x2000, 0, "Hash: not verified, the image doesn't hold the range",
          "Hash: not verified, the image doesn't hold the range",
          "Flash ranges: not verified, the image doesn't hold them",
          "Flash ranges of the Intel PFR manifests are not verified, the image doesn't hold them" },
        // Manifests that tell different places, and none to compare with
        { 0x5000, 2, 0, 0, "Hash: not verified, the flash start isn't known",
          "Hash: not verified, the flash start isn't known",
          "Flash ranges: not verified, the flash start isn't known",
          "Flash ranges of the Intel PFR manifests are not verified, the flash start isn't known" },
        { 0x4000, 0, 0, 0, "Hash: not verified, the flash start isn't known",
          "Hash: not verified, the flash start isn't known",
          "Flash ranges: not verified, the flash start isn't known",
          "Flash ranges of the Intel PFR manifests are not verified, the flash start isn't known" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string flash = data + pfrBlock(1, platformManifest(data, 0x3000, cases[i].secondPlace));
        for (size_t j = 0; j < 2; j++) {
            flash.resize(0x3000 + j * 0x1000, '\xFF');
            std::string volume =
                std::string("\xD4\xC2\xE7\xA8\x00\x00\x01\x00\x00\x00", 10) + std::string(0x40, '\xFF');
            put(volume, 10, j + 1, 2);
            if (j < cases[i].manifests)
                flash += pfrBlock(1, volume);
        }
        flash.resize(0x5000, '\xFF');
        flash += ffsVolume(std::vector<std::string>(), 0x1000);
        const UByteArray image = toBytes(std::string(cases[i].added, '\xFF') + flash.substr(cases[i].cut));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        const UModelIndex block = firstItem(model, Types::PfrBlock);
        REQUIRE(block.isValid());
        CHECK((str(model.info(block)) + "\n").find(std::string(cases[i].block) + "\n") != std::string::npos);
        CHECK((str(model.info(model.index(0, 0, block))) + "\n").find(std::string(cases[i].first) + "\n")
              != std::string::npos);
        CHECK((str(model.info(model.index(1, 0, block))) + "\n").find(std::string(cases[i].second) + "\n")
              != std::string::npos);
        CHECK(hasMessage(parser, "Flash range") == (cases[i].warning != NULL));
        CHECK((cases[i].warning == NULL || hasMessage(parser, cases[i].warning)));
    }
}

// The info lines of an item, each with a line break
static std::string infoLines(const TreeModel & model, const UModelIndex & index)
{
    return str(model.info(index)) + "\n";
}

TEST_CASE("The flash ranges of the manifests in an update capsule are verified in the flash that it writes")
{
    const std::string flash = std::string(0x1000, '\x5A') + std::string(0x1000, '\x5B');
    std::string changed = flash;
    changed[0x1800]++;
    const struct {
        std::string flash;
        const char* pages;
        const char* second;
        const char* block;
        bool error;
    } cases[] = {
        { flash, "wweeeeee", "\nHash: valid\n", "\nFlash ranges: valid\n", false },
        { flash, "w.eeeeee", "\nHash: not verified, the update leaves out a part of it\n",
          "\nFlash ranges: valid, 1 not verified\n", false },
        { flash, "..eeeeee", "\nHash: not verified, the update leaves out a part of it\n",
          "\nFlash ranges: not verified, the update leaves them out\n", false },
        { changed, "wweeeeee", "\nHash: invalid\n", "\nFlash ranges: invalid\n", true },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const std::string manifest = pfrBlock(1, platformManifest(flash, 0x3000, 0x4000));
        const UByteArray image = toBytes(pfrBlock(2, manifest + pfrUpdatePages(cases[i].flash, cases[i].pages)));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        const UModelIndex block = firstOfSubtype(model, Types::PfrBlock, Subtypes::PlatformManifestPfrBlock);
        REQUIRE(block.isValid());
        CHECK(infoLines(model, block).find(cases[i].block) != std::string::npos);
        CHECK(infoLines(model, model.index(1, 0, block)).find(cases[i].second) != std::string::npos);
        CHECK(hasMessage(parser, "Flash range 1000h-2000h in the Intel PFR block has an invalid hash")
              == cases[i].error);
        CHECK(!hasMessage(parser, "Flash ranges of the Intel PFR manifests are not verified"));

        // The bytes of the ranges aren't in the image, so nothing in it is covered by their hashes
        const std::vector<INTEGRITY_RECORD> records = integrityOf(model, block);
        for (size_t k = 0; k < records.size(); k++)
            CHECK(records[k].mechanism != IntegrityMechanisms::PfrRanges);
    }
}

TEST_CASE("Flash ranges of a manifest that are too much to hash aren't verified, and the message says why")
{
    const std::string data = std::string(0x1000, '\x5A') + std::string(0x1000, '\x5B');
    std::string flash = data + pfrBlock(1, platformManifest(data, 0x3000, 0x4000));
    for (UINT32 i = 0; i < 2; i++) {
        flash.resize(0x3000 + i * 0x1000, '\xFF');
        std::string volume =
            std::string("\xD4\xC2\xE7\xA8\x00\x00\x01\x00\x00\x00", 10) + std::string(0x40, '\xFF');
        put(volume, 10, i + 1, 2);
        flash += pfrBlock(1, volume);
    }
    flash.resize(0x5000, '\xFF');
    const UByteArray image = toBytes(flash + ffsVolume(std::vector<std::string>(), 0x1000));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK_FALSE(hasMessage(parser, "Flash range"));
    ParserContext context(&model);
    context.openedImage = image;
    context.hashingBudget = 0;
    for (int row = 0; row < model.rowCount(model.index(0, 0)); row++) {
        const UModelIndex item = model.index(row, 0, model.index(0, 0));
        if (model.type(item) == Types::PfrBlock)
            context.verifyLater(ItemLists::IntelPfrBlocks, item);
    }
    verifyPfrBlocks(context);
    REQUIRE(context.getMessages().size() == 1);
    CHECK(context.getMessages()[0].number == PfrMessages::RangesNotVerified);
    CHECK(str(context.getMessages()[0].text)
          == "Flash ranges of the Intel PFR manifests are not verified, there is too much to hash");
}

TEST_CASE("The flash ranges of an update capsule aren't verified when its pages are too many to put together")
{
    const std::string flash = std::string(0x1000, '\x5A') + std::string(0x1000, '\x5B');
    std::string pages(0x10000, 'e');
    pages.replace(0, 2, "ww");
    const std::string manifest = pfrBlock(1, platformManifest(flash, 0x3000, 0x4000));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(pfrBlock(2, manifest + pfrUpdatePages(flash, pages)))) == U_SUCCESS);
    const UModelIndex block = firstOfSubtype(model, Types::PfrBlock, Subtypes::PlatformManifestPfrBlock);
    REQUIRE(block.isValid());
    const char* const reason = "not verified, the pages aren't put together\n";
    CHECK(infoLines(model, block).find(std::string("\nFlash ranges: ") + reason) != std::string::npos);
    CHECK(infoLines(model, model.index(0, 0, block)).find(std::string("\nHash: ") + reason) != std::string::npos);
}

TEST_CASE("The manifests in an update capsule don't tell where the flash around it starts")
{
    // A flash with its manifests, and an update of it with the same ones behind it
    const std::string data = std::string(0x1000, '\x5A') + std::string(0x1000, '\x5B');
    std::string volumeManifest = std::string("\xD4\xC2\xE7\xA8\x00\x00\x01\x00\x00\x00\x01\x00", 12);
    volumeManifest += std::string(0x40, '\xFF');
    const std::string platform = pfrBlock(1, platformManifest(data, 0x3000, 0x3000));
    const std::string volume = pfrBlock(1, volumeManifest);
    const std::string manifests = padTo(platform, 0x1000, '\xFF') + volume;
    const std::string flash = data + manifests.substr(0, 0x1000) + padTo(volume, 0x1000, '\xFF');
    const std::string capsule = pfrBlock(2, manifests + pfrUpdatePages(flash, "wwwweeee"));
    const UByteArray image = toBytes(flash + ffsVolume(std::vector<std::string>(), 0x1000) + capsule);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex block = firstItem(model, Types::PfrBlock);
    REQUIRE(model.base(block) == 0x2000);
    CHECK(infoLines(model, block).find("\nFlash ranges: valid\n") != std::string::npos);
    CHECK(!hasMessage(parser, "Flash ranges of the Intel PFR manifests are not verified"));
}

TEST_CASE("A part of a firmware resilience manifest that can't be read is an error")
{
    const std::string header = std::string("\x1D\xCE\xB3\x02\x03\x00\x02\x21", 8) + std::string(0x18, '\xFF');
    const std::string rule = std::string("\x02\0\0\0\0\x03\x01\x60", 8) + std::string(32, '\xFF');
    std::string rules;
    for (int i = 0; i < 257; i++)
        rules += rule;
    std::string otherCurve = attestationManifest(std::string(), std::vector<std::string>(1, "\x01"));
    put(otherCurve, 0x38, 0xC7B88C74, 4);
    const struct {
        UINT32 type;
        std::string content;
        int items;
        const char* message; // Or NULL
    } cases[] = {
        { 1, header + rule + std::string(0x40, '\xFF'), 1, NULL },
        { 1, header + rule, 1, NULL },
        { 1, header + rule + "\x07" + std::string(0x40, '\xFF'), 1,
          "Definition of type 7h in the Intel PFR manifest can't be read, the rest of the manifest is left out" },
        { 1, header + rule + rule.substr(0, 0x10), 1, "Definition of type 2h in the Intel PFR manifest" },
        { 1, header + rule + "\xFF" + rule, 1, "Definition of type FFh in the Intel PFR manifest" },
        { 1, header + rules, 256, "Definition of type 2h in the Intel PFR manifest" },
        { 6, otherCurve, 0, "Intel PFR attestation manifest can't be read" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        TreeModel model;
        FfsParser parser(&model);
        (void)parser.parse(toBytes(std::string(0x40, '\xFF') + pfrBlock(cases[i].type, cases[i].content)));
        CHECK(countItems(model, Types::PfrBlockEntry) == cases[i].items);
        CHECK(hasMessage(parser, "can't be read") == (cases[i].message != NULL));
        CHECK((cases[i].message == NULL || hasMessage(parser, cases[i].message)));
        CHECK(hasMessage(parser, "please report") == (cases[i].message != NULL));
    }
}

TEST_CASE("The blank rest of the flash page a firmware resilience block ends in is its alignment")
{
    const std::string volume = ffsVolume(std::vector<std::string>(), 0x1000);
    const std::string block = pfrBlock(6, std::string(0x100, 'a'));
    std::string used(0xB00, '\xFF');
    used[0xAFF] = '\0';
    const struct {
        std::string data; // Behind the volume
        UINT32 alignment;
        UINT32 padding; // Size of the padding behind the first block, or 0
        int blocks;
    } cases[] = {
        { block + std::string(0xB00, '\xFF') + block, 0xB00, 0, 2 },
        { block + std::string(0x2B00, '\xFF'), 0xB00, 0x2000, 1 },
        // A block that fills its page, one with other data behind it, and ones whose page ends after the data
        { pfrBlock(6, std::string(0xC00, 'a')) + block, 0, 0, 2 },
        { block + used + block, 0, 0xB00, 2 },
        { block + std::string(0xA00, '\xFF'), 0, 0xA00, 1 },
        { block, 0, 0, 1 },
        // A block that doesn't start at a page
        { std::string(0x80, '\xFF') + block + std::string(0xA80, '\xFF') + block, 0, 0xA80, 2 },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const UByteArray image = toBytes(volume + cases[i].data);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        CHECK(countItems(model, Types::PfrBlock) == cases[i].blocks);
        const UModelIndex first = firstItem(model, Types::PfrBlock);
        REQUIRE(first.isValid());
        CHECK(model.alignmentBytes(first).size() == cases[i].alignment);
        const UModelIndex next = model.index(first.row() + 1, 0, model.parent(first));
        const bool padding = next.isValid() && model.type(next) == Types::Padding;
        const UINT32 paddingSize = padding ? model.fullSize(next) : 0;
        CHECK(paddingSize == cases[i].padding);
    }
}

TEST_CASE("The blank rest of a page belongs to its block in front of an item found before, too")
{
    const std::string block = pfrBlock(6, std::string(0x100, 'a'));
    std::string image(0x40000, '\xFF');
    placeAmdDirectories(image, std::vector<std::string>());
    image.replace(0x2000, block.size(), block);
    image.replace(0x3000, block.size(), block);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(image)) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(toBytes(image)).empty());
    const UModelIndex first = firstItem(model, Types::PfrBlock);
    REQUIRE(first.isValid());
    const UModelIndex second = model.index(first.row() + 1, 0, model.parent(first));
    CHECK(model.type(second) == Types::PfrBlock);
    CHECK(model.alignmentBytes(first).size() == 0xB00);
    CHECK(model.alignmentBytes(second).size() == 0xB00);
}

// Signatures of the parts of the block below, made with the key of ecdsaTestKey. Big-endian
static const char pfrTestKeySignature[] =
    "4E4C528B60C1B3206A255491363733BBDAFD6054DF37128801589A8CF804C177FE019570B6B82A1EFEC39DAEA2909198"
    "69DF2125AA1949B9CA8C52AD8CE061D2";

static const char pfrTestHeaderSignature[] =
    "877E095C73270B3D41FF7D0CF6CED468F1F80615AFD2398E1C34E26576FB27CDEB883F1BCCF88AEB5ED44CAC37C55631"
    "052296263DC1E61F3494B117FF843885";

// Two numbers of 32 bytes, each in a field of 48
static std::string pfrNumbers(const char* hex)
{
    const std::string numbers = bytesOfHex(hex);
    return numbers.substr(0, 32) + std::string(16, '\0') + numbers.substr(32) + std::string(16, '\0');
}

// A manifest of a platform with a SHA-384 hash of the ME region, a SHA-256 hash of the volume behind it and a
// range without a hash, in a block whose root key and signing key are the same one
static std::string signedPfrBlock(const std::string & image)
{
    std::string content = std::string("\x1D\xCE\xB3\x02\x03\x00\x02\x21", 8) + std::string(0x18, '\xFF');
    for (UINT32 i = 1; i <= 3; i++) {
        std::string range(0x10, '\0');
        range[0] = 1;
        if (i == 1) {
            range[1] = 0x1D;
            range[2] = 2;
        }
        else if (i == 2) {
            range[1] = (char)0x9F;
            range[2] = 1;
        }
        else {
            range[1] = 0x03;
            range[2] = 0;
        }
        put(range, 0x8, i * 0x1000, 4);
        put(range, 0xC, (i + 1) * 0x1000, 4);
        UINT8 hash[SHA384_HASH_SIZE];
        if (i == 1)
            sha384(image.data() + 0x1000, 0x1000, hash);
        else
            sha256(image.data() + 0x2000, 0x1000, hash);
        content += range;
        const int hashSize = i == 1 ? SHA384_HASH_SIZE : SHA256_HASH_SIZE;
        if (i != 3)
            content += std::string(reinterpret_cast<const char*>(hash), hashSize);
    }
    // A rule for a bus, the address of a volume's manifest, the capabilities of a volume and the address of the
    // attestation manifest
    content += std::string("\x02\0\0\0\0\x03\x01\x60", 8) + std::string(32, '\xFF');
    std::string volumeManifest("\x03\x02", 2);
    volumeManifest.resize(12, '\0');
    put(volumeManifest, 8, 0x3000, 4);
    std::string capabilities("\x04\0\0\x01\x40", 5);
    capabilities.resize(64, '\0');
    put(capabilities, 6, 0x12, 4);
    put(capabilities, 10, 0x34, 4);
    put(capabilities, 14, 1, 4);
    std::string attestation(56, '\0');
    attestation[0] = 5;
    put(attestation, 48, 0x1000, 4);
    put(attestation, 52, 0x4000, 4);
    content += volumeManifest + capabilities + attestation;
    content.resize(0x180, '\xFF');

    std::string block = pfrBlock(1, content);
    std::string key(0x10, '\0');
    put(key, 0x0, 0xA757A046, 4);
    put(key, 0x4, 0xC7B88C74, 4);
    put(key, 0x8, 0x23, 4);
    put(key, 0xC, 2, 4);
    key += pfrNumbers(ecdsaTestKey) + std::string(20, '\0');
    std::string type(4, '\0');
    put(type, 0, 0xDE64437D, 4);
    block.replace(0x90, key.size(), key);
    put(key, 0x0, 0x14711C2F, 4);
    block.replace(0x114, key.size(), key);
    block.replace(0x198, 0x64, type + pfrNumbers(pfrTestKeySignature));
    put(block, 0x1FC, 0x15364367, 4);
    block.replace(0x200, 0x64, type + pfrNumbers(pfrTestHeaderSignature));
    return block;
}

TEST_CASE("The signatures of Intel's firmware resilience blocks and the flash ranges in them are checked")
{
    std::vector<std::vector<UINT16>> regions;
    regions.push_back(region(0, 0, 0));
    regions.push_back(region(2, 1, 1));
    regions.push_back(region(1, 2, 3));
    std::string valid = intelDescriptor(regions)
        + std::string(0x1000, '\x5A')
        + ffsVolume(std::vector<std::string>(), 0x1000)
        + std::string(0x1000, '\xFF');
    valid.replace(0x3000, 0x580, signedPfrBlock(valid));
    const struct {
        size_t changed; // Offset of a changed byte, or 0
        const char* info;
        const char* message; // Or NULL
        int results[2];      // Of the two hashes
    } cases[] = {
        { 0, "Range count: 3\nSignature: valid\nFlash ranges: valid\n", NULL, { 1, 1 } },
        { 0x1010,
          "Signature: valid\nFlash ranges: invalid\n",
          "Flash range 1000h-2000h in the Intel PFR block has an invalid hash",
          { 2, 1 } },
        { 0x2FFF,
          "Signature: valid\nFlash ranges: invalid\n",
          "Flash range 2000h-3000h in the Intel PFR block has an invalid hash",
          { 1, 2 } },
        { 0x3062,
          "Signature: invalid\nFlash ranges: valid\n",
          "Signature of the Intel PFR block header is invalid",
          { 1, 1 } },
        { 0x311C,
          "Signature: invalid\nFlash ranges: valid\n",
          "Signature of the signing key in the Intel PFR block is invalid",
          { 1, 1 } },
        { 0x3094,
          "Signature: not verified, how the keys are stored isn't known\nFlash ranges: valid\n",
          NULL,
          { 1, 1 } },
        { 0x357F, "Content SHA-384 hash: invalid\n", "Content hash of the Intel PFR block is invalid", { 1, 1 } },
        // Without a descriptor, the start of the flash isn't known
        { 0x10,
          "Signature: valid\nFlash ranges: not verified, the flash start isn't known\n",
          "Flash ranges of the Intel PFR manifests are not verified, the flash start isn't known",
          { 0, 0 } },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string bytes = valid;
        if (cases[i].changed != 0)
            bytes[cases[i].changed] ^= 1;
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(bytes)) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(toBytes(bytes)).empty());
        const UModelIndex block = firstItem(model, Types::PfrBlock);
        REQUIRE(block.isValid());
        if (i == 0) {
            TreeModel again;
            FfsParser(&again).parse(toBytes(bytes));
            CHECK(infoWithoutHashing(again, toBytes(bytes), ItemLists::IntelPfrBlocks,
                                     firstItem(again, Types::PfrBlock), verifyPfrBlocks)
                      .find("\nFlash ranges: not verified, there is too much to hash\n")
                  != std::string::npos);
        }
        CHECK(model.base(block) == 0x3000);
        CHECK(model.headerSize(block) == 0x420);
        const bool checked = cases[i].results[0] != 0;
        const char* sha384Result;
        if (!checked)
            sha384Result = "not verified, the flash start isn't known";
        else if (cases[i].results[0] == IntegrityResults::Valid)
            sha384Result = "valid";
        else
            sha384Result = "invalid";
        const std::string sha384 = std::string("Hash: ") + sha384Result + "\n";
        const char* sha256Result;
        if (!checked)
            sha256Result = "not verified, the flash start isn't known";
        else if (cases[i].results[1] == IntegrityResults::Valid)
            sha256Result = "valid";
        else
            sha256Result = "invalid";
        const std::string sha256 = std::string("Hash: ") + sha256Result + "\n";
        const struct {
            UINT32 size;
            const char* name;
            std::string start; // Of the lines for the fields of the item
            std::string end;
        } items[] = {
            { 0x40, "Flash range",
              "Range offset: 1000h\nRange size: 1000h (4096)\n"
              "Protection: 1Dh (read, recovery 1, recovery 2, recovery 3)\nSHA-384 hash: ",
              sha384 },
            { 0x30, "Flash range",
              "Range offset: 2000h\nRange size: 1000h (4096)\n"
              "Protection: 9Fh\n  read\n  write\n  recovery 1\n  recovery 2\n  recovery 3\n  unknown 80h\n"
              "SHA-256 hash: ",
              sha256 },
            { 0x10, "Flash range",
              "Range offset: 3000h\nRange size: 1000h (4096)\nProtection: 03h (read, write)\n", "" },
            { 0x28, "SMBus rule", "Bus: 3\nRule: 1\nDevice address: 60h\nAllowed commands: all\n", "" },
            { 0x0C, "Firmware volume manifest address", "Volume type: 2h\nManifest offset: 3000h\n", "" },
            { 0x40, "Firmware volume capabilities",
              "Revision: 1\nPackage version: 12h\nLayout ID: 34h\nUpdate action: 1h (reboot)\n", "" },
            { 0x38, "Attestation firmware manifest address",
              "Device address: 0h\nManifest offset: 4000h\nManifest size: 1000h (4096)\n", "" },
        };
        UINT32 offset = 0x420;
        const int count = sizeof(items) / sizeof(items[0]);
        REQUIRE(model.rowCount(block) == count + 1);
        for (int j = 0; j < count; j++) {
            CAPTURE(j);
            const UModelIndex item = model.index(j, 0, block);
            CHECK(str(itemTypeToUString(model.type(item))) == "PFR block entry");
            CHECK(str(itemSubtypeToUString(model.type(item), model.subtype(item))) == "Definition");
            CHECK(str(model.name(item)) == items[j].name);
            CHECK(str(model.text(item)) == "");
            CHECK(model.offset(item) == offset);
            CHECK(model.fullSize(item) == items[j].size);
            CHECK(str(model.info(item)).find(items[j].start) != std::string::npos);
            CHECK((str(model.info(item)) + "\n").find(items[j].end) != std::string::npos);
            offset += items[j].size;
        }
        CHECK(model.type(model.index(count, 0, block)) == Types::Padding);
        CHECK(str(model.info(block)).find(cases[i].info) != std::string::npos);
        CHECK(hasMessage(parser, "Intel PFR") == (cases[i].message != NULL));
        CHECK((cases[i].message == NULL || hasMessage(parser, cases[i].message)));
        // The signing key's signature, then the header's, each with the key or hash it covers
        const std::vector<INTEGRITY_RECORD> signatures =
            integrityOf(model, block, IntegrityMechanisms::PfrSignature);
        REQUIRE(signatures.empty() == (i == 5));
        if (i != 5) {
            REQUIRE(signatures.size() == 2);
            CHECK(signatures[0].offset == 0x3118);
            CHECK(signatures[0].size == 0x80);
            CHECK(signatures[0].result == integrityResultOf(i != 4));
            CHECK(signatures[1].offset == 0x3000);
            CHECK(signatures[1].size == 0x80);
            CHECK(signatures[1].result == integrityResultOf(i != 3));
            // The root key has no signature in the block, and a change to it makes that of the signing key invalid
            bool hasRootKey = false;
            const std::vector<ItemRecord> own = model.records(block, RecordKinds::SignatureBlock);
            for (size_t j = 0; j < own.size(); j++) {
                SIGNATURE_BLOCK_RECORD bytes = { };
                REQUIRE(ByteReader(own[j].data).read(0, bytes));
                if (bytes.offset == 0x3080 && bytes.size == 0x98 && bytes.group == signatures[0].group)
                    hasRootKey = true;
            }
            CHECK(hasRootKey);
        }
        const std::vector<INTEGRITY_RECORD> integrity = integrityOf(model, block, IntegrityMechanisms::PfrRanges);
        const int integrityCount = cases[i].results[0] != 0 ? 2 : 0;
        REQUIRE(integrity.size() == integrityCount);
        for (size_t j = 0; j < integrity.size(); j++) {
            CHECK(integrity[j].mechanism == IntegrityMechanisms::PfrRanges);
            CHECK(integrity[j].offset == 0x1000 * (j + 1));
            CHECK(integrity[j].size == 0x1000);
            CHECK(integrity[j].result == cases[i].results[j]);
            // The definition of the range, with its hash
            const UModelIndex definition = model.index((int)j, 0, block);
            int places = 0;
            const std::vector<ItemRecord> own = model.records(block, RecordKinds::SignatureBlock);
            for (size_t k = 0; k < own.size(); k++) {
                SIGNATURE_BLOCK_RECORD place = { };
                REQUIRE(ByteReader(own[k].data).read(0, place));
                if (place.group != integrity[j].group)
                    continue;
                places++;
                CHECK(place.offset == model.base(definition));
                CHECK(place.size == model.fullSize(definition));
            }
            CHECK(places == 1);
        }
        // The hashes lie in the signed content, so the signatures protect the ranges too, and the volume in one.
        // An invalid signature protects nothing, and neither does another content than the signed one
        const UModelIndex volume = firstItem(model, Types::Volume);
        REQUIRE(volume.isValid());
        CHECK((model.coverage(volume) == ItemCoverage::None) == integrity.empty());
        if (!integrity.empty()) {
            const bool isSigned = str(model.info(block)).find("hash: invalid") == std::string::npos
                && str(model.info(block)).find("\nSignature: valid") != std::string::npos;
            CHECK((model.coverageKind(volume) == CoverageKinds::Signature) == isSigned);
        }
        const std::string security = str(parser.getSecurityInfo());
        CHECK(security.find("Intel PFR block found at base 3000h\nContent: Platform firmware manifest\n")
              != std::string::npos);
        CHECK(security.find("Flash range: 00003000h-00004000h Protection: 03h\n") != std::string::npos);
        CHECK((security.find("ECDSA P-256 signing key 2h:\n11A40665") != std::string::npos) == (i != 5));
    }
}

TEST_CASE("The keys that Intel's firmware resilience blocks share are in the security text once")
{
    std::vector<std::vector<UINT16>> regions;
    regions.push_back(region(0, 0, 0));
    regions.push_back(region(2, 1, 1));
    regions.push_back(region(1, 2, 4));
    std::string valid = intelDescriptor(regions)
        + std::string(0x1000, '\x5A')
        + ffsVolume(std::vector<std::string>(), 0x1000)
        + std::string(0x2000, '\xFF');
    const std::string block = signedPfrBlock(valid);
    valid.replace(0x3000, block.size(), block);
    valid.replace(0x4000, block.size(), block);
    for (int i = 0; i < 2; i++) {
        CAPTURE(i);
        // The second block has another root key, and the signing key is still the same
        std::string bytes = valid;
        if (i == 1)
            bytes[0x40A0] ^= 1;
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(bytes)) == U_SUCCESS);
        REQUIRE(countItems(model, Types::PfrBlock) == 2);
        const std::string security = str(parser.getSecurityInfo());
        const size_t first = security.find("Intel PFR block found at base 3000h\n");
        const size_t second = security.find("Intel PFR block found at base 4000h\n");
        REQUIRE(first != std::string::npos);
        REQUIRE(second != std::string::npos);
        const std::string firstText = security.substr(first, second - first);
        const std::string secondText = security.substr(second);
        CHECK(firstText.find("ECDSA P-256 root key:\n11A40665") != std::string::npos);
        CHECK(firstText.find("ECDSA P-256 signing key 2h:\n11A40665") != std::string::npos);
        CHECK(firstText.find("Signing key signature:\n4E4C528B") != std::string::npos);
        const char* rootKeyLine;
        if (i == 0)
            rootKeyLine = "ECDSA P-256 root key: same as in the block at base 3000h\n";
        else
            rootKeyLine = "ECDSA P-256 root key:\n10A40665";
        CHECK(secondText.find(rootKeyLine) != std::string::npos);
        CHECK(secondText.find("ECDSA P-256 signing key 2h: same as in the block at base 3000h\n"
                              "Signing key signature: same as in the block at base 3000h\n")
              != std::string::npos);
        const char* signatureLines;
        if (i == 0)
            signatureLines = "Signing key signature: valid\nStored header signature:\n877E095C";
        else
            signatureLines = "Signing key signature: invalid\nStored header signature:\n877E095C";
        CHECK(secondText.find(signatureLines) != std::string::npos);
    }
}

// A block with two keys of the given curve, whose root key has the 60h bytes given. Its signatures don't verify
static std::string pfrBlockWithRootKey(const UINT32 curve, const std::string & numbers)
{
    std::string block =
        pfrBlock(1, std::string("\x1D\xCE\xB3\x02\x03\x00\x02\x21", 8) + std::string(0xF8, '\xFF'));
    put(block, 0x90, 0xA757A046, 4);
    put(block, 0x94, curve, 4);
    block.replace(0xA0, numbers.size(), numbers);
    put(block, 0x114, 0x14711C2F, 4);
    put(block, 0x118, curve, 4);
    put(block, 0x1FC, 0x15364367, 4);
    return block;
}

// 60h bytes, all different
static std::string rootKeyNumbers()
{
    std::string numbers;
    for (int i = 0; i < 0x60; i++)
        numbers += (char)(i + 1);
    return numbers;
}

TEST_CASE("A firmware resilience block tells where the controller's firmware has the hash of its root key")
{
    const std::string numbers = rootKeyNumbers();
    UINT8 hash[SHA256_HASH_SIZE];
    sha256(numbers.data(), numbers.size(), hash);
    for (int i = 0; i < 2; i++) {
        CAPTURE(i);
        std::string code(0x100, '\x3C');
        code.replace(0x33, sizeof(hash), reinterpret_cast<const char*>(hash), sizeof(hash));
        if (i == 1)
            code[0x40] ^= 1;
        std::string firmware(0x40, '\0');
        firmware.replace(0, 4, "PHCM");
        put(firmware, 0x08, 0xC0000, 4);
        put(firmware, 0x0C, 0xC0041, 4);
        put(firmware, 0x10, code.size() / 0x40, 2);
        put(firmware, 0x14, firmware.size(), 4);
        firmware += code + std::string(4, '\0');
        const std::string block = padTo(pfrBlockWithRootKey(0xC7B88C74, numbers), 0x1000, '\xFF');
        const UByteArray image = toBytes(ffsVolume(std::vector<std::string>(), 0x1000) + block + block + firmware);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        REQUIRE(countItems(model, Types::EmbeddedControllerFirmware) == 1);
        REQUIRE(countItems(model, Types::PfrBlock) == 2);
        const std::string line = "Root key hash: found in the controller firmware at 3000h\n";
        const UModelIndex first = firstItem(model, Types::PfrBlock);
        const UModelIndex second = model.index(first.row() + 1, 0, model.parent(first));
        CHECK((str(model.info(first)).find(line) != std::string::npos) == (i == 0));
        CHECK((str(model.info(second)).find(line) != std::string::npos) == (i == 0));
        CHECK((str(parser.getSecurityInfo()).find(line) != std::string::npos) == (i == 0));
        CHECK((str(model.info(first)).find("Root key hash") != std::string::npos) == (i == 0));
    }
}

TEST_CASE("The root key of firmware resilience blocks is verified with its hash in the key manifest")
{
    const std::string numbers = rootKeyNumbers();
    const std::string reversed = std::string(numbers.rbegin() + 0x30, numbers.rend())
        + std::string(numbers.rbegin(), numbers.rbegin() + 0x30);
    UINT8 bytes[SHA384_HASH_SIZE];
    sha384(reversed.data(), reversed.size(), bytes);
    const std::string hash(reinterpret_cast<const char*>(bytes), sizeof(bytes));
    const UINT32 p256 = 0xC7B88C74;
    const UINT32 p384 = 0x08F07B47;
    const struct {
        UINT32 curve;
        UINT64 usage;
        UINT16 algorithm;
        std::string hash;
        const char* result; // Or NULL
    } cases[] = {
        { p384, 0x10, TCG_HASH_ALGORITHM_ID_SHA384, hash, "Root key hash: valid\n" },
        { p384, 0x10, TCG_HASH_ALGORITHM_ID_SHA384, std::string(48, '\x5A'), "Root key hash: invalid\n" },
        // Only the hash of a P-384 key is known
        { p384, 0x10, TCG_HASH_ALGORITHM_ID_SHA256, hash.substr(0, 32),
          "Root key hash: not verified, how it is made isn't known\n" },
        { p256, 0x10, TCG_HASH_ALGORITHM_ID_SHA384, hash,
          "Root key hash: not verified, how it is made isn't known\n" },
        // A hash for something else
        { p384, 0x08, TCG_HASH_ALGORITHM_ID_SHA384, hash, NULL },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string entry(12, '\0');
        put(entry, 0, cases[i].usage, 8);
        put(entry, 8, cases[i].algorithm, 2);
        put(entry, 10, cases[i].hash.size(), 2);
        entry += cases[i].hash;
        std::string manifest = keyManifestV2();
        const size_t end = manifest.size() - keySignatureV2().size();
        manifest.insert(end, entry);
        put(manifest, 12, end + entry.size(), 2);
        put(manifest, 22, 2, 2);

        std::vector<std::string> files;
        files.push_back(ffsFile(0x41, EFI_FV_FILETYPE_RAW, manifest));
        const size_t fitOffset = 0x48 + ((0x18 + manifest.size() + 7) & ~(size_t)7) + 0x18;
        std::vector<std::pair<UINT64, UINT8>> entries;
        entries.push_back(
            std::make_pair((UINT64)topAddress(0x10000, 0x60), (UINT8)INTEL_FIT_TYPE_BOOT_GUARD_KEY_MANIFEST));
        files.push_back(ffsFile(0x46, EFI_FV_FILETYPE_RAW, fitTable(entries, 0)));
        const std::string block = padTo(pfrBlockWithRootKey(cases[i].curve, numbers), 0x1000, '\xFF');
        const UByteArray image = toBytes(block + block + topVolume(files, topAddress(0x10000, fitOffset)));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        REQUIRE(countItems(model, Types::PfrBlock) == 2);
        const UModelIndex first = firstItem(model, Types::PfrBlock);
        const UModelIndex second = model.index(first.row() + 1, 0, model.parent(first));
        const std::string line = cases[i].result ? cases[i].result : "Root key hash";
        CHECK((str(model.info(first)).find(line) != std::string::npos) == (cases[i].result != NULL));
        CHECK((str(model.info(second)).find(line) != std::string::npos) == (cases[i].result != NULL));
        // The blocks share the key, so one message and one line in the security text are enough
        const int mismatchMessages = i == 1 ? 1 : 0;
        CHECK(messageCount(parser, "doesn't match its hash in the Boot Guard key manifest") == mismatchMessages);
        // The messages of all parsers stand in the order in which they were found
        if (i == 1) {
            REQUIRE(messagePosition(parser, BootGuardMessages::ManifestSignatureInvalid) >= 0);
            CHECK(messagePosition(parser, BootGuardMessages::ManifestSignatureInvalid)
                  < messagePosition(parser, PfrMessages::RootKeyNotTrusted));
        }
        const std::string security = str(parser.getSecurityInfo());
        CHECK((security.find("Intel PFR root key of the block at base 0h\n" + line) != std::string::npos)
              == (cases[i].result != NULL));
        CHECK(security.find("Intel PFR root key of the block at base 1000h\n") == std::string::npos);
        // The text follows the order of the checks: the root key needs the key manifest, so it comes after it
        if (cases[i].result != NULL)
            CHECK((security.find("Intel Boot Guard Key Manifest found") < security.find("Intel PFR root key")));
        CHECK(security.find("Usage flags: 0000000000000001h (boot policy), SHA256: ") != std::string::npos);
        const char* usageLine;
        if (i == 4)
            usageLine = "Usage flags: 0000000000000008h (SDEV), SHA384: ";
        else
            usageLine = "Usage flags: 0000000000000010h (PFR root key), SHA";
        CHECK(security.find(usageLine) != std::string::npos);
    }
}

TEST_SUITE_END();

}
