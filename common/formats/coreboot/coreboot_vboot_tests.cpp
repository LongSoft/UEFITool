/* coreboot_vboot_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Tests of the key blocks of verified boot.
 */

#include <cstddef>
#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffsparser.h"
#include "../../iteminfo.h"
#include "../../parserinvariants.h"
#include "../../records.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "../uefi/uefi_file.h"
#include "../uefi/uefi_section.h"
#include "coreboot_flash_map.h"
#include "coreboot_gbb.h"
#include "coreboot_vboot.h"

namespace {

TEST_SUITE_BEGIN("coreboot_vboot");

// Of the files and of the preamble below, made with the published test key of manifestKeyModulus, with SHA256 and
// with SHA512
static const char* bodySignature256 =
    "B0D72E120BAB532D9E9960258967A9E6D136081496DDB8060BB2832B9B05AFEA7682DD9FC932A59D9EC0F7C74B0C23C3"
    "5BA9EF40E52156DDD2C9EEA601BC365012DEF7DEBEE7FA3A0AE241FF7EBD3EA69BEAA4EFE6D472DB0426AD8ADDE00D63"
    "B21876C9D2830D5F212F34B715B5D8F8B0E34DEB134B7347D61D8E471E63FCE975352169D7A75A061AB9E122A9676FD3"
    "25006B2D33B94C435336A575403005555CED636A61A490937B1C3D771D9971A87158C8BD2F8DEEFEB9ABCAF5B41E4AFB"
    "F3689AC9F52998E60A1E2F0BCBD2DD98D7CE99AE32487862027871B53506AC16B2800958EE2ECE26AE572F2703C040C2"
    "D598D1551370E96791904E2E40DC28FF";

static const char* preambleSignature256 =
    "76183973F8DCB410A036188C836B4A4C36EA54D6389BF07ED6697CA1F00FB8EC96F7D808AEA8B10CFCC7A2763820855F"
    "AB2FF4000961FA637CF2E477187982F1D9D3E41A3016EB083051A28E2F8BD98B25036F84D5181DA012788BA330FE23F6"
    "7720E18E6E99AAF70AB3D3AB5CE7FA74447238C5D4B2455F7E7AB91B9EC8E6B8DAAC77F94C56CA74D64ECEE18EF38CE7"
    "472296FDD50E41E4478A63022DAB28B29972F69A48DE79935BCD11705E5C130D697666445110E48B4C7EEB609547854D"
    "E666DF162ED7CC96B3D31EBA930D24AC23442CB0DB359D06B7BD39C38DF59F031318AE876E894742D0982952D6D9D953"
    "7DBE470C94CE4DE88FDF94DA8F2BA4D9";

static const char* bodySignature512 =
    "3B71D901689C854191D9C930CB0CA98AF9F63BE2BA446FBAD60C92009F687A6F2B6AF6B62F322EC78D40A276E83D7ACA"
    "637D34D5A8944C2FC27FE69371D17C6E90F0775251920E379BC941FAFE119797B76EF46FC045C91D159FF9C2D773B94A"
    "7F93D6CD379DFF1D5602626457857AD8C147B45F6A35C4F72DA0EA36EF57EE76CB86C14E8B7928F303AA423DE66794CA"
    "BF4B79AF0A2E292F6917E18E605105ECC84710BA8697E788FBCA0AED2C311ECA62832C7920D768BD8E50FFB5E0FD7C7C"
    "C34EBBFECFAFD3E9A7420E406E795FCFC10130F9FB160B256DE5DC9CF6645A8C46EBD0DCA920E0CE49E9E02B3CE74F0E"
    "C199011729486FC6276959BB67DD85CA";

static const char* preambleSignature512 =
    "540F64AE6410B569EAD0E8D27D274592864DC1865333931C273DA081C2EE0616CFFE0E14B8BF098C942B30A0E2959AEE"
    "26724B1166CFD8FC040F95ADF5384591DF03C64176B43863D80D04A0DF6C6F8669C855848B8686ADEE6266F16423BB44"
    "32CC58D6A8170DC2F46E49B98C51D50AA4BE86F4EB98D4C678E3F7621D6883EB0DA65AE6CE426D6DC746A7E15452A910"
    "4C4C006143197B3A7E7AE6D2635B09054DB8A30A4CE535863D50D640C76EE104C8EF5047C5F9E80614C7FE84B85E0E76"
    "F8F3413FA5DBCE966F67FF12330B9A6F60C0BB88631E575E06DE7D3BDCC4A86C2DFB614D1D129536B22F186C138C1C72"
    "381E74056A44FC1B674A9E51C6FEFF94";

// The root key, made for this test only, and its signatures of the key blocks below, all with SHA-256
static const char* rootKeyModulus =
    "822F779B24BEC69A99C2CFDB86C80C20B6F68362D34990E5907908DBACAAF07DFF2188FE86EF6D13438C5329C51D7A7D"
    "D12C58CBAFC9007A152A3E380D9E9FD5CB1833C299D2168268E7278ABD6E058C115AFA22AC40BE85A1E155A4126CEF02"
    "C1A4D5C05BE3529666D5DA8F76F0C91C3BB6FFFE63B0D9D24CFDB18D7D27AE765400B00EEE860D1A2F3E216120A071CA"
    "6EEF1A95A744F2A4E87BDF564ECAF14A808D2E64FF4DCD36AEAD7B19ABBE5914AD06174CD843ABF64FECAAACEE83CEF7"
    "7557B4809AA2E0380E20D005C73852F11F165082307B78CB411B10C91EDFA28CA690E45E658A353E7B021EFCAA832299"
    "729A4A6AB72D6958F7240C1646DD0DA5";

static const char* keyBlockSignature256 =
    "1826F0A7F923FBAF89BE7A5AABAB6A7C2B9523273C7ACC760E252CEA07534247F87C43BE2284AE0C4DE65804D641945C"
    "8C4F549C78ED7E8F731E7821BECB1065EA93396E3211C9C590A7D523B000C562BD12AC94A55537EB57DA87EC4A3CC392"
    "BFB6DFDF8C36CFBEE31B8642A28292D778B43BD3B8DE7CB1F4F524587748135D3FE8C89DB2EE2581E43FCA60866F9734"
    "E1D471410E79B8B6BD7984BD710431B185FD8FC12E122CA3338A3C5B848EF32513C805AB2E8885D8A4678AFD836AF077"
    "6A6E756BFD226D2E7CEA9167076D37796BD750AAC8F4F5C21BD6E9105358A7817C142D151BDD450754B60AEEB9D80F69"
    "73CBBD03EF1BBEB78D59FF259E8EA1A4";

static const char* keyBlockSignature512 =
    "6305D1A3A4AA335BA6C99A1C7F4EE7B832503C5DF2CE54C10F9B517F1DEE648509CF889733C7A83AEE53023000582130"
    "FCB381B63A842890DA1463B57DE6340A175D48687BC2552E34C8ABBA940E3557CEC3FFD172BC111BE2E75E15E9E823FF"
    "89163DEDDDC04B25500235F7B920FA9E90F39D7CB054CA2551E945C1206E913D321504776881502E6B2E2F69D8708231"
    "B0A1BCA7FD95D156650A763B55DAEF9305AEF73381A592A3165094F65733A9AA7622662AEA14BA82AD0E2A8CC97D55B1"
    "BECD7F43DE59CB5E9CAF3EAD1E4FB565FF2BE1413099232EA8F577A0895B03892260227C330F81F142BBFB0FC000A522"
    "FAE687A3CE0348A9F42A5E849110B050";

// By whether they are made with SHA-512
static const char* const bodySignatures[] = { bodySignature256, bodySignature512 };
static const char* const preambleSignatures[] = { preambleSignature256, preambleSignature512 };
static const char* const keyBlockSignatures[] = { keyBlockSignature256, keyBlockSignature512 };

static const UINT32 RSA_2048_SHA1 = 3;
static const UINT32 RSA_2048_SHA256 = 4;
static const UINT32 RSA_2048_SHA512 = 5;

// Where the parts of the image are
static const UINT32 ROOT_KEY_OFFSET = 0x800;
static const UINT32 BLOCK_OFFSET = 0x2000;
static const UINT32 FILES_OFFSET = 0x3000;
static const UINT32 SIGNED_SIZE = 0x80;
static const UINT32 KEY_BLOCK_SIZE = 0x378;
static const UINT32 PREAMBLE_SIZE = 0x280;
static const UINT32 PREAMBLE_SIGNED_SIZE = 0x180;
static const UINT32 PREAMBLE_OFFSET = BLOCK_OFFSET + KEY_BLOCK_SIZE;

static std::string signatureField(const UINT64 offset, const UINT64 size, const UINT64 dataSize)
{
    std::string field(sizeof(VBOOT_SIGNATURE), '\0');
    put(field, offsetof(VBOOT_SIGNATURE, Offset), offset, 8);
    put(field, offsetof(VBOOT_SIGNATURE, Size), size, 8);
    put(field, offsetof(VBOOT_SIGNATURE, DataSize), dataSize, 8);
    return field;
}

static std::string keyField(const UINT64 offset, const UINT64 size, const UINT64 algorithm, const UINT64 version)
{
    std::string field(sizeof(VBOOT_KEY), '\0');
    put(field, offsetof(VBOOT_KEY, Offset), offset, 8);
    put(field, offsetof(VBOOT_KEY, Size), size, 8);
    put(field, offsetof(VBOOT_KEY, Algorithm), algorithm, 8);
    put(field, offsetof(VBOOT_KEY, Version), version, 8);
    return field;
}

// The number of words and the modulus from its lowest byte on, and a number that isn't read
static std::string keyData(const char* const hexModulus)
{
    const std::string modulus = bytesOfHex(hexModulus);
    std::string key(sizeof(VBOOT_KEY_DATA), '\0');
    put(key, offsetof(VBOOT_KEY_DATA, ModulusWords), modulus.size() / 4, 4);
    return key + std::string(modulus.rbegin(), modulus.rend()) + std::string(modulus.size(), '\x77');
}

// The header, the key, and the signature of both by the root key
static std::string keyBlock(const UINT32 algorithm)
{
    const std::string key = keyData(manifestKeyModulus);
    const std::string signature = bytesOfHex(keyBlockSignatures[algorithm == RSA_2048_SHA512]);

    std::string header(sizeof(VBOOT_KEY_BLOCK), '\0');
    header.replace(0, 8, "CHROMEOS");
    put(header, offsetof(VBOOT_KEY_BLOCK, MajorVersion), 2, 4);
    put(header, offsetof(VBOOT_KEY_BLOCK, MinorVersion), 1, 4);
    put(header, offsetof(VBOOT_KEY_BLOCK, Size), header.size() + key.size() + signature.size(), 8);
    const size_t signatureAt = offsetof(VBOOT_KEY_BLOCK, Signature);
    header.replace(
        signatureAt, sizeof(VBOOT_SIGNATURE),
        signatureField(header.size() + key.size() - signatureAt, signature.size(), header.size() + key.size()));
    const size_t keyAt = offsetof(VBOOT_KEY_BLOCK, DataKey);
    header.replace(keyAt, sizeof(VBOOT_KEY), keyField(header.size() - keyAt, key.size(), algorithm, 3));
    return header + key + signature;
}

// The block that has the root key, with the same key for the recovery
static std::string rootKeyBlock(const UINT32 algorithm)
{
    const std::string data = keyData(rootKeyModulus);
    const std::string key = keyField(sizeof(VBOOT_KEY), data.size(), algorithm, 2) + data;
    std::string header(sizeof(VBOOT_GBB_HEADER), '\0');
    header.replace(0, 4, "$GBB");
    put(header, offsetof(VBOOT_GBB_HEADER, MajorVersion), 1, 2);
    put(header, offsetof(VBOOT_GBB_HEADER, MinorVersion), 1, 2);
    put(header, offsetof(VBOOT_GBB_HEADER, HeaderSize), header.size(), 4);
    put(header, offsetof(VBOOT_GBB_HEADER, HardwareIdOffset), header.size(), 4);
    put(header, offsetof(VBOOT_GBB_HEADER, HardwareIdSize), 0x10, 4);
    put(header, offsetof(VBOOT_GBB_HEADER, RootKeyOffset), header.size() + 0x10, 4);
    put(header, offsetof(VBOOT_GBB_HEADER, RootKeySize), key.size(), 4);
    put(header, offsetof(VBOOT_GBB_HEADER, RecoveryKeyOffset), header.size() + 0x10 + key.size(), 4);
    put(header, offsetof(VBOOT_GBB_HEADER, RecoveryKeySize), key.size(), 4);
    return header + padTo("BOARD TEST", 0x10, '\0') + key + key;
}

static std::string preamble(const bool isSha512)
{
    const std::string body = bytesOfHex(bodySignatures[isSha512]);
    std::string header(sizeof(VBOOT_PREAMBLE) + sizeof(LE_UINT64), '\0'); // Flags follow the header since 2.1
    put(header, offsetof(VBOOT_PREAMBLE, Size), PREAMBLE_SIZE, 8);
    const size_t signatureAt = offsetof(VBOOT_PREAMBLE, Signature);
    header.replace(signatureAt, sizeof(VBOOT_SIGNATURE),
                   signatureField(PREAMBLE_SIGNED_SIZE - signatureAt, body.size(), PREAMBLE_SIGNED_SIZE));
    put(header, offsetof(VBOOT_PREAMBLE, MajorVersion), 2, 4);
    put(header, offsetof(VBOOT_PREAMBLE, MinorVersion), 1, 4);
    put(header, offsetof(VBOOT_PREAMBLE, FirmwareVersion), 7, 8);
    const size_t keyAt = offsetof(VBOOT_PREAMBLE, KernelKey);
    header.replace(keyAt, sizeof(VBOOT_KEY), keyField(header.size() - keyAt, 0x10, RSA_2048_SHA256, 1));
    const size_t bodyAt = offsetof(VBOOT_PREAMBLE, BodySignature);
    header.replace(bodyAt, sizeof(VBOOT_SIGNATURE),
                   signatureField(header.size() + 0x10 - bodyAt, body.size(), SIGNED_SIZE));
    return header + std::string(0x10, '\0') + body + bytesOfHex(preambleSignatures[isSha512]);
}

static std::string mapArea(const UINT32 offset, const UINT32 size, const std::string & name)
{
    std::string area(sizeof(COREBOOT_FLASH_MAP_AREA), '\0');
    put(area, offsetof(COREBOOT_FLASH_MAP_AREA, Offset), offset, 4);
    put(area, offsetof(COREBOOT_FLASH_MAP_AREA, Size), size, 4);
    area.replace(offsetof(COREBOOT_FLASH_MAP_AREA, Name), name.size(), name);
    return area;
}

// A flash of 5000h bytes: the map, the key block with the preamble, and the files, a raw one in a file system
static std::string flash(const UINT32 algorithm, const std::string & blockArea = "VBLOCK_A",
                         const std::string & filesArea = "FW_MAIN_A", const UINT32 filesSize = 0x2000)
{
    std::string map(sizeof(COREBOOT_FLASH_MAP_HEADER), '\0');
    map.replace(0, 8, "__FMAP__");
    map[offsetof(COREBOOT_FLASH_MAP_HEADER, MajorVersion)] = 1;
    put(map, offsetof(COREBOOT_FLASH_MAP_HEADER, FlashSize), 0x5000, 4);
    map.replace(offsetof(COREBOOT_FLASH_MAP_HEADER, Name), 5, "FLASH");
    put(map, offsetof(COREBOOT_FLASH_MAP_HEADER, AreaCount), 4, 2);
    map += mapArea(0x1000, 0x1000, "FMAP")
        + mapArea(BLOCK_OFFSET, 0x1000, blockArea)
        + mapArea(FILES_OFFSET, filesSize, filesArea)
        + mapArea(ROOT_KEY_OFFSET, 0x800, "GBB");

    const std::string file = std::string("LARCHIVE\0\0\0\x20\0\0\0\x50\0\0\0\0\0\0\0\x28", 24) + "fw";
    std::string image(0x5000, '\xFF');
    image.replace(0x1000, map.size(), map);
    image.replace(BLOCK_OFFSET, KEY_BLOCK_SIZE, keyBlock(algorithm));
    image.replace(PREAMBLE_OFFSET, PREAMBLE_SIZE, preamble(algorithm == RSA_2048_SHA512));
    image.replace(FILES_OFFSET, 0x48, padTo(padTo(file, 0x28, '\0'), 0x48, 'Z'));
    return image;
}

static std::string flashWithRootKey(const UINT32 algorithm, const UINT32 rootAlgorithm = RSA_2048_SHA256,
                                    const std::string & blockArea = "VBLOCK_A")
{
    std::string image = flash(algorithm, blockArea);
    const std::string block = rootKeyBlock(rootAlgorithm);
    image.replace(ROOT_KEY_OFFSET, block.size(), block);
    return image;
}

// A line of the info for a signature, valid without a reason
static std::string resultLine(const char* label, const char* reason)
{
    ItemInfo info;
    if (reason == NULL)
        info.result(label, true);
    else
        info.notVerified(label, reason);
    return str(info.toString());
}

static std::string blockInfo(const TreeModel & model)
{
    return str(model.info(firstItem(model, Types::VbootBlock)));
}

TEST_CASE("A key block and its preamble are an item, and its signatures are verified with the key in it")
{
    const struct {
        UINT32 algorithm;
        const char* name;
        UINT16 hash;
    } cases[] = { { RSA_2048_SHA256, "4h (RSA-2048 with SHA-256)", TCG_HASH_ALGORITHM_ID_SHA256 },
                  { RSA_2048_SHA512, "5h (RSA-2048 with SHA-512)", TCG_HASH_ALGORITHM_ID_SHA512 } };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const UByteArray image = imageWithControllerFirmware(flash(cases[i].algorithm));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        REQUIRE(countItems(model, Types::VbootBlock) == 1);
        const UModelIndex item = firstItem(model, Types::VbootBlock);
        CHECK(str(itemTypeToUString(Types::VbootBlock)) == "Verified boot block");
        CHECK(str(model.name(item)) == "Verified boot block");
        CHECK(str(model.text(item)) == "VBLOCK_A");
        CHECK(model.base(item) == BLOCK_OFFSET);
        CHECK(model.headerSize(item) == KEY_BLOCK_SIZE);
        CHECK(model.bodySize(item) == PREAMBLE_SIZE);
        CHECK(blockInfo(model).find("Key block version: 2.1\nData key algorithm: "
                                    + std::string(cases[i].name)
                                    + "\nData key version: 3\nPreamble version: 2.1\nFirmware version: 7\n"
                                      "Signed size: 80h (128)\n")
              != std::string::npos);
        CHECK(blockInfo(model).find(resultLine("Key block signature", "its flash map has no root key"))
              != std::string::npos);
        CHECK(blockInfo(model).find("Preamble signature: valid\nFirmware signature: valid") != std::string::npos);
        CHECK_FALSE(hasMessage(parser, "Signature of the"));

        const std::vector<INTEGRITY_RECORD> records =
            integrityOf(model, item, IntegrityMechanisms::VbootSignature);
        REQUIRE(records.size() == 2);
        CHECK(records[0].offset == PREAMBLE_OFFSET);
        CHECK(records[0].size == PREAMBLE_SIGNED_SIZE);
        CHECK(records[1].offset == FILES_OFFSET);
        CHECK(records[1].size == SIGNED_SIZE);
        CHECK(records[0].group != records[1].group);
        for (size_t r = 0; r < 2; r++) {
            CHECK(records[r].algorithm == cases[i].hash);
            CHECK(records[r].result == IntegrityResults::Valid);
        }
        const UModelIndex files = firstItem(model, Types::CbfsFileSystem);
        CHECK(model.coverage(files) == ItemCoverage::Full);
        CHECK(model.coverageKind(files) == CoverageKinds::Signature);
    }
    CHECK(isSignatureMechanism(IntegrityMechanisms::VbootSignature));
}

