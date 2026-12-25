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

// By whether they are made with SHA-512
static const char* const bodySignatures[] = { bodySignature256, bodySignature512 };
static const char* const preambleSignatures[] = { preambleSignature256, preambleSignature512 };

static const UINT32 RSA_2048_SHA1 = 3;
static const UINT32 RSA_2048_SHA256 = 4;
static const UINT32 RSA_2048_SHA512 = 5;

// Where the parts of the image are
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

// The header, the key with its number of words, and a signature by a key that isn't in the image
static std::string keyBlock(const UINT32 algorithm)
{
    const std::string modulus = bytesOfHex(manifestKeyModulus);
    std::string key(8, '\0');
    put(key, 0, modulus.size() / 4, 4);
    key += std::string(modulus.rbegin(), modulus.rend()) + std::string(modulus.size(), '\x77');

    std::string header(sizeof(VBOOT_KEY_BLOCK), '\0');
    header.replace(0, 8, "CHROMEOS");
    put(header, offsetof(VBOOT_KEY_BLOCK, MajorVersion), 2, 4);
    put(header, offsetof(VBOOT_KEY_BLOCK, MinorVersion), 1, 4);
    put(header, offsetof(VBOOT_KEY_BLOCK, Size), header.size() + key.size() + modulus.size(), 8);
    const size_t signatureAt = offsetof(VBOOT_KEY_BLOCK, Signature);
    header.replace(signatureAt, sizeof(VBOOT_SIGNATURE),
                   signatureField(header.size() + key.size() - signatureAt, modulus.size(), header.size()));
    const size_t keyAt = offsetof(VBOOT_KEY_BLOCK, DataKey);
    header.replace(keyAt, sizeof(VBOOT_KEY), keyField(header.size() - keyAt, key.size(), algorithm, 3));
    return header + key + std::string(modulus.size(), '\x11');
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
    put(map, offsetof(COREBOOT_FLASH_MAP_HEADER, AreaCount), 3, 2);
    map += mapArea(0x1000, 0x1000, "FMAP")
        + mapArea(BLOCK_OFFSET, 0x1000, blockArea)
        + mapArea(FILES_OFFSET, filesSize, filesArea);

    const std::string file = std::string("LARCHIVE\0\0\0\x20\0\0\0\x50\0\0\0\0\0\0\0\x28", 24) + "fw";
    std::string image(0x5000, '\xFF');
    image.replace(0x1000, map.size(), map);
    image.replace(BLOCK_OFFSET, KEY_BLOCK_SIZE, keyBlock(algorithm));
    image.replace(PREAMBLE_OFFSET, PREAMBLE_SIZE, preamble(algorithm == RSA_2048_SHA512));
    image.replace(FILES_OFFSET, 0x48, padTo(padTo(file, 0x28, '\0'), 0x48, 'Z'));
    return image;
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
        CHECK(blockInfo(model).find("Key block signature: not verified") != std::string::npos);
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
        { BLOCK_OFFSET + KEY_BLOCK_SIZE - 1, true, true },    // In that of the key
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
