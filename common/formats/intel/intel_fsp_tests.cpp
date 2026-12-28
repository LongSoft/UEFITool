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

#include <cstddef>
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
#include "../uefi/uefi_section.h"
#include "intel_fit.h"
#include "intel_fsp.h"
#include "intel_fsp_info.h"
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

// Puts the key and the signature behind the lists of a manifest. The signature header states the scheme of
// PKCS#1 v1.5, as real manifests do
static std::string withSignature(std::string manifest)
{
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

static const char* const MANIFEST_HEADER = "__FBMS__\x10\0\0\0\0\0\x31\x14\x26\0\x11\x02";

// FSP-T is the page before the last one, whose second range the manifest leaves out
static std::string fspManifest(const std::string & page)
{
    return withSignature(std::string(MANIFEST_HEADER, sizeof(INTEL_FSP_MANIFEST_HEADER))
                         + fspHashes(0x0F, "all")
                         + std::string("\x01\0\0\0\0\x02", 6)
                         + fspHashes(0, page.substr(0, 0x400) + page.substr(0x800))
                         + fspHashes(1, "m")
                         + std::string("\0\x03", 2)
                         + fspRange(0x20000, 0xFFFFE000, 0x400)
                         + fspRange(0x30000, 0xFFFFE400, 0x400)
                         + fspRange(0x20000, 0xFFFFE800, 0x800)
                         + "\x01\x01"
                         + fspRange(0x20000, 0, 0x1000));
}

static const size_t COMPONENT_SIZE = 0x1000;
static const size_t LEFT_OUT_START = 0x100;
static const size_t LEFT_OUT_END = 0x200;

// A volume with the info header of a component, which the manifest numbers one lower than the header does
static std::string componentVolume(const UINT8 number, const char filling)
{
    std::string info(INTEL_FSP_INFO_MIN_SIZE, '\0');
    info.replace(0, 4, "FSPH");
    put(info, offsetof(INTEL_FSP_INFO_HEADER, HeaderLength), info.size(), 4);
    put(info, offsetof(INTEL_FSP_INFO_HEADER, HeaderRevision), INTEL_FSP_INFO_COMPONENT_REVISION, 1);
    put(info, offsetof(INTEL_FSP_INFO_HEADER, ImageSize), COMPONENT_SIZE, 4);
    put(info, offsetof(INTEL_FSP_INFO_HEADER, ComponentAttributes), (number + 1) << INTEL_FSP_INFO_COMPONENT_SHIFT,
        2);
    return ffsVolume({ ffsFile(0x31, EFI_FV_FILETYPE_RAW, ffsSection(EFI_SECTION_RAW, info)),
                       ffsFile(0x32, EFI_FV_FILETYPE_RAW, std::string(0x800, filling)) },
                     COMPONENT_SIZE);
}

static std::string componentRanges(const UINT8 number, const UINT32 size)
{
    return std::string(1, (char)number)
        + "\x03"
        + fspRange(0, 0, LEFT_OUT_START)
        + fspRange(INTEL_FSP_RANGE_NOT_HASHED, LEFT_OUT_START, LEFT_OUT_END - LEFT_OUT_START)
        + fspRange(0, LEFT_OUT_END, size - LEFT_OUT_END);
}

static std::string componentHashes(const UINT8 number, const std::string & volume)
{
    return fspHashes(number, volume.substr(0, LEFT_OUT_START) + volume.substr(LEFT_OUT_END));
}

// A manifest of FSP-M and FSP-S, in a page of its own. Its signature isn't right
static std::string componentManifest(const std::string & fspM, const std::string & fspS, const UINT32 sizeOfS)
{
    const std::string manifest = withSignature(std::string(MANIFEST_HEADER, sizeof(INTEL_FSP_MANIFEST_HEADER))
                                               + fspHashes(0x0F, "all")
                                               + std::string("\x01\0\0\0\0\x02", 6)
                                               + componentHashes(INTEL_FSP_COMPONENT_M, fspM)
                                               + componentHashes(INTEL_FSP_COMPONENT_S, fspS)
                                               + componentRanges(INTEL_FSP_COMPONENT_M, COMPONENT_SIZE)
                                               + componentRanges(INTEL_FSP_COMPONENT_S, sizeOfS));
    return manifest + std::string(COMPONENT_SIZE - manifest.size(), '\xFF');
}

// A volume whose only file holds another one in packed data
static std::string packedVolume(const std::string & volume)
{
    const std::string section = ffsSection(EFI_SECTION_FIRMWARE_VOLUME_IMAGE, volume);
    return ffsVolume({ ffsFile(0x33, EFI_FV_FILETYPE_FIRMWARE_VOLUME_IMAGE, lzmaSectionOf(section)) },
                     COMPONENT_SIZE);
}

static std::string withChange(std::string bytes, const size_t offset)
{
    bytes[offset] = (char)~bytes[offset];
    return bytes;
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
        CHECK(commonResult(model, IntegrityMechanisms::FspManifestSignature)
              == integrityResultOf(!cases[i].signatureMessage));
        CHECK(commonResult(model, IntegrityMechanisms::FspHash) == integrityResultOf(!cases[i].hashMessage));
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

TEST_CASE("The hashes of FSP-M and FSP-S are checked over the unpacked components")
{
    const std::string fspM = componentVolume(INTEL_FSP_COMPONENT_M, 'm');
    const std::string fspS = componentVolume(INTEL_FSP_COMPONENT_S, 's');
    const std::string blank(COMPONENT_SIZE, '\xFF');
    const size_t leftOut = LEFT_OUT_START + 0x10;
    const size_t hashed = LEFT_OUT_END + 0x10;
    const struct {
        std::string fspM;
        std::string fspS;
        UINT32 sizeOfS;
        const char* results;
        size_t records; // Of FSP-M, the only one whose bytes are bytes of the image
        const char* message;
    } cases[] = {
        { fspM, fspS, COMPONENT_SIZE, "FSP-M hash: valid\nFSP-S hash: valid\n", 2, NULL },
        { withChange(fspM, leftOut), withChange(fspS, leftOut), COMPONENT_SIZE,
          "FSP-M hash: valid\nFSP-S hash: valid\n", 2, NULL },
        { withChange(fspM, hashed), fspS, COMPONENT_SIZE, "FSP-M hash: invalid\nFSP-S hash: valid\n", 2,
          "FSP-M has an invalid hash in the Intel FSP boot manifest" },
        { fspM, withChange(fspS, hashed), COMPONENT_SIZE, "FSP-M hash: valid\nFSP-S hash: invalid\n", 2,
          "FSP-S has an invalid hash in the Intel FSP boot manifest" },
        { blank, fspS, COMPONENT_SIZE, "FSP-M hash: not verified, it isn't found\nFSP-S hash: valid\n", 0, NULL },
        { fspM, fspS, COMPONENT_SIZE + 1,
          "FSP-M hash: valid\nFSP-S hash: not verified, a range lies outside of it\n", 2, NULL },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const UByteArray image = toBytes(componentManifest(fspM, fspS, cases[i].sizeOfS)
                                         + cases[i].fspM
                                         + packedVolume(cases[i].fspS)
                                         + topVolume(std::vector<std::string>(), 0, COMPONENT_SIZE));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        const UModelIndex index = firstItem(model, Types::FspManifest);
        REQUIRE(index.isValid());
        CHECK((str(model.info(index)) + "\n").find(cases[i].results) != std::string::npos);
        CHECK(str(parser.getSecurityInfo()).find(cases[i].results) != std::string::npos);
        CHECK(hasMessage(parser, "has an invalid hash in the Intel FSP") == (cases[i].message != NULL));
        if (cases[i].message != NULL)
            CHECK(messageLevel(parser, cases[i].message) == MessageLevels::Error);

        const std::vector<INTEGRITY_RECORD> integrity = integrityOf(model, index);
        size_t records = 0;
        for (size_t k = 0; k < integrity.size(); k++) {
            if (integrity[k].mechanism != IntegrityMechanisms::FspHash)
                continue;
            const UINT32 start = records == 0 ? 0 : (UINT32)LEFT_OUT_END;
            CHECK(integrity[k].offset == COMPONENT_SIZE + start);
            const bool isValid = std::string(cases[i].results).find("FSP-M hash: valid") == 0;
            CHECK(integrity[k].result == integrityResultOf(isValid));
            records++;
        }
        CHECK(records == cases[i].records);
    }
}

TEST_CASE("Each copy of the FSP boot manifest is checked against its own components")
{
    const std::string top = topVolume(std::vector<std::string>(), 0, COMPONENT_SIZE);
    const std::string fspS = componentVolume(INTEL_FSP_COMPONENT_S, 's');
    const std::string first = componentVolume(INTEL_FSP_COMPONENT_M, '1');
    const std::string second = componentVolume(INTEL_FSP_COMPONENT_M, '2');
    const std::string firstManifest = componentManifest(first, fspS, COMPONENT_SIZE);
    const std::string secondManifest = componentManifest(second, fspS, COMPONENT_SIZE);
    const struct {
        std::string image;
        const char* results[2];
    } cases[] = {
        { firstManifest + first + fspS + top + secondManifest + second + fspS + top, { "valid", "valid" } },
        { firstManifest + second + fspS + top + secondManifest + first + fspS + top, { "invalid", "invalid" } },
        // With another number of components than manifests, one that fits is enough
        { firstManifest + second + fspS + top + secondManifest + first + second + top, { "valid", "valid" } },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(cases[i].image)) == U_SUCCESS);
        const std::string security = str(parser.getSecurityInfo());
        const size_t place = security.rfind("Intel FSP boot manifest found");
        REQUIRE(place != std::string::npos);
        REQUIRE(place != 0);
        const std::string label = "FSP-M hash: ";
        CHECK(security.substr(0, place).find(label + cases[i].results[0] + "\n") != std::string::npos);
        CHECK(security.substr(place).find(label + cases[i].results[1] + "\n") != std::string::npos);
    }
}

TEST_CASE("An FSP boot manifest with a hash larger than any algorithm gives is damaged")
{
    for (UINT32 i = 0; i < 2; i++) {
        CAPTURE(i);
        const UINT32 size = SHA512_HASH_SIZE + i;
        std::string hashes(13, '\0');
        put(hashes, 0, 0x0F, 1);
        put(hashes, 1, hashes.size() - 4 + size, 2);
        put(hashes, 3, 1, 2);
        put(hashes, 5, TCG_HASH_ALGORITHM_ID_SHA512, 2);
        put(hashes, 7, size, 2);
        hashes = hashes.substr(0, 9) + std::string(size, 'h');
        const std::string manifest = withSignature(std::string(MANIFEST_HEADER, sizeof(INTEL_FSP_MANIFEST_HEADER))
                                                   + hashes
                                                   + std::string("\0\0\0\0\0\0", 6));
        const std::string page = manifest + std::string(COMPONENT_SIZE - manifest.size(), '\xFF');
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(page + topVolume(std::vector<std::string>(), 0, COMPONENT_SIZE)))
                == U_SUCCESS);
        CHECK(countItems(model, Types::FspManifest) == 1 - (int)i);
    }
}

TEST_SUITE_END();

}
