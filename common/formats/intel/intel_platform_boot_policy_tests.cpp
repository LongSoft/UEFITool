/* intel_platform_boot_policy_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the parser of Intel's Platform Boot Policies.
 */

#include <string>
#include <utility>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../crypto/sha2.h"
#include "../../ffsparser.h"
#include "../../parserinvariants.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "../../utility.h"
#include "../uefi/uefi_file.h"
#include "intel_platform_boot_policy.h"

namespace {

TEST_SUITE_BEGIN("intel_platform_boot_policy");

// A policy of the elements
static std::string platformBootPolicy(const std::string & elements)
{
    std::string policy(sizeof(INTEL_PLATFORM_BOOT_POLICY_HEADER), '\0');
    policy += elements;
    put(policy, 0, policy.size(), 4);
    return policy;
}

static std::string element(const std::string & signature, const std::string & data)
{
    std::string size(4, '\0');
    put(size, 0, data.size(), 4);
    return signature + size + data;
}

static std::string btgcElement(const std::string & keyHash)
{
    return element("BTGC", std::string("\x01\x00\x01\xD9\x4F\xC0\x0B\x00\x00\x80\x44\x00", 12) + keyHash);
}

// A volume ending at 4 GB with the policy, which has blank room behind it in its file, a key manifest of version 2
// that is signed with keySignatureV2's key, and a FIT that lists both
static UByteArray policyImage(const std::string & policy)
{
    std::string manifest = std::string("__KEYM__") + std::string(16, '\0');
    manifest[8] = 0x21;
    put(manifest, 12, manifest.size(), 2);
    manifest[17] = 0x10;
    put(manifest, 20, TCG_HASH_ALGORITHM_ID_SHA384, 2);
    manifest += keySignatureV2();

    // The policy file's body is at 60h, the manifest file's follows it, then the FIT file's
    const std::string policyFile = policy + std::string(0x10, '\xFF');
    std::vector<std::string> files;
    files.push_back(ffsFile(0x41, EFI_FV_FILETYPE_RAW, policyFile));
    files.push_back(ffsFile(0x42, EFI_FV_FILETYPE_RAW, manifest));
    const size_t manifestOffset = 0x48 + ((0x18 + policyFile.size() + 7) & ~(size_t)7) + 0x18;
    const size_t fitOffset = manifestOffset + ((manifest.size() + 7) & ~(size_t)7) + 0x18;
    std::vector<std::pair<UINT64, UINT8>> entries;
    entries.push_back(
        std::make_pair((UINT64)topAddress(0x10000, 0x60), (UINT8)INTEL_FIT_TYPE_PLATFORM_BOOT_POLICY));
    const UINT8 manifestType = INTEL_FIT_TYPE_BOOT_GUARD_KEY_MANIFEST;
    entries.push_back(std::make_pair((UINT64)topAddress(0x10000, manifestOffset), manifestType));
    files.push_back(ffsFile(0x46, EFI_FV_FILETYPE_RAW, fitTable(entries, 0)));
    return toBytes(topVolume(files, topAddress(0x10000, fitOffset)));
}

TEST_CASE("A Platform Boot Policy in a raw area is an item, whether or not a FIT lists it")
{
    const std::string btgc = btgcElement(std::string(SHA384_HASH_SIZE, 'Z'));
    const std::string policy = platformBootPolicy(btgc + element("NACC", std::string(0x8C, '\x5A')));
    const UByteArray image = componentImage(policy);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    REQUIRE(countItems(model, Types::PlatformBootPolicy) == 1);
    const UModelIndex item = firstItem(model, Types::PlatformBootPolicy);
    CHECK(model.name(item) == UString("Platform boot policy"));
    CHECK(model.text(item).isEmpty());
    CHECK(model.header(item).size() == (int)sizeof(INTEL_PLATFORM_BOOT_POLICY_HEADER));
    CHECK(model.full(item) == toBytes(policy));
    CHECK(str(model.info(item))
              .find("\nTotal size: ECh (236)\nElement: BTGC, data size 3Ch\nElement: NACC, data size 8Ch")
          != std::string::npos);
    CHECK_FALSE(model.fixed(item.parent()));
    CHECK(parser.getSecurityInfo().isEmpty());
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("Data that only holds the signature of a Platform Boot Policy's element is no policy")
{
    const std::string btgc = btgcElement(std::string(SHA384_HASH_SIZE, 'Z'));
    std::string notZero = platformBootPolicy(btgc);
    notZero[sizeof(INTEL_PLATFORM_BOOT_POLICY_HEADER) - 1] = 1;
    std::string tooLong = platformBootPolicy(btgc + std::string(4, '\x5A'));
    std::string cut = platformBootPolicy(btgc + element("NACC", "1234"));
    put(cut, 0, cut.size() - 1, 4);
    const std::string shortHash = platformBootPolicy(element("BTGC", std::string(0x3B, 'Z')));
    const std::string large =
        platformBootPolicy(btgc + element("NACC", std::string(INTEL_PLATFORM_BOOT_POLICY_MAX_SIZE, 'Z')));
    const std::string policies[] = { notZero, tooLong, cut, shortHash, large };
    for (size_t i = 0; i < sizeof(policies) / sizeof(policies[0]); i++) {
        CAPTURE(i);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(componentImage(policies[i])) == U_SUCCESS);
        CHECK(countItems(model, Types::PlatformBootPolicy) == 0);
    }
}

TEST_CASE("The key hash of a Platform Boot Policy is compared with the key of the key manifest")
{
    const std::string key = std::string(256, '\xC3') + std::string("\x01\x00\x01\x00", 4);
    UINT8 hash[SHA384_HASH_SIZE];
    sha384(key.data(), (unsigned long)key.size(), hash);
    const std::string keyHash(reinterpret_cast<const char*>(hash), SHA384_HASH_SIZE);

    const UByteArray image = policyImage(platformBootPolicy(btgcElement(keyHash)));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(fitEntryInfo(model, 1).find("\nLocal offset: 00000000h\nTotal size: 58h (88)\nKey hash: valid\n")
          != std::string::npos);
    CHECK(parser.getSecurityInfo().contains("Element: BTGC, data size 3Ch\nUnknown: 010001D94FC00B0000804400\n"));
    CHECK_FALSE(hasMessage(parser, "Platform Boot Policy"));
    // The entry leads to the policy, and both say what came out
    const UModelIndex policy = fitTarget(model, 1);
    CHECK(model.type(policy) == Types::PlatformBootPolicy);
    CHECK((str(model.info(policy)) + "\n").find("\nKey hash: valid\n") != std::string::npos);
    CHECK(model.fixed(policy.parent()));
    CHECK(ParserInvariants(&model).verify(image).empty());

    const UByteArray other = policyImage(platformBootPolicy(btgcElement(std::string(SHA384_HASH_SIZE, 'Z'))));
    TreeModel otherModel;
    FfsParser otherParser(&otherModel);
    REQUIRE(otherParser.parse(other) == U_SUCCESS);
    CHECK(fitEntryInfo(otherModel, 1).find("\nTotal size: 58h (88)\nKey hash: invalid\n") != std::string::npos);
    CHECK((str(otherModel.info(fitTarget(otherModel, 1))) + "\n").find("\nKey hash: invalid\n")
          != std::string::npos);
    CHECK(hasMessage(otherParser, "Platform Boot Policy key hash differs"));
}

TEST_CASE("Other elements of a Platform Boot Policy are shown with their signatures and sizes")
{
    const std::string other = element("WXYZ", std::string(0x10, '\x5A')) + element("AB\x01\x02", std::string());
    const std::string empty = element("BTGC", std::string());
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(policyImage(platformBootPolicy(other + empty))) == U_SUCCESS);
    const std::string info = str(parser.getSecurityInfo());
    CHECK(info.find("\nTotal size: 3Ch\nElement: WXYZ, data size 10h\nElement: 02014241h, data size 0h\n"
                    "Element: BTGC, data size 0h\n")
          != std::string::npos);
    // Without a key hash nothing is compared
    CHECK(fitEntryInfo(model, 1).find("\nTotal size: 3Ch (60)") != std::string::npos);
    CHECK(fitEntryInfo(model, 1).find("Key hash") == std::string::npos);
    CHECK_FALSE(hasMessage(parser, "Platform Boot Policy"));
}

