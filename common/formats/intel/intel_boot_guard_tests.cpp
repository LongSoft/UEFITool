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
#include "intel_key_manifest.h"
#include "intel_key_signature.h"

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

// A key made for this test, whose private part is lost, and its PKCS#1 v1.5 signatures with SHA-256 of the two
// manifests below. Big-endian
static const char* chainModulus =
    "A7B169D0B20AC8C71DDEDBF8C3555ADDF8965329BDFC930325CEFDA23D73F49264763425BDDB11F6898DE2EE39E47AFB"
    "51E26D550D86D713A9DF80673AD079A10A5663BB1DDE600630F7EB5FF90A12DE75F297876FC5328302E265F52257D7FE"
    "FAFCD0EAA5849CFD4FA6029AEF6BDCE849F17FE196A7D1106429099B24033F815EDB123301DDD849906F79FD9F8A24C3"
    "606EA8A3D2907C2C4E6CDEE7764B2701BCA8F79E913940887E84AFB9150771D9524156CDCB56AE22B475F9DA8D818A46"
    "610443CC3BD8C0A709F0B5EE3F7A69F8F2B5C059A7F39F9B8E476ABBF1A9055ED2D2804F2B47CB4C97FFE3C86B51733C"
    "508617185FEFE9F05A831C023B4D7C37";
static const char* chainKeyManifestSignature =
    "5E29F735A07142F2D2920BF5CAB178550BCA3083BA252DA86F82385E78E65580F99FBF7B96E6B4DDA93D8583A86E3782"
    "89286CF1B0B6FF34BF0BF5613E52AF7ADFAB765A530D8BC4E6A825346C396C289E90E304446C034940D64C8D8B6C7A4E"
    "59C061CE17DA0863FCB0505924CA5A7BD183CD08C2AAC8DF4E97ED11D95C987D4962B90E2C69607D477846289C4AAAD6"
    "5DAB12610F31B5B2730C839F2E423BE890D3873A56CE724EC5ABE9103FD07AAAE736EC13238D4BA4CDBE838559F5C819"
    "78BD8DA1195DF038F46EA4F4C135B9E17C4BA8A0104AE9E48E0F9B02490F030AA730E9B971F388C31A43ABCEC0A8606B"
    "2E305F1175FBA5D1C0C16BA180BCC08A";
static const char* chainPolicySignature =
    "92B3AB3B5CB014929A9ADE859E110993B1A8CFBD83233E952DAB24112A6D5560AFC19E833533BD65DD63E849F84AC2FC"
    "2236B807D92F71AF3AF67EAC93BC170EEA8DB96E7E8B60D915E874763AFDFF11068AEE2B3DEC029731EFD94C273944C0"
    "00E6BD204ED4FD2523EC2582D5A12D4B7D0AE85D41517FBBC253EB2E3FA9F60BBC211056BBCCD07FFF21BE85BF18D494"
    "82B65D66448988BA92B641D1F45C0D842E13F178D0BE960AE57F983AE5C1513F91012BA784CF263B524B922890ED8269"
    "C0EC49CC6792AC2B88AF87D64F74E8734942B8CED7B9AA5D55E97570BB02E7A2175C8CEEDC231AFB3FBBA6D60B864F60"
    "4695C527A35CEE0698F9179D91806CD1";

// The end of a manifest: the key, and a signature by it
static std::string chainKeySignature(const char* signatureHex)
{
    const std::string modulus = bytesOfHex(chainModulus);
    const std::string signature = bytesOfHex(signatureHex);
    std::string end = keySignatureV2();
    end.replace(sizeof(INTEL_BOOT_GUARD_KEY_HEADER) + sizeof(UINT32), modulus.size(),
                std::string(modulus.rbegin(), modulus.rend()));
    end.replace(end.size() - signature.size(), signature.size(), signature);
    return end;
}

static std::string sha256Text(const std::string & data)
{
    UINT8 hash[SHA256_HASH_SIZE];
    sha256(data.data(), (unsigned long)data.size(), hash);
    return std::string(reinterpret_cast<const char*>(hash), sizeof(hash));
}

// A Key Manifest with the hash of the key above, signed with it
static std::string chainKeyManifest()
{
    const std::string modulus = bytesOfHex(chainModulus);
    std::string manifest =
        keyManifestV1(keyManifestSignature65537).substr(0, sizeof(INTEL_KEY_MANIFEST_V1_HEADER));
    manifest += sha256Text(std::string(modulus.rbegin(), modulus.rend()));
    return manifest + chainKeySignature(chainKeyManifestSignature);
}

// A Boot Policy with the hash of these data, signed with the same key
static std::string chainPolicy(const std::string & data)
{
    const UINT32 address = topAddress(0x10000 + data.size(), 0);
    const std::string policy =
        bootPolicyV1(sha256Text(data), SegmentList(1, std::make_pair(address, (UINT32)data.size())));
    return policy.substr(0, policy.size() - keySignatureV2().size()) + chainKeySignature(chainPolicySignature);
}

TEST_CASE("A Boot Policy protects the IBB as a signature does only if the whole chain above it is valid")
{
    const std::string ibb = ffsVolume(std::vector<std::string>(1, ffsFile(0x51, EFI_FV_FILETYPE_RAW, "Text")));
    const std::string keyManifest = chainKeyManifest();
    const std::string policy = chainPolicy(ibb);
    std::string badKeyManifest = keyManifest;
    std::string badPolicy = policy;
    badKeyManifest[badKeyManifest.size() - 1] ^= 1;
    badPolicy[badPolicy.size() - 1] ^= 1;
    const struct {
        std::string keyManifest;
        std::string policy;
        UINT8 policyResult;
        UINT8 ibbKind;
    } cases[] = {
        { keyManifest, policy, IntegrityResults::Valid, CoverageKinds::Signature },
        { keyManifest, badPolicy, IntegrityResults::Invalid, CoverageKinds::Hash },
        // The policy is signed with another key than the one the Key Manifest has the hash of
        { keyManifestV1(keyManifestSignature65537), policy, IntegrityResults::Invalid, CoverageKinds::Hash },
        // Anyone could have put the hash of that key there
        { badKeyManifest, policy, IntegrityResults::Valid, CoverageKinds::Hash },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const UByteArray image = toBytes(ibb) + bootGuardChainImage(cases[i].keyManifest, cases[i].policy);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        const UModelIndex policyItem = firstItem(model, Types::BootGuardBootPolicy);
        REQUIRE(policyItem.isValid());
        CHECK(model.coverageKind(policyItem) == CoverageKinds::Signature);
        CHECK(model.coverageResult(policyItem) == cases[i].policyResult);
        const UModelIndex volume = firstItem(model, Types::Volume);
        REQUIRE(model.base(volume) == 0);
        CHECK(model.coverage(volume) == ItemCoverage::Full);
        CHECK(model.coverageResult(volume) == IntegrityResults::Valid);
        CHECK(model.coverageKind(volume) == cases[i].ibbKind);
    }
}

TEST_SUITE_END();

}