TEST_CASE("A change of signed bytes makes only the signature over them invalid")
{
    const struct {
        UINT32 offset;
        bool isPreambleValid;
        bool areFilesValid;
    } cases[] = {
        { FILES_OFFSET + 0x30, true, false },            // In the data of the file
        { FILES_OFFSET + SIGNED_SIZE - 1, true, false }, // The last signed byte
        { FILES_OFFSET + SIGNED_SIZE, true, true },      // The first one behind them
        { PREAMBLE_OFFSET + offsetof(VBOOT_PREAMBLE, FirmwareVersion), false, true },
        { PREAMBLE_OFFSET + PREAMBLE_SIZE - 1, false, true }, // In the signature itself
        { BLOCK_OFFSET + KEY_BLOCK_SIZE - 1, true, true }, // In that of the key, which nothing is there to verify
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string bytes = flash(RSA_2048_SHA256);
        bytes[cases[i].offset] ^= 1;
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(imageWithControllerFirmware(bytes)) == U_SUCCESS);
        const std::vector<INTEGRITY_RECORD> records =
            integrityOf(model, firstItem(model, Types::VbootBlock), IntegrityMechanisms::VbootSignature);
        REQUIRE(records.size() == 2);
        CHECK((records[0].result == IntegrityResults::Valid) == cases[i].isPreambleValid);
        CHECK((records[1].result == IntegrityResults::Valid) == cases[i].areFilesValid);
        const size_t wrongPreambles = cases[i].isPreambleValid ? 0 : 1;
        const size_t wrongFiles = cases[i].areFilesValid ? 0 : 1;
        CHECK(messageCount(parser, "Signature of the verified boot block is invalid") == wrongPreambles);
        CHECK(messageCount(parser, "Signature of the firmware in FW_MAIN_A is invalid") == wrongFiles);
        CHECK((messagePosition(parser, VbootMessages::PreambleSignatureInvalid) < 0) == cases[i].isPreambleValid);
        CHECK((messagePosition(parser, VbootMessages::FilesSignatureInvalid) < 0) == cases[i].areFilesValid);
    }
}

