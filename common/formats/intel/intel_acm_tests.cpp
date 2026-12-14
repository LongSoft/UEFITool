/* intel_acm_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the parser of Intel's authenticated code modules.
 */

#include <string>
#include <utility>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../compression/tiano.h"
#include "../../ffsparser.h"
#include "../../parserinvariants.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "../../utility.h"
#include "intel_acm.h"
#include "intel_fit.h"

TEST_SUITE_BEGIN("intel_acm");

// The signatures of the modules of signedAcm, made with the published test key of manifestKeyModulus: those of
// version 0.0 with the exponent 17 and the hash alone, which is SHA-256 or SHA-1, those of 3.0, 4.0 and 5.4 with
// the exponent 65537. Big-endian
static const char* acmSignatureBareSha256 = "9DAFEF4B0DC7C2C2F1AA23A517F621399BEEDE5383AEA7CF1633C56A2F177640"
                                            "5C589681B6D8B46887095A8FD2383D9D41FD393B217107024125910C45C513A9"
                                            "60684C688A5CAF13855F4F30103131D7EE23322517B6DD875053D98467199954"
                                            "22A3D2E861E5890D01FEBB237E3A1DDABB860C6FB7AF3E41D5797FD3D31C8CF7"
                                            "027C98A225692FBBF68DB9388E9CE8B94FF71A6F1528E5AE319EDE794D7A4C1A"
                                            "4CAEF95B9EECCD6BDEE6DD2D3A02306C125E27660BC178D54BD7F418E7357E5A"
                                            "8DA606D0C1F29FF121478658D2034C06CA3FC1827F19662C8C97601266DF951F"
                                            "4254505F955AE4065742FF8EC024563844A7487314245B4951F54318462C9AAF";
static const char* acmSignatureBareSha1 = "5E7322ABA099C256524CD41B490E2CB739E5D95FB3A63CA3185D57D5219267BE"
                                          "28DE33ED5F5A26EA3AD3FD8C50A5491E4968EB2454BD904B18ABF98113FE01FE"
                                          "5149D69B29A327C2F71D4CD50EB83F77D2B24AB1149D9FDA8AAF7FACF99CEE86"
                                          "3DBDCCC0524D90DD2322B0F0EEEACD65D630E77BB4A995F37C3270E9AE308BF1"
                                          "3AC60B6D1EF9F3D6277CE5ACC6B00DD529EC6271AEACE89BC9E3A02AE44DAFDF"
                                          "7A118D6F2CAD61ECE71DB13DEE9007852561245A8369D1DD81B52BA0BFBCE059"
                                          "D47E4F2C563C1215E91BCF774C8D95E2141105CCF43B37ECC3DE1E0A6B058EDB"
                                          "3A80EEFF981A4CB0AE1C43B1FAA17F8685656362964EACD183D88BD92D4DB0E1";
static const char* acmSignaturePkcs1Sha256 = "9E13E415960D84AC4345B96DDA857CCD1F850D9053CC778A3B73387E05F783F2"
                                             "609E6AD1FE524FF41B167D29C63583C598EA5081879C57AFF356D89141DA2692"
                                             "28B48ECA39C205A8138B19D31A5502E78F0F4504303674BE5F0A7B6B45BA2294"
                                             "F7742D77D93332F6C25A0314167B40C09FA46905FE7A13AE15B9F0C1F65E8DC6"
                                             "F3830CD62D3EE40A64736F8EBC188340F9DE0C3AFD37C4A9323182789F0F36E8"
                                             "22BA08957DCCA9FA0194CF6390DA01B6E419168099C80935B62B608A97DF9373"
                                             "C3B0B409FE32B6C4434159CB277ACE5EA8498B7366EC33A2A8615D7297CA85F5"
                                             "77359DCEB2E856C394DCA3975F95929479D2F052EDEDA211BBA664BE0E6503B7";
static const char* acmSignaturePssSha256 = "7C5E7652E5F31B6086514106DD23A4DA83DF4FA1FB206C758DF3C19416B355E1"
                                           "767780A05855DF871E0C189546615F45BFAC1A827033ED1C0518A8B1EDAE45D3"
                                           "A4320F81224795BA5F56EFF5FE9FB2E7A70D494355422C1FAB40CCA2576456A2"
                                           "5DD38F6A12F43981E6ED110BF74864D673831EB97AAD6C119A61C0B349DF2CAE"
                                           "54CD65EEAD88EA1FCD5E31D11634A3BACD5D332AE63F1D611BFAAF7D5F3B4D35"
                                           "9CFA5790317B2BFEF898F59ADE381C133D4ACA1C5637A55B4FF457EA6EAF3985"
                                           "12181B7C531B9881B7CBB4676DED4799B5A598A1605031B9B5C2D606BE01B2C9"
                                           "F1EB4FBF80FAFA57F525AA944FA1D1F26BDB5F9E7575880C5CFF966BBB52A4F8";
