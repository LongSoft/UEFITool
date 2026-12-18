/* intel_fsp_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the parser of the boot manifest of Intel's FSP.
 */

#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../crypto/sha2.h"
#include "../../ffsparser.h"
#include "../../parserinvariants.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "../uefi/uefi_file.h"
#include "intel_fit.h"
#include "intel_fsp.h"
#include "intel_key_signature.h"

namespace {

TEST_SUITE_BEGIN("intel_fsp");

// The hashes of a part of Intel's FSP as its boot manifest has them
static std::string fspHashes(const UINT8 part, const std::string & data)
{
    UINT8 hash384[SHA384_HASH_SIZE];
    UINT8 hash256[SHA256_HASH_SIZE];
    sha384(data.data(), (unsigned long)data.size(), hash384);
    sha256(data.data(), (unsigned long)data.size(), hash256);
    std::string hashes(13, '\0');
    put(hashes, 0, part, 1);
    put(hashes, 1, sizeof(UINT8) + 2 * sizeof(UINT16) + 8 + sizeof(hash384) + sizeof(hash256), 2);
    put(hashes, 3, 2, 2);
    put(hashes, 5, TCG_HASH_ALGORITHM_ID_SHA384, 2);
    put(hashes, 7, sizeof(hash384), 2);
    hashes = hashes.substr(0, 9) + std::string(reinterpret_cast<const char*>(hash384), sizeof(hash384));
    std::string second(4, '\0');
    put(second, 0, TCG_HASH_ALGORITHM_ID_SHA256, 2);
    put(second, 2, sizeof(hash256), 2);
    return hashes + second + std::string(reinterpret_cast<const char*>(hash256), sizeof(hash256));
}

static std::string fspRange(const UINT32 flags, const UINT32 base, const UINT32 size)
{
    std::string range(12, '\0');
    put(range, 0, flags, 4);
    put(range, 4, base, 4);
    put(range, 8, size, 4);
    return range;
}

// The RSASSA-PSS signature with SHA-256 of the signed bytes of fspManifest, made with the published test key
static const char* fspManifestSignature =
    "0973B3F36A6D31B98D086530F56C8493EB932A267AED9373C0CCB6233AB6251B6AC40DD2BA5A51893B4DEA7A61A03DA4"
    "3602A33DABEC160428BF1F4C1F55F0923C9C0C9EFE0033750B7D982FB3BC7E699C8BAE8AC3187B3283A1FDFAD1BF73AA"
    "7DCA9715736A3F0A06E5496E39DAE2C3E55081C99754952CB5E8D9A850E5FC199700AFDF273729BC6CFC191F32EB6D55"
    "41121FC3DDB97318C8E454C79633FF8CF7B73E5D5119CD23D227E5F7895E43CD46C3085EB262D3CFB714E6345466A97B"
    "0723E25CF261B3A72D63487D2836EED2BD5B88CA29A422E6F3F304FD63FF5A91FBE17A2D974C24F3CB66ED0181CD9C13"
    "52728F4BC59612A5A039B7071B3FCDFD";

// FSP-T is the page before the last one, whose second range the manifest leaves out. The signature header states
// the scheme of PKCS#1 v1.5, as real manifests do
static std::string fspManifest(const std::string & page)
{
    std::string manifest = std::string("__FBMS__\x10\0\0\0\0\0\x31\x14\x26\0\x11\x02", 20)
        + fspHashes(0x0F, "all")
        + std::string("\x01\0\0\0\0\x02", 6)
        + fspHashes(0, page.substr(0, 0x400) + page.substr(0x800))
        + fspHashes(1, "m")
        + std::string("\0\x03", 2)
        + fspRange(0x20000, 0xFFFFE000, 0x400)
        + fspRange(0x30000, 0xFFFFE400, 0x400)
        + fspRange(0x20000, 0xFFFFE800, 0x800)
        + "\x01\x01"
        + fspRange(0x20000, 0, 0x1000);
    put(manifest, 12, manifest.size(), 2);

    const std::string modulus = bytesOfHex(manifestKeyModulus);
    const std::string signature = bytesOfHex(fspManifestSignature);
    std::string key(10, '\0');
    key[0] = 0x10;
    put(key, 1, INTEL_BOOT_GUARD_KEY_ALGORITHM_RSA, 2);
    key[3] = 0x10;
    put(key, 4, modulus.size() * 8, 2);
    put(key, 6, 0x10001, 4);
    std::string signatureHeader(7, '\0');
    put(signatureHeader, 0, TCG_SIGNATURE_SCHEME_ID_RSASSA, 2);
    signatureHeader[2] = 0x10;
    put(signatureHeader, 3, modulus.size() * 8, 2);
    put(signatureHeader, 5, TCG_HASH_ALGORITHM_ID_SHA256, 2);
    return manifest
        + key
        + std::string(modulus.rbegin(), modulus.rend())
        + signatureHeader
        + std::string(signature.rbegin(), signature.rend());
}

TEST_CASE("Intel's FSP boot manifest is an item with its signature and the hash of FSP-T checked")
{
    const std::string page = std::string(0x400, 'T') + std::string(0x400, 'u') + std::string(0x800, 'v');
    std::string leftOut = page;
    leftOut[0x400] = 'x'; // In the range the manifest leaves out
    std::string changed = page;
    changed[0x800] = 'x';
    const std::string manifest = fspManifest(page);
    std::string changedManifest = manifest;
    changedManifest[0x20] = (char)~changedManifest[0x20];
    std::string otherVersion = manifest;
    otherVersion[8] = 0x11;
    const struct {
        std::string manifest;
        std::string page;
        const char* signatureCheck; // NULL when there is no item
        const char* hashCheck;
        bool signatureMessage;
        bool hashMessage;
    } cases[] = {
        { manifest, page, "valid", "valid", false, false },
        { manifest, leftOut, "valid", "valid", false, false },
        { manifest, changed, "valid", "invalid", false, true },
        { changedManifest, page, "invalid", "valid", true, false },
        { otherVersion, page, NULL, NULL, false, false },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const UByteArray image = toBytes(cases[i].manifest
                                         + std::string(0x1000 - cases[i].manifest.size(), '\xFF')
                                         + cases[i].page
                                         + topVolume(std::vector<std::string>(), 0, 0x1000));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        const int items = cases[i].signatureCheck ? 1 : 0;
        REQUIRE(countItems(model, Types::FspManifest) == items);
        if (!cases[i].signatureCheck)
            continue;
        const UModelIndex index = firstItem(model, Types::FspManifest);
        CHECK(model.name(index) == UString("Intel FSP boot manifest"));
        CHECK(model.fullSize(index) == manifest.size());
        // The key and the signature are all that the signature leaves out
        const std::vector<INTEGRITY_RECORD> integrity = integrityOf(model, index);
        REQUIRE(!integrity.empty());
        CHECK(model.records(index, RecordKinds::SignatureBlock).size() == 1);
        CHECK(model.coverage(index) == ItemCoverage::Full);
        CHECK(model.coverageResult(index) == integrity[0].result);
        const std::string results =
            std::string("Signature: ") + cases[i].signatureCheck + "\nFSP-T hash: " + cases[i].hashCheck + "\n";
        CHECK((str(model.info(index)) + "\n").find("Version: 10h\nFSP version: 02.11.0026.1431\n" + results)
              != std::string::npos);
        const std::string security = str(parser.getSecurityInfo());
        CHECK(security.find("Intel FSP boot manifest found at base 0h\n") != std::string::npos);
        CHECK(security.find("FSP-T ranges:\n"
                            "Flags: 00020000h, Address: FFFFE000h, Size: 00000400h\n"
                            "Flags: 00030000h, Address: FFFFE400h, Size: 00000400h, not hashed\n")
              != std::string::npos);
        CHECK(security.find("FSP-M ranges:\nFlags: 00020000h, Offset: 00000000h, Size: 00001000h\n")
              != std::string::npos);
        CHECK(security.find(results) != std::string::npos);
        CHECK(hasMessage(parser, "FSP boot manifest signature is invalid") == cases[i].signatureMessage);
        CHECK(hasMessage(parser, "FSP-T has an invalid hash") == cases[i].hashMessage);
    }
}

TEST_CASE("A FIT entry leads to the FSP boot manifest, or says that its area is empty or damaged")
{
    const std::string page(0x1000, 'T');
    const std::string manifest = fspManifest(page);
    std::string damaged = manifest;
    damaged[0x15] = (char)(damaged[0x15] + 1); // The size of the first list
    const std::string blank(manifest.size(), '\xFF');
    const struct {
        std::string manifest;
        const char* info;
        const char* message;
        UINT8 level;
    } cases[] = {
        { manifest, "\nLocal offset: 00000000h\nManifest version: 10h\nFSP version: 02.11.0026.1431\n", NULL, 0 },
        { blank, "\nLocal offset: 00000000h\nArea: empty (FFh)\n",
          "FSP Boot Manifest area at base 0h is empty (FFh)", MessageLevels::Warning },
        { damaged, NULL, "Unable to parse FSP Boot Manifest", MessageLevels::Error },
    };
    const size_t size = 0x3000;
    const std::vector<std::pair<UINT64, UINT8>> entries(
        1, std::make_pair((UINT64)topAddress(size, 0), (UINT8)INTEL_FIT_TYPE_FSP_BOOT_MANIFEST));
    const std::vector<std::string> files(1, ffsFile(0x46, EFI_FV_FILETYPE_RAW, fitTable(entries)));
    const std::string volume = topVolume(files, topAddress(size, 0x2060), 0x1000);
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const UByteArray image =
            toBytes(cases[i].manifest + std::string(0x1000 - manifest.size(), '\xFF') + page + volume);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        CHECK(model.name(fitEntry(model, 1)) == UString("FSP Boot Manifest"));
        if (cases[i].info != NULL)
            CHECK((fitEntryInfo(model, 1) + "\n").find(cases[i].info) != std::string::npos);
        CHECK(hasMessage(parser, "FSP Boot Manifest") == (cases[i].message != NULL));
        if (cases[i].message != NULL)
            CHECK(messageLevel(parser, cases[i].message) == cases[i].level);
    }
}

TEST_CASE("The FSP boot manifest of another copy of the boot block is checked against that copy")
{
    const std::string page(0x1000, 'T');
    const std::string manifest = fspManifest(page);
    const std::string head = manifest + std::string(0x1000 - manifest.size(), '\xFF');
    const std::string top = topVolume(std::vector<std::string>(), 0, 0x1000);
    const UByteArray image = toBytes(head + std::string(0x1000, 'x') + top + head + page + top);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    REQUIRE(countItems(model, Types::FspManifest) == 2);
    const std::string security = str(parser.getSecurityInfo());
    const size_t first = security.find("Intel FSP boot manifest found at base 0h\n");
    const size_t second = security.find("Intel FSP boot manifest found at base 3000h\n");
    REQUIRE(first < second);
    REQUIRE(second != std::string::npos);
    CHECK(security.find("FSP-T hash: invalid\n", first) < second);
    CHECK(security.find("FSP-T hash: valid\n", second) != std::string::npos);
}

TEST_SUITE_END();

}