TEST_CASE("An element that runs past its Platform Boot Policy is an error, and those in front of it are shown")
{
    std::string cut = element("ABCD", std::string(8, '\x5A'));
    cut[4] = 9;
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(policyImage(platformBootPolicy(element("WXYZ", "1234") + cut))) == U_SUCCESS);
    CHECK(messageLevel(parser, "Platform Boot Policy element at 20h runs past the policy")
          == MessageLevels::Error);
    CHECK(parser.getSecurityInfo().contains("Element: WXYZ, data size 4h"));
    CHECK_FALSE(parser.getSecurityInfo().contains("Element: ABCD"));
}

TEST_CASE("A Platform Boot Policy has to fit in its item and can't have countless elements")
{
    std::string tooBig = platformBootPolicy(btgcElement(std::string(SHA384_HASH_SIZE, 'Z')));
    put(tooBig, 0, tooBig.size() + 0x11, 4); // One byte more than its file has
    std::string tooSmall = platformBootPolicy(std::string());
    put(tooSmall, 0, tooSmall.size() - 1, 4);
    std::string countless;
    for (int i = 0; i <= INTEL_PLATFORM_BOOT_POLICY_MAX_ELEMENTS; i++)
        countless += element("WXYZ", std::string());
    const std::string policies[] = { tooBig, tooSmall, platformBootPolicy(countless) };
    for (size_t i = 0; i < 3; i++) {
        CAPTURE(i);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(policyImage(policies[i])) == U_SUCCESS);
        CHECK(messageLevel(parser, "Platform Boot Policy doesn't fit in its item") == MessageLevels::Error);
        CHECK_FALSE(parser.getSecurityInfo().contains("Platform Boot Policy found"));
    }
}

TEST_SUITE_END();

}
