/* intel_me_manifest_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the manifests of Intel's ME, TXE and CSE firmware.
 */

#include <cstddef>
#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/me_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffs.h"
#include "../../ffsparser.h"
#include "../../messagenumbers.h"
#include "../../parserinvariants.h"
#include "../../records.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "intel_cse_extension.h"
#include "intel_me_manifest.h"

TEST_SUITE_BEGIN("intel_me_manifest");

TEST_CASE("A manifest's header is its item's header, and its info lists the header's fields")
{
    // The manifest of codePartition is at 40h, with its extensions behind a header of 80h bytes
    std::string partition = codePartition("FTPR", 2, CPD_EXT_TYPE_PARTITION_INFO, 0x1000, 0x1000);
    const size_t manifest = 0x40;
    put(partition, manifest + offsetof(CPD_MANIFEST_HEADER, HeaderVersion), 0x10000, 4);
    put(partition, manifest + offsetof(CPD_MANIFEST_HEADER, Date), 0x20230113, 4);
    put(partition, manifest + offsetof(CPD_MANIFEST_HEADER, VersionMajor), 16, 2);
    put(partition, manifest + offsetof(CPD_MANIFEST_HEADER, VersionMinor), 1, 2);
    put(partition, manifest + offsetof(CPD_MANIFEST_HEADER, VersionBugfix), 30, 2);
    put(partition, manifest + offsetof(CPD_MANIFEST_HEADER, VersionBuild), 2307, 2);
    put(partition, manifest + offsetof(CPD_MANIFEST_HEADER, SecurityVersion), 5, 4);

    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(partition)) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(toBytes(partition)).empty());
    const UModelIndex item = firstOfSubtype(model, Types::CpdPartition, Subtypes::ManifestCpdPartition);
    REQUIRE(item.isValid());
    CHECK(str(model.name(item)) == "FTPR.man");
    CHECK(model.header(item).size() == sizeof(CPD_MANIFEST_HEADER));
    CHECK(countItems(model, Types::CpdExtension, item) == 2);
    const std::string info = str(model.info(item));
    CHECK(info.find("\nHeader type: 4\nHeader length: 80h (128)\nHeader version: 10000h\n") != std::string::npos);
    CHECK(info.find("\nDate: 20230113h\n") != std::string::npos);
    CHECK(info.find("\nVersion: 16.1.30.2307\nSecurity version number: 5\n") != std::string::npos);
    CHECK(info.find("leaked") == std::string::npos);
}

// The PKCS#1 v1.5 signature with SHA-256, and the PSS signature with SHA-384, of the manifest of
// signedPartition, made with the published test key of manifestKeyModulus. Big-endian
static const char* manifestPkcs1Signature =
    "A721DC13049219084E623E5A51BBC9A1495BAF18FAF70FEC1716D603C19C35B1B38DA6B82B431F01ED449BD1AECB9E02"
    "F8A89DED2F7E78ED2782263D97C02941C37944C4EC537FDA9B7B7A9CF120C9A728982EACC7663C58B30A65D063E05FB0"
    "F5E9FA66FFAC0B8759C3D8A1E0BEEBFFA33F6C0A3956BCD1DA3D742D5EA054F1719F4C1540DAEA95F25F510DE7945B9C"
    "0C448F20763C03AA0C2ED76C240C14DB6B1F46310694501BC1CB72105FEC2D827BD41DE0978FDDD358A7DD5A5438F612"
    "6FE219B41DDF3FD9A2B61B208D70B42C4B82A180AAF552356B442FE298B4161A25FE067ABF618B9311F6A63D9C3A6814"
    "BA51ECC41C363D8F6DCABAF0EDEF8F37";
static const char* manifestPssSignature =
    "4F0B44FFD38AF1E6E7280F66331800839673E98AAC15D8AF4FA9892A703BF887FBBC82F1168BECD97251E2563DF72013"
    "244DB318C590AF6445DEC803BF970EB55B8401EA2B9EB77FBF1106CC3A85E6D3C2F0EF45ADE60D21CB32E6C73798825C"
    "304CAC7C958905B6E01FA0DC0B3CA0DA0BD6D8CB8E1305088BC4191BA00FCB919190869A5BDF1EB557BDBCF326C5C27A"
    "A3DBB55B06650EF87E83A49F329E861262B9ECAD49CF9F0B43FFCCF7C23D467634AC6EC3E1B28319BE39A3528A31CF45"
    "56330F4398EE047FEC34EE326FC076BAB00456585FC97C492B61BF2E49FE52F21612572787D14C05B7CEAD6A79F26F5B"
    "9589A1DF52213142C06AA1F99C62010E";

