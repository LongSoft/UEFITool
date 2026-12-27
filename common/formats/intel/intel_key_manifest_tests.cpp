/* intel_key_manifest_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the parser of the key manifests of Intel's Boot Guard.
 */

#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffsparser.h"
#include "../../parserinvariants.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "../../utility.h"
#include "intel_fit.h"
#include "intel_key_manifest.h"

namespace {

TEST_SUITE_BEGIN("intel_key_manifest");

TEST_CASE("A key manifest in a raw area is an item, whether or not a FIT lists it")
{
    const struct {
        std::string manifest;
        UINT32 headerSize;
        const char* info;
    } cases[] = { { keyManifestV1(keyManifestSignature65537), 0x10,
                    "\nVersion: 10h\nKM version: 01h\nKM SVN: 00h\nKM ID: 01h\n" },
                  { keyManifestV2(), 0x18, "\nVersion: 21h\nKM version: 01h\nKM SVN: 03h\nKM ID: 01h\n" } };
    for (size_t i = 0; i < 2; i++) {
        CAPTURE(i);
        const UByteArray image = componentImage(cases[i].manifest);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        REQUIRE(countItems(model, Types::BootGuardKeyManifest) == 1);
        const UModelIndex item = firstItem(model, Types::BootGuardKeyManifest);
        CHECK(str(model.name(item)) == "Boot Guard key manifest");
        CHECK(model.base(item) == 0x68);
        CHECK(model.headerSize(item) == cases[i].headerSize);
        CHECK(model.fullSize(item) == cases[i].manifest.size());
        // Keys, signatures and lists are for the Security tab, which tells only of a manifest the FIT lists
        CHECK((str(model.info(item)) + "\n").find(cases[i].info) != std::string::npos);
        CHECK(str(model.info(item)).find("public key") == std::string::npos);
        CHECK(parser.getSecurityInfo().isEmpty());
        CHECK(parser.getPublicKeys().empty());
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

// Manifests of both versions that are damaged: a key version, a signature of another size than the key, a key
// algorithm that isn't known, an end that is missing, and hashes that run into the key signature
static std::vector<std::string> damagedManifests()
{
    std::vector<std::string> damaged;
    const size_t keys[] = { 0x30, keyManifestV2().size() - keySignatureV2().size() };
    const std::string manifests[] = { keyManifestV1(keyManifestSignature65537), keyManifestV2() };
    const size_t hashSizes[] = { 0x0E, 0x22 };
    for (size_t i = 0; i < 2; i++) {
        std::string changed = manifests[i];
        changed[keys[i] + 3] = 0x20;
        damaged.push_back(changed);
        changed = manifests[i];
        put(changed, keys[i] + 10 + 256 + 3, 3072, 2);
        damaged.push_back(changed);
        changed = manifests[i];
        put(changed, keys[i] + 1, 2, 2);
        damaged.push_back(changed);
        damaged.push_back(manifests[i].substr(0, manifests[i].size() - 0x20));
        changed = manifests[i];
        put(changed, hashSizes[i], 0x30, 2);
        damaged.push_back(changed);
    }
    // More hashes than there is room for, and a total size, which version 2 leaves at 0
    std::string changed = keyManifestV2();
    put(changed, 0x16, 2, 2);
    damaged.push_back(changed);
    changed = keyManifestV2();
    put(changed, 0x0A, 0x18, 2);
    damaged.push_back(changed);
    return damaged;
}

TEST_CASE("A damaged key manifest makes no item, and is an error where the FIT leads to it")
{
    const std::vector<std::string> damaged = damagedManifests();
    for (size_t i = 0; i < damaged.size(); i++) {
        CAPTURE(i);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(componentImage(damaged[i])) == U_SUCCESS);
        CHECK(countItems(model, Types::BootGuardKeyManifest) == 0);
        CHECK_FALSE(hasMessage(parser, "Manifest"));

        TreeModel listedModel;
        FfsParser listedParser(&listedModel);
        REQUIRE(
            listedParser.parse(manifestImage(std::vector<std::string>(1, damaged[i]), std::vector<size_t>(1, 0),
                                             INTEL_FIT_TYPE_BOOT_GUARD_KEY_MANIFEST))
            == U_SUCCESS);
        CHECK(messageLevel(listedParser, "Unable to parse Key Manifest") == MessageLevels::Error);
        CHECK(listedParser.getPublicKeys().empty());
    }
}

TEST_CASE("A key manifest signed with exponent 17 is valid, though its key states 10001h")
{
    const std::vector<size_t> listed(1, 0);
    std::string changed = keyManifestV1(keyManifestSignature17);
    changed[0x20] = '\x5B';
    const struct {
        std::string manifest;
        const char* check;
        bool message;
    } cases[] = {
        { keyManifestV1(keyManifestSignature17), "valid with exponent 11h\n  the key states 10001h\n", false },
        { keyManifestV1(keyManifestSignature65537), "valid\n", false },
        { changed, "invalid\n", true },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(manifestImage(std::vector<std::string>(1, cases[i].manifest), listed,
                                           INTEL_FIT_TYPE_BOOT_GUARD_KEY_MANIFEST))
                == U_SUCCESS);
        CHECK(str(parser.getSecurityInfo()).find(std::string("Key manifest signature: ") + cases[i].check)
              != std::string::npos);
        CHECK(hasMessage(parser, "Boot Guard Key Manifest signature is invalid") == cases[i].message);
        const UModelIndex manifest = fitTarget(model, 1);
        CHECK(model.type(manifest) == Types::BootGuardKeyManifest);
        CHECK((str(model.info(manifest)) + "\n").find(std::string("\nKey manifest signature: ") + cases[i].check)
              != std::string::npos);
        const std::vector<INTEGRITY_RECORD> integrity = integrityOf(model, manifest);
        REQUIRE(integrity.size() == 1);
        const UINT8 result = cases[i].message ? IntegrityResults::Invalid : IntegrityResults::Valid;
        CHECK(integrity[0].result == result);
        CHECK(isCoveredBySignature(model, manifest, integrity[0].size,
                                   model.fullSize(manifest) - integrity[0].size, result));
    }
}

// A key manifest of version 2 with these hashes, each with its usage, and a signature that is wrong
static std::string keyManifestWithHashes(const std::vector<std::pair<UINT64, std::string>> & hashes)
{
    const std::string first = keyManifestV2();
    std::string manifest = first.substr(0, 0x18);
    for (size_t i = 0; i < hashes.size(); i++) {
        std::string header(12, '\0');
        put(header, 0, hashes[i].first, 8);
        put(header, 8, TCG_HASH_ALGORITHM_ID_SHA256, 2);
        put(header, 10, hashes[i].second.size(), 2);
        manifest += header + hashes[i].second;
    }
    put(manifest, 0x0C, manifest.size(), 2);
    put(manifest, 0x16, hashes.size(), 2);
    return manifest + keySignatureV2();
}

static void parseListed(FfsParser & parser, const std::string & manifest)
{
    REQUIRE(parser.parse(manifestImage(std::vector<std::string>(1, manifest), std::vector<size_t>(1, 0),
                                       INTEL_FIT_TYPE_BOOT_GUARD_KEY_MANIFEST))
            == U_SUCCESS);
}

TEST_CASE("The hashes of a key manifest say what their keys sign")
{
    const struct {
        UINT64 usage;
        const char* line;
    } usages[] = { { 0x01, "\nUsage flags: 0000000000000001h (boot policy), SHA256: " },
                   { 0x02, "\nUsage flags: 0000000000000002h (FIT patch manifest), SHA256: " },
                   { 0x04, "\nUsage flags: 0000000000000004h (ACM manifest), SHA256: " },
                   { 0x08, "\nUsage flags: 0000000000000008h (SDEV), SHA256: " },
                   { 0x10, "\nUsage flags: 0000000000000010h (PFR root key), SHA256: " },
                   { 0x20, "\nUsage flags: 0000000000000020h, SHA256: " } };
    std::vector<std::pair<UINT64, std::string>> hashes;
    for (size_t i = 0; i < 6; i++)
        hashes.push_back(std::make_pair(usages[i].usage, std::string(32, (char)('1' + i))));
    TreeModel model;
    FfsParser parser(&model);
    parseListed(parser, keyManifestWithHashes(hashes));
    const std::string info = str(parser.getSecurityInfo());
    CHECK(info.find("\nHash count: 0006h\nKM hashes:\n") != std::string::npos);
    for (size_t i = 0; i < 6; i++) {
        CAPTURE(i);

        std::string digits;
        for (size_t j = 0; j < 32; j++)
            digits += std::string("3") + (char)('1' + i);
        CHECK(info.find(usages[i].line + digits + "\n") != std::string::npos);
    }
}

TEST_CASE("A key manifest without hashes is an error")
{
    TreeModel model;
    FfsParser parser(&model);
    parseListed(parser, keyManifestWithHashes(std::vector<std::pair<UINT64, std::string>>()));
    CHECK(str(parser.getSecurityInfo()).find("\nKM hashes: N/A\n") != std::string::npos);
    CHECK(messageLevel(parser, "Key Manifest without KM hashes") == MessageLevels::Error);
}

TEST_CASE("A key manifest has at most one hash for each of its usages")
{
    for (UINT32 count = INTEL_KEY_MANIFEST_MAX_HASHES; count <= INTEL_KEY_MANIFEST_MAX_HASHES + 1; count++) {
        CAPTURE(count);
        std::string manifest = keyManifestV2();
        const size_t hashSize = sizeof(INTEL_KEY_MANIFEST_HASH_HEADER) + SHA256_HASH_SIZE;
        const std::string hash = manifest.substr(sizeof(INTEL_KEY_MANIFEST_V2_HEADER), hashSize);
        for (UINT32 i = 1; i < count; i++)
            manifest.insert(sizeof(INTEL_KEY_MANIFEST_V2_HEADER), hash);
        put(manifest, offsetof(INTEL_KEY_MANIFEST_V2_HEADER, HashCount), count, 2);
        put(manifest, offsetof(INTEL_KEY_MANIFEST_V2_HEADER, Header.KeySignatureOffset),
            sizeof(INTEL_KEY_MANIFEST_V2_HEADER) + count * hashSize, 2);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(componentImage(manifest)) == U_SUCCESS);
        const size_t expected = count == INTEL_KEY_MANIFEST_MAX_HASHES ? 1 : 0;
        CHECK(countItems(model, Types::BootGuardKeyManifest) == expected);
    }
}