TEST_CASE("The signature of a key block is verified with the root key of the image")
{
    static const UINT32 KEY_BLOCK_SIGNED_SIZE = KEY_BLOCK_SIZE - 0x100;
    static const UINT32 ROOT_KEY_DATA = ROOT_KEY_OFFSET + sizeof(VBOOT_GBB_HEADER) + 0x10 + sizeof(VBOOT_KEY);
    const struct {
        UINT32 algorithm;
        UINT32 changedAt; // Nowhere for 0
        bool isValid;
    } cases[] = {
        { RSA_2048_SHA256, 0, true },
        { RSA_2048_SHA512, 0, true },
        { RSA_2048_SHA256, BLOCK_OFFSET + offsetof(VBOOT_KEY_BLOCK, Flags), false },
        { RSA_2048_SHA256, BLOCK_OFFSET + KEY_BLOCK_SIGNED_SIZE - 1, false }, // The end of the data key
        { RSA_2048_SHA256, BLOCK_OFFSET + KEY_BLOCK_SIZE - 1, false },        // In the signature
        { RSA_2048_SHA256, ROOT_KEY_DATA + sizeof(VBOOT_KEY_DATA) + 5, false },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string bytes = flashWithRootKey(cases[i].algorithm);
        if (cases[i].changedAt != 0)
            bytes[cases[i].changedAt] ^= 1;
        const UByteArray image = imageWithControllerFirmware(bytes);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        const UModelIndex item = firstItem(model, Types::VbootBlock);
        ItemInfo line;
        line.result("Key block signature", cases[i].isValid);
        CHECK(blockInfo(model).find(str(line.toString())) != std::string::npos);
        CHECK(hasMessage(parser, "The verified boot block isn't signed with the root key") != cases[i].isValid);
        CHECK((messagePosition(parser, VbootMessages::KeyBlockSignatureInvalid) < 0) == cases[i].isValid);
        const std::vector<INTEGRITY_RECORD> records =
            integrityOf(model, item, IntegrityMechanisms::VbootSignature);
        REQUIRE(records.size() == 3);
        CHECK(records[0].offset == BLOCK_OFFSET);
        CHECK(records[0].size == KEY_BLOCK_SIGNED_SIZE);
        CHECK(records[0].algorithm == TCG_HASH_ALGORITHM_ID_SHA256);
        CHECK((records[0].result == IntegrityResults::Valid) == cases[i].isValid);
        CHECK(records[0].group != records[1].group);
    }
}

