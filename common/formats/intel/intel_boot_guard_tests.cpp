/* intel_boot_guard_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of what the parts of Intel's Boot Guard have in common.
 */

#include <cstdio>
#include <string>
#include <utility>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../crypto/sha2.h"
#include "../../databases.h"
#include "../../ffsparser.h"
#include "../../parserinvariants.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "../../utility.h"
#include "../uefi/uefi_file.h"
#include "intel_boot_guard.h"
#include "intel_fit.h"

namespace {

TEST_SUITE_BEGIN("intel_boot_guard");

// A startup ACM with a key of these bytes
static std::string acmWithKey(const char key)
{
    std::string acm = acmV3(ACM_V3_HEADER_DWORDS + 0x40, 4 * (ACM_V3_HEADER_DWORDS + 0x40));
    acm.replace(0x80, 0x180, std::string(0x180, key));
    return acm;
}

// A volume whose FIT lists both ACMs
static UByteArray twoAcmsImage(const std::string & first, const std::string & second)
{
    std::vector<std::string> files;
    files.push_back(ffsFile(0x47, EFI_FV_FILETYPE_RAW, first + second));
    std::vector<std::pair<UINT64, UINT8>> entries;
    entries.push_back(std::make_pair((UINT64)topAddress(0x10000, 0x60), (UINT8)INTEL_FIT_TYPE_STARTUP_AC_MODULE));
    entries.push_back(
        std::make_pair((UINT64)topAddress(0x10000, 0x60 + first.size()), (UINT8)INTEL_FIT_TYPE_STARTUP_AC_MODULE));
    const size_t fitOffset = 0x48 + ((files[0].size() + 7) & ~(size_t)7) + 0x18;
    files.push_back(ffsFile(0x46, EFI_FV_FILETYPE_RAW, fitTable(entries)));
    return toBytes(topVolume(files, topAddress(0x10000, fitOffset)));
}

TEST_CASE("The first public key of each part of Boot Guard is kept for the export")
{
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(twoAcmsImage(acmWithKey('\x11'), acmWithKey('\x33'))) == U_SUCCESS);
    const std::vector<std::pair<UString, UByteArray>> keys = parser.getPublicKeys();
    REQUIRE(keys.size() == 1);
    CHECK(str(keys[0].first) == "ACM");
    CHECK((keys[0].second == rsaPublicKeyPem(std::string(0x180, '\x11'), 0x10001)));

    // The keys of one image aren't those of the next
    REQUIRE(parser.parse(toBytes(topVolume(std::vector<std::string>()))) == U_SUCCESS);
    CHECK(parser.getPublicKeys().empty());
}

TEST_CASE("A leaked key is a warning, and a line in the info of the item and in the Security tab")
{
    const char path[] = "intel_boot_guard_tests.pem";
    std::vector<std::pair<UString, UByteArray>> leaked;
    leaked.push_back(
        std::make_pair(UString("Test key, not secret"), rsaPublicKeyPem(std::string(0x180, '\x11'), 0x10001)));
    REQUIRE(keyDatabaseExportToFile(path, leaked) == U_SUCCESS);
    initKeyDatabase(path);
    std::remove(path);

    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(twoAcmsImage(acmWithKey('\x11'), acmWithKey('\x33'))) == U_SUCCESS);
    CHECK(messageLevel(parser,
                       "Opened image uses a leaked Boot Guard ACM key (Test key, not secret), rendering its "
                       "Boot Guard useless")
          == MessageLevels::Warning);
    CHECK(str(parser.getSecurityInfo()).find("ACM public key is leaked: Test key") != std::string::npos);
    const UModelIndex acm = firstItem(model, Types::IntelAcm);
    REQUIRE(acm.isValid());
    CHECK(str(model.info(acm)).find("\nACM public key is leaked: Test key") != std::string::npos);
    initKeyDatabase(path); // Which is gone, so that the other tests have no leaked keys
}