static const char* acmSignaturePssSha384 = "A8A8329A1A0F7B6455E4140A3C5EEE99B6D9E2FC209ABFA9EA3154D7C43BBD75"
                                           "2452C06F9A8E92A3ABF648CDAC322A5C7ABD0DA7126B6C56C3DB5DB0B47EC6EB"
                                           "2D1842B2A978D32D3FBCD52C2AB5814A39467F4B898C071E371F04D4E33DDB21"
                                           "510D9C1D95B9AEEF1CA39CAFBE93E73D287B756507E7D14C245FAB34227DC0B0"
                                           "125DD38E729AB17EA9B1ACCA1E384801FD4C2087E51A32B01D655AE527CA115B"
                                           "C9F6DE5F997261C04A6B6DF775EBB2DAAFB8AF643A41B15797701B9E05C914D7"
                                           "8D62418B76D140724CBF7F35C5BC215D403562F1DC8F1C4DB7093B953467472B"
                                           "C002632B6B7715F54612287F238768810C909DF15F1FD898477698553CC55B3F";

// A signed startup ACM with 40h bytes of scratch space and 80h bytes of code
static std::string signedAcm(const UINT32 version, const char* signature)
{
    const std::string modulus = bytesOfHex(manifestKeyModulus);
    const std::string number = bytesOfHex(signature);
    const bool hasExponent = version == INTEL_ACM_HEADER_VERSION_0_0;
    const bool hasXmss = version == INTEL_ACM_HEADER_VERSION_4_0 || version == INTEL_ACM_HEADER_VERSION_5_4;
    std::string header(sizeof(INTEL_ACM_HEADER), '\0');
    header += std::string(modulus.rbegin(), modulus.rend());
    if (hasExponent)
        header += std::string("\x11\0\0\0", 4);
    header += std::string(number.rbegin(), number.rend());
    if (hasXmss)
        header += std::string(0xB00, '\0');
    const std::string acm = header + std::string(0x40, '\xA5') + std::string(0x80, '\x3C');
    std::string result = acm;
    put(result, offsetof(INTEL_ACM_HEADER, ModuleType), INTEL_ACM_MODULE_TYPE, 2);
    put(result, offsetof(INTEL_ACM_HEADER, ModuleSubtype), INTEL_ACM_SUBTYPE_STARTUP, 2);
    put(result, offsetof(INTEL_ACM_HEADER, HeaderSize), header.size() / 4, 4);
    put(result, offsetof(INTEL_ACM_HEADER, HeaderVersion), version, 4);
    put(result, offsetof(INTEL_ACM_HEADER, ModuleVendor), INTEL_ACM_VENDOR, 4);
    put(result, offsetof(INTEL_ACM_HEADER, ModuleSize), acm.size() / 4, 4);
    put(result, offsetof(INTEL_ACM_HEADER, KeySize), modulus.size() / 4, 4);
    put(result, offsetof(INTEL_ACM_HEADER, ScratchSpaceSize), 0x40 / 4, 4);
    return result;
}

// A volume ending at 4 GB: a raw file with the bytes given at 60h, and a FIT listing a startup ACM there
static UByteArray startupAcmImage(const std::string & acm)
{
    std::vector<std::string> files;
    files.push_back(ffsFile(0x47, EFI_FV_FILETYPE_RAW, acm));
    const size_t fitOffset = 0x48 + ((0x18 + acm.size() + 7) & ~(size_t)7) + 0x18;
    const std::vector<std::pair<UINT64, UINT8>> entries(
        1, std::make_pair(topAddress(0x10000, 0x60), (UINT8)INTEL_FIT_TYPE_STARTUP_AC_MODULE));
    files.push_back(ffsFile(0x46, EFI_FV_FILETYPE_RAW, fitTable(entries)));
    return toBytes(topVolume(files, topAddress(0x10000, fitOffset)));
}