TEST_CASE("A signature of a key block that doesn't cover the data key, or more than the block, is invalid")
{
    static const UINT64 sizes[] = { 0, sizeof(VBOOT_KEY_BLOCK), KEY_BLOCK_SIZE + 1, 0xFFFFFFFFFFFFFFFFULL };
    for (size_t i = 0; i < sizeof(sizes) / sizeof(sizes[0]); i++) {
        CAPTURE(i);
        std::string bytes = flashWithRootKey(RSA_2048_SHA256);
        const size_t field = offsetof(VBOOT_KEY_BLOCK, Signature) + offsetof(VBOOT_SIGNATURE, DataSize);
        put(bytes, BLOCK_OFFSET + field, sizes[i], sizeof(UINT64));
        const UByteArray image = imageWithControllerFirmware(bytes);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        CHECK(messagePosition(parser, VbootMessages::KeyBlockSignatureInvalid) >= 0);
        const std::vector<INTEGRITY_RECORD> records =
            integrityOf(model, firstItem(model, Types::VbootBlock), IntegrityMechanisms::VbootSignature);
        REQUIRE(records.size() == 3);
        CHECK(records[0].size == KEY_BLOCK_SIZE);
        CHECK(records[0].result == IntegrityResults::Invalid);
    }
}

TEST_CASE("A key block with a root key of an unknown algorithm, or outside of its areas, isn't verified")
{
    const struct {
        std::string bytes;
        const char* reason;
    } cases[] = {
        { flashWithRootKey(RSA_2048_SHA256, 0x77), "the algorithm isn't supported" },
        { flashWithRootKey(RSA_2048_SHA256, RSA_2048_SHA1), "the algorithm isn't supported" },
        { flashWithRootKey(RSA_2048_SHA256, RSA_2048_SHA256, "OTHER"), "no flash map has the area for it" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(imageWithControllerFirmware(cases[i].bytes)) == U_SUCCESS);
        CHECK((blockInfo(model) + "\n").find(resultLine("Key block signature", cases[i].reason))
              != std::string::npos);
        CHECK(messagePosition(parser, VbootMessages::KeyBlockSignatureInvalid) < 0);
    }
}