// The partition of codePartition, with the test key and the signature given in its manifest's header, behind
// which the extensions follow. The manifest is at 40h, the length of its entry at 24h
static std::string signedPartition(const UINT32 headerVersion, const std::string & signature)
{
    std::string partition = codePartition("FTPR", 2, CPD_EXT_TYPE_PARTITION_INFO, 0x1000, 0x1000);
    const size_t manifest = 0x40;
    const std::string modulus = bytesOfHex(manifestKeyModulus);
    std::string exponent(4, '\0');
    put(exponent, 0, 0x10001, 4);
    const std::string keyArea = std::string(modulus.rbegin(), modulus.rend())
        + exponent
        + std::string(signature.rbegin(), signature.rend());
    const size_t manifestSize =
        sizeof(CPD_MANIFEST_HEADER) + 0x10 + sizeof(CPD_EXT_PARTITION_INFO) + keyArea.size();
    partition.insert(manifest + sizeof(CPD_MANIFEST_HEADER), keyArea);
    partition.resize(0x1000);
    put(partition, 0x24, manifestSize, 4);
    put(partition, manifest + offsetof(CPD_MANIFEST_HEADER, HeaderLength),
        (sizeof(CPD_MANIFEST_HEADER) + keyArea.size()) / 4, 4);
    put(partition, manifest + offsetof(CPD_MANIFEST_HEADER, HeaderVersion), headerVersion, 4);
    put(partition, manifest + offsetof(CPD_MANIFEST_HEADER, Size), manifestSize / 4, 4);
    put(partition, manifest + offsetof(CPD_MANIFEST_HEADER, ModulusSize), modulus.size() / 4, 4);
    put(partition, manifest + offsetof(CPD_MANIFEST_HEADER, ExponentSize), 1, 4);
    return partition;
}

TEST_CASE("The RSA signature of a manifest covers its header up to the key and all behind the header")
{
    const std::string pkcs1 = bytesOfHex(manifestPkcs1Signature);
    const std::string pss = bytesOfHex(manifestPssSignature);
    const std::string zeros(pkcs1.size(), '\0');
    const struct {
        UINT32 headerVersion;
        const std::string & signature;
        bool zeroKey;
        size_t changed; // The offset of a byte changed in the partition, or 0
        const char* line;
        UINT8 result;     // Of the integrity records, or 0 for none
        UINT16 algorithm; // Of the hash they name
    } cases[] = {
        { ME_MANIFEST_HEADER_VERSION_PKCS1, pkcs1, false, 0, "RSA signature: valid", IntegrityResults::Valid,
          TCG_HASH_ALGORITHM_ID_SHA256 },
        { ME_MANIFEST_HEADER_VERSION_PKCS1, pkcs1, false, 0x40 + 0x284 + 0x1C, "RSA signature: invalid",
          IntegrityResults::Invalid, TCG_HASH_ALGORITHM_ID_SHA256 },
        { ME_MANIFEST_HEADER_VERSION_PKCS1, pkcs1, false, 0x40 + 0x24, "RSA signature: invalid",
          IntegrityResults::Invalid, TCG_HASH_ALGORITHM_ID_SHA256 },
        { ME_MANIFEST_HEADER_VERSION_PSS, pss, false, 0, "RSA signature: valid", IntegrityResults::Valid,
          TCG_HASH_ALGORITHM_ID_SHA384 },
        { ME_MANIFEST_HEADER_VERSION_PSS, pkcs1, false, 0, "RSA signature: invalid", IntegrityResults::Invalid,
          TCG_HASH_ALGORITHM_ID_SHA384 },
        { 0x20000, pkcs1, false, 0, "RSA signature: not verified, the header version is unknown",
          IntegrityResults::NotVerified, TCG_HASH_ALGORITHM_ID_SHA256 },
        { ME_MANIFEST_HEADER_VERSION_PKCS1, zeros, true, 0, "RSA signature: not set", 0, 0 },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string partition = signedPartition(cases[i].headerVersion, cases[i].signature);
        if (cases[i].zeroKey)
            partition.replace(0x40 + sizeof(CPD_MANIFEST_HEADER), 0x204, std::string(0x204, '\0'));
        if (cases[i].changed != 0)
            partition[cases[i].changed] ^= 1;
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(partition)) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(toBytes(partition)).empty());
        const UModelIndex item = firstOfSubtype(model, Types::CpdPartition, Subtypes::ManifestCpdPartition);
        REQUIRE(item.isValid());
        CHECK(str(model.info(item)).find(std::string("\nExponent size: 4h (4)\n") + cases[i].line)
              != std::string::npos);
        const bool invalid = cases[i].result == IntegrityResults::Invalid;
        CHECK((messagePosition(parser, MeMessages::ManifestSignatureInvalid) >= 0) == invalid);

        // The header up to the key and the extensions, as two parts of one group
        const std::vector<INTEGRITY_RECORD> parts = integrityOf(model, item);
        const size_t expectedParts = cases[i].result == 0 ? 0 : 2;
        REQUIRE(parts.size() == expectedParts);
        if (expectedParts == 0)
            continue;
        const UINT32 expected[2][2] = {
            { model.base(item), (UINT32)sizeof(CPD_MANIFEST_HEADER) },
            { model.base(item) + 0x284, 0x10 + (UINT32)sizeof(CPD_EXT_PARTITION_INFO) },
        };
        for (size_t j = 0; j < 2; j++) {
            CHECK(parts[j].offset == expected[j][0]);
            CHECK(parts[j].size == expected[j][1]);
            CHECK(parts[j].group == parts[0].group);
            CHECK(parts[j].mechanism == IntegrityMechanisms::MeManifestSignature);
            CHECK(parts[j].algorithm == cases[i].algorithm);
            CHECK(parts[j].result == cases[i].result);
        }
    }
}

TEST_SUITE_END();