TEST_CASE("An ACM in a raw area is an item, whether or not a FIT lists it")
{
    const UINT32 moduleDwords = ACM_V3_HEADER_DWORDS + 0x40;
    const struct {
        UINT16 moduleSubtype;
        UINT8 subtype;
        const char* name;
    } cases[] = { { INTEL_ACM_SUBTYPE_TXT, Subtypes::TxtAcm, "TXT ACM" },
                  { INTEL_ACM_SUBTYPE_STARTUP, Subtypes::StartupAcm, "Startup ACM" },
                  { INTEL_ACM_SUBTYPE_BOOT_GUARD, Subtypes::BootGuardAcm, "Boot Guard ACM" } };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string acm = acmV3(moduleDwords, 4 * moduleDwords);
        put(acm, 2, cases[i].moduleSubtype, 2);
        const UByteArray image = componentImage(acm);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        REQUIRE(countItems(model, Types::IntelAcm) == 1);
        const UModelIndex item = firstItem(model, Types::IntelAcm);
        CHECK(model.subtype(item) == cases[i].subtype);
        CHECK(str(model.name(item)) == cases[i].name);
        CHECK(model.base(item) == 0x68);
        CHECK(model.headerSize(item) == 4 * ACM_V3_HEADER_DWORDS);
        CHECK(model.fullSize(item) == acm.size());
        CHECK(str(model.info(item)).find("\nHeader version: 00030000h\n") != std::string::npos);
        // Keys, signatures and lists are for the Security tab, which tells only of a module the FIT lists
        CHECK(str(model.info(item)).find("public key") == std::string::npos);
        CHECK_FALSE(model.fixed(item));
        CHECK_FALSE(model.fixed(item.parent()));
        CHECK(parser.getSecurityInfo().isEmpty());
        CHECK(parser.getPublicKeys().empty());
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("The RSA signature of an ACM is verified the way its header version has it")
{
    const struct {
        UINT32 version;
        const char* signature;
        UINT16 algorithm;
        const char* lines;
    } cases[] = {
        { INTEL_ACM_HEADER_VERSION_0_0, acmSignatureBareSha256, TCG_HASH_ALGORITHM_ID_SHA256,
          "\nRSA signature: valid" },
        { INTEL_ACM_HEADER_VERSION_0_0, acmSignatureBareSha1, TCG_HASH_ALGORITHM_ID_SHA1,
          "\nRSA signature: valid" },
        { INTEL_ACM_HEADER_VERSION_3_0, acmSignaturePkcs1Sha256, TCG_HASH_ALGORITHM_ID_SHA256,
          "\nRSA signature: valid" },
        { INTEL_ACM_HEADER_VERSION_4_0, acmSignaturePssSha256, TCG_HASH_ALGORITHM_ID_SHA256,
          "\nRSA signature: valid\nXMSS signature: not verified, it isn't supported" },
        { INTEL_ACM_HEADER_VERSION_5_4, acmSignaturePssSha384, TCG_HASH_ALGORITHM_ID_SHA384,
          "\nRSA signature: valid\nXMSS signature: not verified, it isn't supported" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const std::string acm = signedAcm(cases[i].version, cases[i].signature);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(componentImage(acm)) == U_SUCCESS);
        REQUIRE(countItems(model, Types::IntelAcm) == 1);
        const UModelIndex item = firstItem(model, Types::IntelAcm);
        const std::string info = str(model.info(item));
        const std::string lines = cases[i].lines;
        REQUIRE(info.size() > lines.size());
        CHECK(info.substr(info.size() - lines.size()) == lines);
        CHECK_FALSE(hasMessage(parser, "ACM"));

        // The start of the header and the code behind the scratch space, as two parts of one record
        const std::vector<INTEGRITY_RECORD> parts = integrityOf(model, item);
        REQUIRE(parts.size() == 2);
        const UINT32 codeSize = 0x80;
        const UINT32 expected[2][2] = {
            { model.base(item), (UINT32)sizeof(INTEL_ACM_HEADER) },
            { model.base(item) + (UINT32)acm.size() - codeSize, codeSize },
        };
        for (size_t j = 0; j < 2; j++) {
            CHECK(parts[j].offset == expected[j][0]);
            CHECK(parts[j].size == expected[j][1]);
            CHECK(parts[j].group == parts[0].group);
            CHECK(parts[j].mechanism == IntegrityMechanisms::AcmSignature);
            CHECK(parts[j].algorithm == cases[i].algorithm);
            CHECK(parts[j].result == IntegrityResults::Valid);
        }
    }
}

TEST_CASE("A change to what the signature of an ACM covers is an error, one to its scratch space isn't")
{
    const struct {
        size_t offset; // From the start of the module, or from its end if negative
        bool fromEnd;
        bool valid;
    } cases[] = {
        { offsetof(INTEL_ACM_HEADER, Reserved), false, false },
        { sizeof(INTEL_ACM_HEADER) + 5, false, false }, // The key
        { 0x80 + 0x40, true, true },                    // The first byte of the scratch space
        { 0x80 + 1, true, true },                       // And its last one
        { 0x80, true, false },                          // The first byte of the code
        { 1, true, false },
    };
    const struct {
        UINT32 version;
        const char* signature;
    } kinds[] = {
        { INTEL_ACM_HEADER_VERSION_0_0, acmSignatureBareSha256 },
        { INTEL_ACM_HEADER_VERSION_3_0, acmSignaturePkcs1Sha256 },
        { INTEL_ACM_HEADER_VERSION_5_4, acmSignaturePssSha384 },
    };
    for (size_t kind = 0; kind < sizeof(kinds) / sizeof(kinds[0]); kind++) {
        for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
            CAPTURE(kind);
            CAPTURE(i);
            std::string acm = signedAcm(kinds[kind].version, kinds[kind].signature);
            const size_t changed = cases[i].fromEnd ? acm.size() - cases[i].offset : cases[i].offset;
            acm[changed] = (char)(acm[changed] ^ 1);
            TreeModel model;
            FfsParser parser(&model);
            REQUIRE(parser.parse(componentImage(acm)) == U_SUCCESS);
            const UModelIndex item = firstItem(model, Types::IntelAcm);
            REQUIRE(item.isValid());
            const char* const result = cases[i].valid ? "\nRSA signature: valid" : "\nRSA signature: invalid";
            CHECK(str(model.info(item)).find(result) != std::string::npos);
            const std::vector<INTEGRITY_RECORD> parts = integrityOf(model, item);
            REQUIRE(parts.size() == 2);
            const UINT8 expected = cases[i].valid ? IntegrityResults::Valid : IntegrityResults::Invalid;
            CHECK(parts[0].result == expected);
            CHECK(parts[1].result == expected);
            const int position = messagePosition(parser, AcmMessages::SignatureInvalid);
            CHECK((position < 0) == cases[i].valid);
            if (position >= 0) {
                CHECK((parser.getMessages()[position].index == item));
                CHECK(messageLevel(parser, "RSA signature of the Intel ACM is invalid") == MessageLevels::Error);
            }
        }
    }
}