TEST_CASE("The second key block of an image is for the second area")
{
    std::string bytes = flash(RSA_2048_SHA256, "VBLOCK_B", "FW_MAIN_B");
    bytes[FILES_OFFSET + 0x30] ^= 1;
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(imageWithControllerFirmware(bytes)) == U_SUCCESS);
    CHECK(str(model.text(firstItem(model, Types::VbootBlock))) == "VBLOCK_B");
    CHECK(messageCount(parser, "Signature of the firmware in FW_MAIN_B is invalid") == 1);
}

TEST_CASE("What a key block signs isn't verified when the area, its size or the algorithm doesn't allow it")
{
    static const char* const noArea = "no flash map has the area for it";
    static const char* const noAlgorithm = "the algorithm isn't supported";
    const struct {
        std::string bytes;
        const char* preamble;
        const char* files;
    } cases[] = {
        { flash(RSA_2048_SHA256, "VBLOCK_A", "FW_MAIN_B"), NULL, noArea },
        { flash(RSA_2048_SHA256, "VBLOCK", "FW_MAIN_A"), NULL, noArea },
        { flash(RSA_2048_SHA256, "VBLOCK_A", "FW_MAIN_A", 0x40), NULL, "the area is too small" },
        { flash(RSA_2048_SHA1), noAlgorithm, noAlgorithm },
        { flash(0x77), noAlgorithm, noAlgorithm },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const UByteArray image = imageWithControllerFirmware(cases[i].bytes);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        REQUIRE(countItems(model, Types::VbootBlock) == 1);
        const std::string info = blockInfo(model) + "\n";
        CHECK(info.find(resultLine("Preamble signature", cases[i].preamble)) != std::string::npos);
        CHECK(info.find(resultLine("Firmware signature", cases[i].files)) != std::string::npos);
        CHECK_FALSE(hasMessage(parser, "Signature of the"));
    }
}