// A volume ending at 4 GB with a Key Manifest, a Boot Policy and a FIT that lists both
static UByteArray bootGuardChainImage(const std::string & keyManifest, const std::string & policy)
{
    std::vector<std::string> files;
    files.push_back(ffsFile(0x41, EFI_FV_FILETYPE_RAW, keyManifest));
    files.push_back(ffsFile(0x42, EFI_FV_FILETYPE_RAW, policy));
    const size_t policyOffset = 0x48 + ((0x18 + keyManifest.size() + 7) & ~(size_t)7) + 0x18;
    const size_t fitOffset = policyOffset + ((policy.size() + 7) & ~(size_t)7) + 0x18;
    const UINT8 types[] = { INTEL_FIT_TYPE_BOOT_GUARD_KEY_MANIFEST, INTEL_FIT_TYPE_BOOT_GUARD_BOOT_POLICY };
    std::vector<std::pair<UINT64, UINT8>> entries;
    entries.push_back(std::make_pair((UINT64)topAddress(0x10000, 0x60), types[0]));
    entries.push_back(std::make_pair((UINT64)topAddress(0x10000, policyOffset), types[1]));
    files.push_back(ffsFile(0x46, EFI_FV_FILETYPE_RAW, fitTable(entries, 0)));
    return toBytes(topVolume(files, topAddress(0x10000, fitOffset)));
}

TEST_CASE("The hash in the Key Manifest is checked against the key the Boot Policy is signed with")
{
    // The hash covers the modulus of keySignatureV2's key alone
    const std::string modulus(256, '\xC3');
    UINT8 computed[SHA256_HASH_SIZE];
    sha256(modulus.data(), (unsigned long)modulus.size(), computed);
    const std::string hash(reinterpret_cast<const char*>(computed), SHA256_HASH_SIZE);

    const std::string policyV1 = bootPolicyV1(std::string(32, '\x5A'), SegmentList());
    const std::string policyV2 = bootPolicyV2(TCG_HASH_ALGORITHM_ID_SHA256, std::string(32, '\x5A'));
    const std::string otherV1 = keyManifestV1(keyManifestSignature65537);
    const std::string otherV2 = keyManifestV2();
    std::string rightV1 = otherV1;
    std::string rightV2 = otherV2;
    rightV1.replace(16, hash.size(), hash);
    rightV2.replace(36, hash.size(), hash);
    // A hash algorithm that isn't known, and a hash for something else than the Boot Policy
    std::string unknown = rightV2;
    std::string unrelated = rightV2;
    put(unknown, 32, 0x99, 2);
    put(unrelated, 24, 0x10, 8);

    const struct {
        std::string keyManifest;
        std::string policy;
        const char* check;
        bool message;
    } cases[] = {
        { rightV1, policyV1, "valid\n", false },
        { otherV1, policyV1, "invalid\n", true },
        { rightV2, policyV2, "valid\n", false },
        { otherV2, policyV2, "invalid\n", true },
        { unknown, policyV2, "not verified, Unknown 0099h isn't supported\n", false },
        { unrelated, policyV2, "not verified, the manifest has no hash\n", false },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const UByteArray image = bootGuardChainImage(cases[i].keyManifest, cases[i].policy);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        const std::string line = std::string("\nBoot policy key hash: ") + cases[i].check;
        CHECK(str(parser.getSecurityInfo()).find("\nIntel Boot Guard chain of trust" + line) != std::string::npos);
        // Both ends of the link say whether it holds
        const UINT8 types[] = { Types::BootGuardKeyManifest, Types::BootGuardBootPolicy };
        for (int j = 1; j <= 2; j++) {
            CAPTURE(j);
            const UModelIndex manifest = fitTarget(model, j);
            CHECK(model.type(manifest) == types[j - 1]);
            CHECK((str(model.info(manifest)) + "\n").find(line) != std::string::npos);
        }
        CHECK(hasMessage(parser, "Boot Policy key hash stored in Key Manifest differs") == cases[i].message);
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_SUITE_END();

}