TEST_CASE("The signature of each ACM has records of its own, and one in compressed data has none")
{
    const std::string acm = signedAcm(INTEL_ACM_HEADER_VERSION_3_0, acmSignaturePkcs1Sha256);
    const std::string gap(8, '\x3C');
    const std::string raw = gap + acm + gap + acm + gap;
    const std::string file = ffsFile(0x47, EFI_FV_FILETYPE_RAW, raw);
    const std::string section = ffsSection(EFI_SECTION_RAW, raw);
    const UByteArray packed = tianoCompress(toBytes(section), COMPRESSION_ALGORITHM_EFI11);
    std::vector<std::string> files(1, file);
    files.push_back(ffsFile(0x48, EFI_FV_FILETYPE_FREEFORM, compressedSection(packed, (UINT32)section.size())));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(topVolume(files))) == U_SUCCESS);

    std::vector<UModelIndex> items;
    const UModelIndex rawFile = model.index(0, 0, firstItem(model, Types::Volume));
    const UModelIndex rawSection = model.index(0, 0, firstItem(model, Types::Section));
    const UModelIndex parents[] = { rawFile, rawSection };
    for (size_t i = 0; i < 2; i++) {
        REQUIRE(countItems(model, Types::IntelAcm, parents[i]) == 2);
        items.push_back(model.index(1, 0, parents[i]));
        items.push_back(model.index(3, 0, parents[i]));
    }
    for (size_t i = 0; i < items.size(); i++) {
        CAPTURE(i);
        CHECK(str(model.info(items[i])).find("\nRSA signature: valid") != std::string::npos);
    }
    REQUIRE(integrityOf(model, items[0]).size() == 2);
    REQUIRE(integrityOf(model, items[1]).size() == 2);
    CHECK(integrityOf(model, items[0])[0].group != integrityOf(model, items[1])[0].group);
    CHECK(integrityOf(model, items[2]).empty());
    CHECK(integrityOf(model, items[3]).empty());
    CHECK_FALSE(hasMessage(parser, "decompressed data"));
}