TEST_CASE("A preamble that signs no bytes of the files leaves them unverified, and covers all of their area")
{
    const UINT32 dataSizeAt =
        PREAMBLE_OFFSET + offsetof(VBOOT_PREAMBLE, BodySignature) + offsetof(VBOOT_SIGNATURE, DataSize);
    static const UINT32 AREA_SIZE = 0x1800;
    std::string bytes = flash(RSA_2048_SHA256, "VBLOCK_A", "FW_MAIN_A", AREA_SIZE);
    put(bytes, dataSizeAt, 0, sizeof(UINT64));
    const UByteArray image = imageWithControllerFirmware(bytes);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(image).empty());
    const std::string info = blockInfo(model) + "\n";
    CHECK(info.find("Signed size") == std::string::npos);
    CHECK(info.find(resultLine("Firmware signature", "a hash of the file headers takes its place"))
          != std::string::npos);
    CHECK(messagePosition(parser, VbootMessages::FilesSignatureInvalid) < 0);
    const std::vector<INTEGRITY_RECORD> records =
        integrityOf(model, firstItem(model, Types::VbootBlock), IntegrityMechanisms::VbootSignature);
    REQUIRE(records.size() == 2);
    CHECK(records[0].offset == PREAMBLE_OFFSET);
    CHECK(records[1].offset == FILES_OFFSET);
    CHECK(records[1].size == AREA_SIZE);
    CHECK(records[1].result == IntegrityResults::NotVerified);
    CHECK(records[0].group != records[1].group);
}

