/* hp_signature_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of HP's signatures, over the signed blocks they are in.
 */

#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffsparser.h"
#include "../../parsercontext.h"
#include "../../parserinvariants.h"
#include "../../records.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "../uefi/uefi_file.h"
#include "hp_boot_block.h"
#include "hp_signature.h"

namespace {

TEST_SUITE_BEGIN("hp_signature");

// Signatures of the images below, made with the published test key of manifestKeyModulus. Big-endian
static const char hpVolumeSignature[] =
    "90C80AFD7BC2BB4C22136591A3198E205BCF56B45C1BE89DB28B853F13BEB92D35370C73086F1EF7F7605E9C2CC66B1E"
    "310B6262348727A21993B1750C39333715F2212F9D92FDB090ECCDF31AC5CE4D5AA86BB44DFD18060EA2BCC26B979CEF"
    "A22133DC43725CA9739994FDEDED0028DA2F3B644F539E84EBDB634AA4F1A9304D873433C5DBFFE65F0A7ADADDD34429"
    "A82D9B1229910CBF005E7DE24BF2142E5DC681A391BB3C7B94FC5DA453E913FC3700D32C7DA4086B138EAFBF788631FD"
    "A3F00A925BC8BA1D1AA045897D86CFBEC2E53F55A4AED933C9D6BD8EC8AB631CAB6DF39E3D5629E52E6E0DD40B7AFDC1"
    "AF6DD1ACCA85E69D06A8CDE2AD1BDC68";

static const char hpBackupSignature[] =
    "AEFCEF7D5D85BCD689BC2F3321B1D016921244096D9E1354D048523C281185EE679CFE983EF7D45EFBACFC87137DB3FA"
    "377972F0FABAF8CEECD092360ECA52D9AA43E6CBD6BA000B7A09B64FB7F99F885EDC258942657B46C6F67519602DA829"
    "244B03CE99363E34EE67675BD952913B64C2F25202D39C6EB4C9533B9CF253A1C144F5993292A56BF1B8909F1FAA3DEE"
    "89A35099D4BD141FAD4A71E2769141DEE4D5BDF4CD570EED962053A6BF5B4019DBFF53AD1087A84A55958F28367345DF"
    "4E542B1543F68ADD10B1ADA745716A57891CF9CB07F6987B680B90188653DB393E20DB6CDEC4E777126686E79266D6EF"
    "D28BBBFBA766B5470A83FF1F111FF100";

static const char hpBootSignature[] =
    "859DD8AFBE43221FBE02688C9EFFA488DD951F0FCC6BEA6672D3EE4189C16CE6BB8408966133550BF7AE1BAAE3AE5DE5"
    "8906D73E88D391DAB7DE65F4C748A8FCF6AFA9D8FF7A646C6CD62A0066E00DDE126039DDE19335A6948E29F7C8BBFDB2"
    "269C7E4F9CEFAD44E6F88BCCD18E4911819F3E904A80A6B1DFA411F91E0F02E36718CBE4C00FE9F49B3A59DD1096902F"
    "B8E522C9DDE4693996F272F4BE80DE2F669E59631A4E52ACE7CF95EB3684AA47AA5D887D075EE881130A7CBE4D303681"
    "8566F1A47EE5BF347F6DE0A0002EE314E91382B7E92F501975D63347A35F439367BF4C4133E3B65260CE0322E278E42F"
    "E6BD0B55F18ED674CFAEE89EC94E93AC";

static void putHpSignature(std::string & block, const char* hex)
{
    const std::string signature = bytesOfHex(hex);
    block.replace(0x10, signature.size(), std::string(signature.rbegin(), signature.rend()));
}

// A volume with the file of the key at 1000h, the page with the signature of another volume, a block that signs a
// backup or the boot block, that volume and the boot block behind it
static std::string hpSignedImage(const std::string & key, const std::string & block)
{
    std::string page("$FVMNSIG\0\0\0\0\0\0\0\0", 16);
    page.resize(0x110, '\0');
    putHpSignature(page, hpVolumeSignature);
    page += "SECURE_HP_SIGNATURE";
    page.resize(0x131, '\0');
    page += std::string(0x100, '\x5B') + std::string("\0SIG_END", 8);
    page.resize(0x1000, '\xFF');
    const std::string guid(HP_PUBLIC_KEY_FILE_GUID.constData(), HP_PUBLIC_KEY_FILE_GUID.size());
    std::string image(0x6000, '\x77');
    image.replace(0, 0x1000, std::string(0x1000, '\x66'));
    image.replace(0x1000, 0x1000, ffsVolume({ ffsFileWithGuid(guid, EFI_FV_FILETYPE_RAW, key) }, 0x1000));
    image.replace(0x2000, page.size(), page);
    image.replace(0x3000, block.size(), block);
    image.replace(0x4000, 0x1000, ffsVolume(std::vector<std::string>(), 0x1000));
    return image;
}

TEST_CASE("HP's signatures of the main volume, the boot block and its backup are checked")
{
    const std::string files =
        ffsFile(0x51, EFI_FV_FILETYPE_FREEFORM, "abc") + ffsFile(0x52, EFI_FV_FILETYPE_FREEFORM, "defgh");
    std::string backup = hpBootBlock("$FVBBSIG", files, 0x1000);
    putHpSignature(backup, hpBackupSignature);
    std::string single = hpBootBlock("$FVBBSIG", std::string(), 0x1000);
    putHpSignature(single, hpBootSignature);
    std::string unsignedBlock = single;
    unsignedBlock.replace(0x10, 0x100, std::string(0x100, '\0'));
    const char* const volume = "Signature 1: valid\nSigned volume: base 4000h, size 1000h (4096)\n";
    const char* const noVolume = "Signature 1: invalid, no volume has the signed hash\n";
    const char* const noKey = ": not verified, the image doesn't hold the key\n";
    const struct {
        std::string block;
        bool key;
        size_t changed; // Offset of a changed byte, or 0
        const char* page;
        const char* info;
        UINT32 offset; // Of the range that the signature of the block covers, with its size
        UINT32 size;
    } cases[] = {
        { backup, true, 0, volume, "Signature: valid\nSigned data: base 3110h, size 38h (56)\n", 0x3110, 0x38 },
        { backup, true, 0x4800, noVolume, "Signature: valid\n", 0x3110, 0x38 },
        { backup, true, 0x3110 + 0x18, volume, "Signature: invalid\n", 0x3110, 0x38 },
        { single, true, 0, volume, "Signature: valid\nSigned data: base 5000h, size 1000h (4096)\n", 0x5000,
          0x1000 },
        { single, true, 0x5010, volume, "Signature: invalid\n", 0x5000, 0x1000 },
        { single, true, 0x4800, noVolume, "Signature: not verified, the signed data wasn't found\n", 0, 0 },
        { unsignedBlock, true, 0, volume, "Signature: none\n", 0, 0 },
        { backup, false, 0, noKey, noKey, 0, 0 },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const std::string modulus = cases[i].key ? bytesOfHex(manifestKeyModulus) : std::string(0x100, '\x99');
        std::string bytes = hpSignedImage(modulus, cases[i].block);
        if (cases[i].changed != 0)
            bytes[cases[i].changed] ^= 1;
        const UByteArray image = toBytes(bytes);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        const UModelIndex page = model.findByBase(0x2000);
        REQUIRE(str(model.name(page)) == "HP $FVMNSIG page");
        const std::string pageInfo = str(model.info(page));
        CHECK(pageInfo.find(cases[i].page) != std::string::npos);
        CHECK(pageInfo.find("Signature 2: not verified") != std::string::npos);
        CHECK(pageInfo.find("no ROM layout table leads to the page\n") != std::string::npos);
        const bool volumeValid = cases[i].page == volume;
        CHECK(hasMessage(parser, "No volume has the hash that the HP $FVMNSIG page signs")
              == (cases[i].page == noVolume));
        const std::vector<INTEGRITY_RECORD> pageIntegrity = integrityOf(model, page);
        const int pageIntegrityCount = cases[i].page != noKey ? 1 : 0;
        REQUIRE(pageIntegrity.size() == pageIntegrityCount);
        CHECK(hasUnplacedHash(model, page, IntegrityMechanisms::HpSignature, IntegrityResults::Invalid)
              == (cases[i].page == noVolume));
        if (volumeValid) {
            CHECK(pageIntegrity[0].mechanism == IntegrityMechanisms::HpSignature);
            CHECK(pageIntegrity[0].offset == 0x4000);
            CHECK(pageIntegrity[0].result == IntegrityResults::Valid);
        }

        const UModelIndex item = model.index(page.row() + 1, 0, model.parent(page));
        const bool isBackup = cases[i].block == backup;
        const char* expectedName = isBackup ? "HP boot block backup" : "HP boot block signature";
        REQUIRE(str(model.name(item)) == expectedName);
        CHECK(str(model.info(item)).find(cases[i].info) != std::string::npos);
        const bool failed = std::string(cases[i].info) == "Signature: invalid\n";
        const char* invalidMessage;
        if (isBackup)
            invalidMessage = "Signature of the HP boot block backup is invalid";
        else
            invalidMessage = "Signature of the HP boot block is invalid";
        CHECK(hasMessage(parser, invalidMessage) == failed);
        const std::vector<INTEGRITY_RECORD> integrity = integrityOf(model, item);
        const int integrityCount = cases[i].size != 0 ? 1 : 0;
        REQUIRE(integrity.size() == integrityCount);
        if (cases[i].size != 0) {
            CHECK(integrity[0].offset == cases[i].offset);
            CHECK(integrity[0].size == cases[i].size);
            const UINT8 expectedResult = failed ? IntegrityResults::Invalid : IntegrityResults::Valid;
            CHECK(integrity[0].result == expectedResult);
        }
        if (cases[i].size != 0)
            CHECK(infoWithoutHashing(model, image, ItemLists::HpBootBlocks, item, verifyHpBootBlocks)
                      .find("Signature: not verified, there is too much to hash\n")
                  != std::string::npos);
        const std::string security = str(parser.getSecurityInfo());
        CHECK((security.find("HP $FVMNSIG page found at base 2000h\n"
                             "Public key: in the file at base 1048h\n"
                             "RSA signature 1:")
               != std::string::npos)
              == cases[i].key);
    }
}

TEST_SUITE_END();

}