TEST_CASE("An image of nothing but ACMs has only the signatures of the first ones verified")
{
    const std::string acm = signedAcm(INTEL_ACM_HEADER_VERSION_3_0, acmSignaturePkcs1Sha256);
    std::string raw(8, '\x3C');
    for (int i = 0; i < MAX_VERIFIED_ACMS + 1; i++)
        raw += acm;
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(componentImage(raw)) == U_SUCCESS);
    const UModelIndex last = model.index(MAX_VERIFIED_ACMS + 1, 0, firstItem(model, Types::IntelAcm).parent());
    REQUIRE(model.type(last) == Types::IntelAcm);
    const UModelIndex before = model.index(MAX_VERIFIED_ACMS, 0, last.parent());
    CHECK(str(model.info(before)).find("\nRSA signature: valid") != std::string::npos);
    CHECK(str(model.info(last)).find("\nRSA signature: not verified, the image has too many ACMs")
          != std::string::npos);
    REQUIRE(integrityOf(model, last).size() == 2);
    CHECK(integrityOf(model, last)[0].result == IntegrityResults::NotVerified);
}

TEST_CASE("The FIT repeats the result of an ACM's signature, and reports it only for one that is no item")
{
    std::string acm = signedAcm(INTEL_ACM_HEADER_VERSION_3_0, acmSignaturePkcs1Sha256);
    std::string changed = acm;
    changed[changed.size() - 1] = 'x';
    const size_t code = 0x80;
    const struct {
        std::string acm;
        const char* result;
        size_t errors;
        bool isItem;
    } cases[] = {
        { acm, "valid", 0, true },
        { changed, "invalid", 1, true },
        // Its code goes on behind the file it starts in, where the next file is
        { acm.substr(0, acm.size() - code), "invalid", 1, false },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(startupAcmImage(cases[i].acm)) == U_SUCCESS);
        CHECK(firstItem(model, Types::IntelAcm).isValid() == cases[i].isItem);
        const std::string line = std::string("RSA signature: ") + cases[i].result + "\n";
        CHECK(str(parser.getSecurityInfo()).find("\nACM " + line) != std::string::npos);
        CHECK(fitEntryInfo(model, 1).find("\n" + line) != std::string::npos);
        CHECK(messageCount(parser, "RSA signature of the Intel ACM is invalid") == cases[i].errors);
    }
}

TEST_CASE("The signature of an ACM with a key of another size or an unknown version isn't verified")
{
    std::string acm = signedAcm(INTEL_ACM_HEADER_VERSION_3_0, acmSignaturePkcs1Sha256);
    put(acm, offsetof(INTEL_ACM_HEADER, HeaderVersion), 0x90000, 4);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(startupAcmImage(acm)) == U_SUCCESS);
    CHECK(str(parser.getSecurityInfo()).find("\nACM RSA signature: not verified, the header version is unknown\n")
          != std::string::npos);
    CHECK(messageCount(parser, "RSA signature of the Intel ACM is invalid") == 0);
}

TEST_CASE("An ACM behind the files of a volume is an item of the volume")
{
    const UINT32 moduleDwords = ACM_V3_HEADER_DWORDS + 0x40;
    const std::string acm = acmV3(moduleDwords, 4 * moduleDwords);
    std::string volume =
        ffsVolume(std::vector<std::string>(1, ffsFile(0x41, EFI_FV_FILETYPE_RAW, "Test")), 0x1000);
    volume.replace(0x800, acm.size(), acm);
    const UByteArray image = toBytes(volume);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    REQUIRE(countItems(model, Types::IntelAcm) == 1);
    const UModelIndex item = firstItem(model, Types::IntelAcm);
    CHECK(model.base(item) == 0x800);
    CHECK(model.type(item.parent()) == Types::Volume);
    CHECK_FALSE(unknownVolumeData(parser));
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("Bytes that only start like an ACM make no item")
{
    const UINT32 moduleDwords = ACM_V3_HEADER_DWORDS + 0x40;
    const struct {
        size_t offset;
        UINT32 value;
    } fields[] = {
        { 0x00, 0x00020002 },                    // An unknown subtype
        { 0x08, 0x20000 },                       // An unknown header version
        { 0x10, 0x8087 },                        // Another vendor
        { 0x04, 0x20 },                          // A header too small for its key
        { 0x78, 0 },                             // No key
        { 0x7C, 0x41 },                          // Scratch space past the end of the module
        { INTEL_ACM_MODULE_SIZE_OFFSET, 0x200 }, // A module past the end of the area
        { INTEL_ACM_MODULE_SIZE_OFFSET, 0x40000000 + ACM_V3_HEADER_DWORDS + 0x40 }, // Right in 32 bits only
    };
    for (size_t i = 0; i < sizeof(fields) / sizeof(fields[0]); i++) {
        CAPTURE(i);
        std::string acm = acmV3(moduleDwords, 4 * moduleDwords);
        put(acm, fields[i].offset, fields[i].value, 4);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(componentImage(acm)) == U_SUCCESS);
        CHECK(countItems(model, Types::IntelAcm) == 0);
        CHECK_FALSE(hasMessage(parser, "ACM"));
    }
}