TEST_CASE("Data with the signature of a key block and fields that make no sense is none")
{
    const UINT32 signatureAt = PREAMBLE_OFFSET + offsetof(VBOOT_PREAMBLE, Signature);
    const UINT32 bodyAt = PREAMBLE_OFFSET + offsetof(VBOOT_PREAMBLE, BodySignature);
    const UINT32 keyAt = BLOCK_OFFSET + offsetof(VBOOT_KEY_BLOCK, DataKey);
    const struct {
        UINT32 offset;
        std::string bytes;
    } cases[] = {
        { BLOCK_OFFSET + 4, "MEOx" },
        { BLOCK_OFFSET + offsetof(VBOOT_KEY_BLOCK, MajorVersion), "\x03" },
        { BLOCK_OFFSET + offsetof(VBOOT_KEY_BLOCK, Size), "\x20" }, // Another place of the preamble
        { BLOCK_OFFSET + offsetof(VBOOT_KEY_BLOCK, Size), std::string(8, '\0') },
        { BLOCK_OFFSET + offsetof(VBOOT_KEY_BLOCK, Size), std::string(8, '\xFF') },
        { keyAt + offsetof(VBOOT_KEY, Offset), std::string(8, '\xF0') },
        { keyAt + offsetof(VBOOT_KEY, Size) + 1, "\x05" },
        { BLOCK_OFFSET + offsetof(VBOOT_KEY_BLOCK, Signature) + 1, "\x07" },
        { PREAMBLE_OFFSET + offsetof(VBOOT_PREAMBLE, MajorVersion), std::string(1, '\0') },
        { PREAMBLE_OFFSET + offsetof(VBOOT_PREAMBLE, Size), std::string(2, '\0') },
        { PREAMBLE_OFFSET + offsetof(VBOOT_PREAMBLE, Size) + 4, "\x01" },
        { signatureAt + offsetof(VBOOT_SIGNATURE, Offset) + 1, "\x09" },
        { signatureAt + offsetof(VBOOT_SIGNATURE, DataSize) + 1, "\x09" },
        { signatureAt + offsetof(VBOOT_SIGNATURE, DataSize), std::string(2, '\0') },
        { signatureAt + offsetof(VBOOT_SIGNATURE, DataSize), std::string("\x67\0", 2) }, // Not all of the header
        { bodyAt + offsetof(VBOOT_SIGNATURE, Size) + 7, "\x80" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string bytes = flash(RSA_2048_SHA256);
        bytes.replace(cases[i].offset, cases[i].bytes.size(), cases[i].bytes);
        const UByteArray image = imageWithControllerFirmware(bytes);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        CHECK(countItems(model, Types::VbootBlock) == 0);
        CHECK_FALSE(hasMessage(parser, "Signature of the"));
    }
}

TEST_CASE("A key block in unpacked data is an item, but nothing is verified there")
{
    const std::string block = keyBlock(RSA_2048_SHA256) + preamble(false);
    const std::string section =
        ffsSection(EFI_SECTION_RAW, std::string(0x40, 'Z') + block + std::string(0x40, 'Z'));
    const std::string volume = ffsVolume({ ffsFile(1, EFI_FV_FILETYPE_FREEFORM, zlibSection(section)) }, 0x2000);
    const UByteArray image = toBytes(volume);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(image).empty());
    REQUIRE(countItems(model, Types::VbootBlock) == 1);
    CHECK(str(model.text(firstItem(model, Types::VbootBlock))).empty());
    CHECK(countIntegrity(model, firstItem(model, Types::VbootBlock)) == 0);
}

TEST_CASE("A key block stays with its file outside a volume, which the brute-force search finds")
{
    const std::string block = keyBlock(RSA_2048_SHA256) + preamble(false);
    const std::string file = ffsFile(0x41, EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, block));
    const std::string data = std::string(8, '\x3C') + file + std::string(8, '\x3C');
    const UByteArray image = toBytes(topVolume({ ffsFile(0xFF, EFI_FV_FILETYPE_PAD, data) }));
    TreeModel normalModel;
    TreeModel model;
    FfsParser normal(&normalModel);
    FfsParser parser(&model);
    REQUIRE(normal.parse(image) == U_SUCCESS);
    parser.setBruteForce(true);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    REQUIRE(countItems(normalModel, Types::VbootBlock) == 1);
    // The item of the normal parse is marked for removal, and the one in the file follows it
    CHECK(countItems(model, Types::VbootBlock) == 2);
    CHECK(countItems(model, Types::File) == countItems(normalModel, Types::File) + 1);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_SUITE_END();
}