TEST_CASE("The Security tab shows the hashes of a key manifest's key that fuses can hold")
{
    TreeModel model;
    FfsParser parser(&model);
    parseListed(parser, keyManifestV2());
    const std::string modulus(256, '\xC3');
    const std::string key = modulus + std::string("\x01\0\x01\0", 4);
    const struct {
        const char* what;
        std::string data;
        UINT16 algorithm;
    } hashes[] = { { "modulus only, SHA256", modulus, TCG_HASH_ALGORITHM_ID_SHA256 },
                   { "modulus only, SHA384", modulus, TCG_HASH_ALGORITHM_ID_SHA384 },
                   { "modulus+exponent, SHA256", key, TCG_HASH_ALGORITHM_ID_SHA256 },
                   { "modulus+exponent, SHA384", key, TCG_HASH_ALGORITHM_ID_SHA384 } };
    for (size_t i = 0; i < 4; i++) {
        CAPTURE(i);
        const std::string line = std::string("\nKey manifest public key hash (")
            + hashes[i].what
            + "): "
            + str(hexBytes(byteString(hashOf(hashes[i].algorithm, toBytes(hashes[i].data)))))
            + "\n";
        CHECK(str(parser.getSecurityInfo()).find(line) != std::string::npos);
    }
}

TEST_SUITE_END();

}