TEST_CASE("A FIT entry shows a startup ACM's size in bytes")
{
    const UINT32 moduleDwords = ACM_V3_HEADER_DWORDS + 0x40;
    const UByteArray image = startupAcmImage(acmV3(moduleDwords, 4 * moduleDwords));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const std::string info = fitEntryInfo(model, 1);
    CHECK(info.find("\nEntry point: ") != std::string::npos);
    CHECK(info.find(str(usprintf("\nComponent size: %Xh (%u)\n", 4 * moduleDwords, 4 * moduleDwords)))
          != std::string::npos);
}

TEST_CASE("A startup ACM whose sizes contradict each other is an error")
{
    // The size of the module counts dwords, and the first one here is right only when its size in bytes is cut to
    // 32 bits. The others leave no room for the key
    const struct {
        size_t offset;
        UINT32 value;
    } fields[] = { { INTEL_ACM_MODULE_SIZE_OFFSET, 0x40000000 + ACM_V3_HEADER_DWORDS + 0x40 },
                   { 0x04, 0x20 },
                   { 0x78, 0x61 } };
    for (size_t i = 0; i < sizeof(fields) / sizeof(fields[0]); i++) {
        CAPTURE(i);
        std::string acm = acmV3(ACM_V3_HEADER_DWORDS + 0x40, 4 * (ACM_V3_HEADER_DWORDS + 0x40));
        put(acm, fields[i].offset, fields[i].value, 4);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(startupAcmImage(acm)) == U_SUCCESS);
        CHECK(messageLevel(parser, "Unable to parse ACM") == MessageLevels::Error);
        CHECK(fitEntryInfo(model, 1).find("\nSize: 1h (1)\n") != std::string::npos);
        CHECK(fitEntryInfo(model, 1).find("Entry point") == std::string::npos);
        CHECK(fitEntryInfo(model, 1).find("Component size") == std::string::npos);
        CHECK(parser.getPublicKeys().empty());
    }
}

TEST_CASE("A FIT startup ACM that runs past the file it starts in is read from the volume")
{
    // The raw file holds only the ACM's header, while the module is 100h bytes longer
    const UByteArray image = startupAcmImage(acmV3(ACM_V3_HEADER_DWORDS + 0x40, 4 * ACM_V3_HEADER_DWORDS));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK_FALSE(hasMessage(parser, "Unable to parse ACM"));
    CHECK(fitEntryInfo(model, 1).find("\nEntry point: ") != std::string::npos);
    CHECK(model.type(fitTarget(model, 1)) != Types::Volume);
}

TEST_CASE("A startup ACM of an unknown version and subtype is shown with a warning about each")
{
    std::string acm = acmV3(ACM_V3_HEADER_DWORDS + 0x40, 4 * (ACM_V3_HEADER_DWORDS + 0x40));
    put(acm, 0x02, 7, 2);
    put(acm, 0x08, 0x90000, 4);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(startupAcmImage(acm)) == U_SUCCESS);
    CHECK(messageLevel(parser, "Intel ACM with unknown header version 00090000h found") == MessageLevels::Warning);
    CHECK(messageLevel(parser, "Intel ACM with unknown subtype 0007h found") == MessageLevels::Warning);
    CHECK(str(parser.getSecurityInfo()).find("Unknown ACM (0007h) found at base 60h\n") != std::string::npos);
}

TEST_CASE("Only the header of version 0.0 states the exponent of its key")
{
    // Behind a key of 100h bytes, in front of the signature
    const UINT32 headerDwords = (0x80 + 2 * 0x100 + 4) / 4;
    std::string acm(4 * headerDwords, '\0');
    put(acm, 0, INTEL_ACM_MODULE_TYPE, 2);
    put(acm, 2, INTEL_ACM_SUBTYPE_STARTUP, 2);
    put(acm, 4, headerDwords, 4);
    put(acm, 0x10, INTEL_ACM_VENDOR, 4);
    put(acm, INTEL_ACM_MODULE_SIZE_OFFSET, headerDwords, 4);
    put(acm, 0x78, 0x40, 4);
    acm.replace(0x80, 0x100, std::string(0x100, '\x11'));
    put(acm, 0x180, INTEL_ACM_OLD_RSA_EXPONENT, 4);
    acm.replace(0x184, 0x100, std::string(0x100, '\x22'));
    const struct {
        UINT32 version;
        const char* exponent;
        const char* signatureStart;
    } cases[] = { { INTEL_ACM_HEADER_VERSION_0_0, "11h", "2222222222" },
                  { INTEL_ACM_HEADER_VERSION_3_0, "10001h", "1100000022" } };
    for (size_t i = 0; i < 2; i++) {
        CAPTURE(i);
        put(acm, 0x08, cases[i].version, 4);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(startupAcmImage(acm)) == U_SUCCESS);
        const std::string info = str(parser.getSecurityInfo());
        CHECK(info.find(std::string("ACM RSA public key exponent: ") + cases[i].exponent + "\n")
              != std::string::npos);
        CHECK(info.find(std::string("ACM RSA signature:\n") + cases[i].signatureStart) != std::string::npos);
    }
}

// The security info of a volume whose FIT lists one startup ACM of header version 4.0, with a header of the given
// size in dwords: 3A0h holds the XMSS key and signature, whose index is 95
static std::string acmV4SecurityInfo(const UINT32 headerSize, FfsParser & parser)
{
    std::string acm(4 * headerSize, '\0');
    put(acm, 0, 2, 2);
    put(acm, 2, 1, 2);
    put(acm, 4, headerSize, 4);
    put(acm, 8, 0x40000, 4);
    put(acm, 0x10, 0x8086, 4);
    put(acm, 0x18, headerSize, 4);
    put(acm, 0x78, 0x60, 4);
    acm.replace(0x80, 0x300, std::string(0x300, '\x11'));
    if (acm.size() >= 0x3C4) {
        acm.replace(0x380, 0x20, std::string(0x20, '\x22'));
        acm.replace(0x3A0, 0x20, std::string(0x20, '\x33'));
        put(acm, 0x3C0, 95, 4);
    }
    std::vector<std::string> files;
    files.push_back(ffsFile(0x47, EFI_FV_FILETYPE_RAW, acm));
    const size_t fitOffset = 0x48 + ((files[0].size() + 7) & ~(size_t)7) + 0x18;
    const std::vector<std::pair<UINT64, UINT8>> entries(
        1, std::make_pair(topAddress(0x10000, 0x60), (UINT8)INTEL_FIT_TYPE_STARTUP_AC_MODULE));
    files.push_back(ffsFile(0x46, EFI_FV_FILETYPE_RAW, fitTable(entries)));
    REQUIRE(parser.parse(toBytes(topVolume(files, topAddress(0x10000, fitOffset)))) == U_SUCCESS);
    return str(parser.getSecurityInfo());
}

TEST_CASE("A version 4.0 ACM header holds an XMSS public key and signature")
{
    TreeModel model;
    FfsParser parser(&model);
    const std::string info = acmV4SecurityInfo(0x3A0, parser);
    CHECK(info.find("ACM XMSS public key root:\n" + std::string(64, '2') + "\n") != std::string::npos);
    CHECK(info.find("ACM XMSS public key seed:\n" + std::string(64, '3') + "\n") != std::string::npos);
    CHECK(info.find("ACM XMSS signature index: 95\n") != std::string::npos);
    CHECK_FALSE(hasMessage(parser, "unknown header version"));
}

TEST_CASE("A version 4.0 ACM header too small for the XMSS fields says so")
{
    TreeModel model;
    FfsParser parser(&model);
    const std::string info = acmV4SecurityInfo(0xE0, parser);
    CHECK(info.find("ACM XMSS") == std::string::npos);
    CHECK(hasMessage(parser, "Intel ACM header of version 00040000h is too small for its XMSS key and signature"));
}

// A startup ACM of version 3.0 with an information table of version 5: a chipset list at 80h of the code, a
// processor list at A0h and a TPM list at D0h
static std::string acmWithLists()
{
    const UINT32 code = 4 * ACM_V3_HEADER_DWORDS;
    std::string acm = acmV3(ACM_V3_HEADER_DWORDS + 0x40, code + 0x100);
    acm.replace(code, 16, INTEL_ACM_INFO_UUID.constData(), 16);
    acm[code + 0x11] = INTEL_ACM_INFO_VERSION_TPM;
    put(acm, code + 0x14, code + 0x80, 4);
    put(acm, code + 0x24, 0x00030112, 4); // Version 12h, revision 1.3.0
    put(acm, code + 0x28, code + 0xA0, 4);
    put(acm, code + 0x2C, code + 0xD0, 4);
    put(acm, code + 0x80, 1, 4);
    put(acm, code + 0x88, 0x8086, 2);
    put(acm, code + 0x8A, 0xB00C, 2);
    put(acm, code + 0xA0, 1, 4);
    put(acm, code + 0xA4, 0x906A0, 4);
    put(acm, code + 0xA8, 0xFFF3FF0, 4);
    put(acm, code + 0xD0, 2, 4);
    put(acm, code + 0xD4, 2, 2);
    put(acm, code + 0xD6, TCG_HASH_ALGORITHM_ID_SHA256, 2);
    put(acm, code + 0xD8, TCG_HASH_ALGORITHM_ID_SHA384, 2);
    return acm;
}

TEST_CASE("The information table of an ACM lists what the module runs on")
{
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(startupAcmImage(acmWithLists())) == U_SUCCESS);
    const std::string info = str(parser.getSecurityInfo());
    CHECK(info.find("\nACM information table:\nChipset ACM type: 00h\nVersion: 05h\n") != std::string::npos);
    CHECK(info.find("\nACM version: 12h\nACM revision: 1.3.0\n"
                    "Chipset IDs: 1\n"
                    "Flags: 00000000h, Vendor ID: 8086h, Device ID: B00Ch, Revision ID: 0000h\n"
                    "Processor IDs: 1\n"
                    "FMS: 000906A0h, FMS mask: 0FFF3FF0h, Platform ID: 0000000000000000h, "
                    "Platform mask: 0000000000000000h\n"
                    "TPM capabilities: 00000002h\n"
                    "TPM algorithms: SHA256 SHA384\n")
          != std::string::npos);
    CHECK_FALSE(hasMessage(parser, "ACM information table"));
}

TEST_CASE("A list of an ACM that runs past the module is an error and leaves the other lists")
{
    // The bytes behind the module belong to the file, so the number of entries has to fit into the module itself.
    // The last count is a negative number in 32 bits
    const UINT32 counts[] = { 8, 0x10000000, 0xFFFFFFFF };
    for (size_t i = 0; i < 3; i++) {
        CAPTURE(i);
        std::string acm = acmWithLists() + std::string(0x100, '\0');
        put(acm, 4 * ACM_V3_HEADER_DWORDS + 0x80, counts[i], 4);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(startupAcmImage(acm)) == U_SUCCESS);
        const std::string info = str(parser.getSecurityInfo());
        CHECK(info.find("Chipset IDs") == std::string::npos);
        CHECK(info.find("Processor IDs: 1\n") != std::string::npos);
        CHECK(info.find("TPM algorithms: SHA256 SHA384\n") != std::string::npos);
        CHECK(messageLevel(parser, "Unable to parse the lists of the ACM information table")
              == MessageLevels::Error);
    }
}

TEST_CASE("The information table has the lists of its version only")
{
    const struct {
        char version;
        bool processors;
        bool algorithms;
    } cases[] = { { 3, false, false }, { 4, true, false }, { 5, true, true } };
    for (size_t i = 0; i < 3; i++) {
        CAPTURE(i);
        std::string acm = acmWithLists();
        acm[4 * ACM_V3_HEADER_DWORDS + 0x11] = cases[i].version;
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(startupAcmImage(acm)) == U_SUCCESS);
        const std::string info = str(parser.getSecurityInfo());
        CHECK((info.find("Processor IDs") != std::string::npos) == cases[i].processors);
        CHECK((info.find("TPM algorithms") != std::string::npos) == cases[i].algorithms);
    }
}

TEST_SUITE_END();
