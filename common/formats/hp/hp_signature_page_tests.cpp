/* hp_signature_page_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the parser of HP's signature pages.
 */

#include <map>
#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffsparser.h"
#include "../../parserinvariants.h"
#include "../../records.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "../../utility.h"
#include "../uefi/uefi_file.h"
#include "../uefi/uefi_section.h"
#include "hp_boot_block.h"
#include "hp_signature_page.h"

namespace {

TEST_SUITE_BEGIN("hp_signature_page");

TEST_CASE("HP's page with the signatures of the main volume is found")
{
    std::string page("$FVMNSIG\0\0\0\0\0\0\0\0", 16);
    page += std::string(0x100, '\x5A');
    std::string second = page + "SECURE_HP_SIGNATURE";
    second.resize(0x131, '\0');
    second += std::string(0x100, '\x5B') + std::string("\0SIG_END", 8);
    page.resize(0x1000, '\xFF');
    second.resize(0x1000, '\xFF');
    std::string other = page;
    other[0x800] = '\0';
    const std::string pages[] = { page, second, other };
    for (int i = 0; i < 3; i++) {
        CAPTURE(i);
        TreeModel model;
        FfsParser parser(&model);
        const UByteArray image = toBytes(ffsVolume(std::vector<std::string>())
                                         + std::string(0x20, '\x11')
                                         + pages[i]
                                         + std::string(0x40, '\x22'));
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        const UModelIndex item = firstItem(model, Types::HpSignaturePage);
        REQUIRE(item.isValid() == (i != 2));
        if (i == 2)
            continue;
        CHECK(str(model.name(item)) == "HP $FVMNSIG page");
        CHECK(model.fullSize(item) == 0x1000);
        const char* signaturesLine = i == 0 ? "Signatures: 1" : "Signatures: 2";
        CHECK(str(model.info(item)).find(signaturesLine) != std::string::npos);
    }
}

// The places of the regions in the flash below
static const UINT32 FLASH_SIZE = 0x10000;
static const UINT32 MAIN_VOLUME = 0x1000;
static const UINT32 MAIN_VOLUME_SIZE = 0x4000;
static const UINT32 PAGE = 0x5000;
static const UINT32 BACKUP = 0x6000;
static const UINT32 EC_FIRMWARE = 0x7000;
static const UINT32 EC_FIRMWARE_2 = 0x8000;
static const UINT32 NVRAM = 0x9000;
static const UINT32 BOOT_BLOCK = 0xA000;
static const UINT32 PD_FIRMWARE = 0xB000;
static const UINT32 REGION_SIZE = 0x1000;
static const UINT32 SECOND_SIGNATURE = PAGE + 0x131;

struct SignedFlash {
    bool hasDescriptor;
    bool hasSecondFirmware;
    bool hasPdFirmware;
    bool isBackupUsed;
    bool hasTemplate;
    bool hasKey;
    UINT32 pageAddress;   // What the ROM layout table says
    UINT32 bootBlockSize; // The same, or 0 for no table
    UINT32 changed;       // Offset of a byte that changes after the signature was made, or 0
};

static const std::string deliveredHeader = std::string("$FVBBSIG\x16\0\0\0", 12);

static std::string rawFile(const UByteArray & guid, const std::string & body)
{
    return ffsFileWithGuid(byteString(guid), EFI_FV_FILETYPE_RAW, body);
}

static std::string layoutOf(const SignedFlash & kind)
{
    const UINT32 flash = 0xFFFF0000;
    std::string entries = hpLayoutEntry(0x01, flash + MAIN_VOLUME, MAIN_VOLUME_SIZE)
        + hpLayoutEntry(0x02, kind.pageAddress, REGION_SIZE)
        + hpLayoutEntry(0x03, flash + BACKUP, REGION_SIZE)
        + hpLayoutEntry(0x04, flash + BOOT_BLOCK, 0) // Not used
        + hpLayoutEntry(0x04, flash + BOOT_BLOCK, kind.bootBlockSize)
        + hpLayoutEntry(0x05, flash + BACKUP, 0) // Not used
        + hpLayoutEntry(0x06, flash + NVRAM, REGION_SIZE)
        + hpLayoutEntry(0x09, flash + EC_FIRMWARE, REGION_SIZE);
    if (kind.hasSecondFirmware)
        entries += hpLayoutEntry(0x14, flash + EC_FIRMWARE_2, REGION_SIZE);
    if (kind.hasPdFirmware)
        entries += hpLayoutEntry(0x21, flash + PD_FIRMWARE, REGION_SIZE);
    return entries + std::string(16, '\0');
}

static std::string flashWithSignatures(const SignedFlash & kind)
{
    std::vector<std::string> files;
    if (kind.bootBlockSize != 0)
        files.push_back(hpLayoutFile(layoutOf(kind)));
    if (kind.hasKey)
        files.push_back(rawFile(HP_PUBLIC_KEY_FILE_GUID, weakTestKey()));
    if (kind.hasTemplate)
        files.push_back(ffsFileWithGuid(byteString(HP_BOOT_BLOCK_HEADER_FILE_GUID), EFI_FV_FILETYPE_FREEFORM,
                                        ffsSection(EFI_SECTION_RAW, deliveredHeader + "more")));
    std::string page("$FVMNSIG\0\0\0\0\0\0\0\0", 16);
    page += std::string(0x100, '\x5A') + "SECURE_HP_SIGNATURE";
    page.resize(SECOND_SIGNATURE - PAGE, '\0');
    page += std::string(0x100, '\xFF') + std::string("\0SIG_END", 8);

    // What is signed, first
    std::string flash(FLASH_SIZE, '\xFF');
    flash.replace(MAIN_VOLUME, MAIN_VOLUME_SIZE, ffsVolume(files, MAIN_VOLUME_SIZE));
    flash.replace(PAGE, page.size(), page);
    flash.replace(BACKUP, REGION_SIZE, deliveredHeader + std::string(REGION_SIZE - 12, 'b'));
    flash.replace(BOOT_BLOCK, REGION_SIZE, std::string(REGION_SIZE, 'x'));
    if (kind.hasPdFirmware)
        flash.replace(PD_FIRMWARE, REGION_SIZE, std::string(REGION_SIZE, 'p'));
    else if (!kind.hasSecondFirmware)
        flash.replace(EC_FIRMWARE, REGION_SIZE, std::string(REGION_SIZE, 'e'));
    std::vector<std::vector<UINT16>> regions;
    regions.push_back(region(0, 0, 0));
    regions.push_back(region(1, 1, 15));
    const std::string descriptor = intelDescriptor(regions);
    if (kind.hasDescriptor)
        flash.replace(0x10, 4, descriptor.substr(0x10, 4));
    const std::string signature = weakKeySignature(
        TCG_HASH_ALGORITHM_ID_SHA256, byteString(hashOf(TCG_HASH_ALGORITHM_ID_SHA256, toBytes(flash))));

    // Then the rest
    flash.replace(SECOND_SIGNATURE, signature.size(), std::string(signature.rbegin(), signature.rend()));
    flash.replace(EC_FIRMWARE, REGION_SIZE, std::string(REGION_SIZE, 'e'));
    flash.replace(EC_FIRMWARE_2, REGION_SIZE, std::string(REGION_SIZE, 'e'));
    flash.replace(NVRAM, REGION_SIZE, std::string(REGION_SIZE, 'n'));
    if (kind.hasDescriptor)
        flash.replace(0, descriptor.size(), descriptor);
    if (kind.isBackupUsed)
        flash.replace(BACKUP, 12, HP_BOOT_BLOCK_MARKER2);
    if (kind.changed != 0)
        flash[kind.changed] ^= 1;
    return flash;
}

TEST_CASE("The first signature of HP's page covers the volume with its hash, or no known bytes")
{
    const SignedFlash kind = { false, false, false, false, false, true, 0xFFFF0000 + PAGE, REGION_SIZE, 0 };
    const std::string flash = flashWithSignatures(kind);
    const UByteArray hash =
        hashOf(TCG_HASH_ALGORITHM_ID_SHA256, toBytes(flash.substr(MAIN_VOLUME, MAIN_VOLUME_SIZE)));
    const std::string signature = weakKeySignature(TCG_HASH_ALGORITHM_ID_SHA256, byteString(hash));
    for (int isChanged = 0; isChanged < 2; isChanged++) {
        CAPTURE(isChanged);
        std::string bytes = flash;
        bytes.replace(PAGE + sizeof(HP_SIGNATURE_PAGE_HEADER) - signature.size(), signature.size(),
                      std::string(signature.rbegin(), signature.rend()));
        if (isChanged)
            bytes[MAIN_VOLUME + MAIN_VOLUME_SIZE - 1] ^= 1;
        const UByteArray image = toBytes(bytes);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        const UModelIndex item = firstItem(model, Types::HpSignaturePage);
        const std::string result = isChanged ? "invalid, no volume has the signed hash" : "valid";
        CHECK(str(model.info(item)).find("Signature 1: " + result + "\n") != std::string::npos);
        CHECK(hasMessage(parser, "No volume has the hash that the HP $FVMNSIG page signs") == (isChanged != 0));
        const std::vector<INTEGRITY_RECORD> records = integrityOf(model, item, IntegrityMechanisms::HpSignature);
        REQUIRE(!records.empty());
        CHECK(records[0].result == integrityResultOf(!isChanged));
        const UINT32 offset = isChanged ? 0 : MAIN_VOLUME;
        const UINT32 size = isChanged ? 0 : MAIN_VOLUME_SIZE;
        CHECK(records[0].offset == offset);
        CHECK(records[0].size == size);
    }
}

TEST_CASE("The second signature of HP's page covers the flash as it was delivered")
{
    const UINT32 page = 0xFFFF0000 + PAGE;
    const struct {
        SignedFlash kind;
        const char* result;
        UINT8 record; // One of IntegrityResults, NotVerified for no record
    } cases[] = {
        { { false, false, false, false, false, true, page, REGION_SIZE, 0 }, "valid", IntegrityResults::Valid },
        { { true, true, false, true, true, true, page, REGION_SIZE, 0 }, "valid", IntegrityResults::Valid },
        { { true, true, false, true, true, true, page, REGION_SIZE, NVRAM }, "valid", IntegrityResults::Valid },
        { { true, true, false, true, true, true, page, REGION_SIZE, EC_FIRMWARE },
          "valid",
          IntegrityResults::Valid },
        { { true, false, false, true, true, true, page, REGION_SIZE, EC_FIRMWARE },
          "invalid",
          IntegrityResults::Invalid },
        { { true, false, true, true, true, true, page, REGION_SIZE, EC_FIRMWARE },
          "valid",
          IntegrityResults::Valid },
        { { true, true, true, true, true, true, page, REGION_SIZE, EC_FIRMWARE_2 },
          "valid",
          IntegrityResults::Valid },
        { { true, false, true, true, true, true, page, REGION_SIZE, PD_FIRMWARE },
          "invalid",
          IntegrityResults::Invalid },
        { { true, true, false, true, true, true, page, REGION_SIZE, BOOT_BLOCK },
          "invalid",
          IntegrityResults::Invalid },
        { { true, true, false, true, true, true, page, REGION_SIZE, BACKUP + 12 },
          "invalid",
          IntegrityResults::Invalid },
        { { true, true, false, true, true, true, page, REGION_SIZE, PAGE + 0x20 },
          "invalid",
          IntegrityResults::Invalid },
        { { true, true, false, true, false, true, page, REGION_SIZE, 0 },
          "the image doesn't hold the old header of the boot block's backup",
          IntegrityResults::NotVerified },
        { { true, true, false, true, true, true, page + 0x1000, REGION_SIZE, 0 },
          "no ROM layout table leads to the page",
          IntegrityResults::NotVerified },
        { { true, true, false, true, true, true, page, 0, 0 },
          "no ROM layout table leads to the page",
          IntegrityResults::NotVerified },
        { { true, true, false, true, true, true, page, 0x6001, 0 },
          "the ROM layout table doesn't fit the image",
          IntegrityResults::NotVerified },
        { { true, true, false, true, true, false, page, REGION_SIZE, 0 },
          "the image doesn't hold the key",
          IntegrityResults::NotVerified },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const SignedFlash & kind = cases[i].kind;
        const UByteArray image = toBytes(flashWithSignatures(kind));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        const UModelIndex item = firstItem(model, Types::HpSignaturePage);
        REQUIRE(item.isValid());
        CHECK(model.base(item) == PAGE);
        const std::string info = str(model.info(item)) + "\n";
        const bool isJudged = cases[i].record != IntegrityResults::NotVerified;
        // A reason stands behind the label or in the line below
        const std::string label = isJudged ? "Signature 2: " : "Signature 2: not verified";
        CHECK(info.find(label) != std::string::npos);
        const std::string before = isJudged ? label : std::string();
        CHECK(info.find(before + cases[i].result + "\n") != std::string::npos);
        const bool isInvalid = cases[i].record == IntegrityResults::Invalid;
        CHECK(hasMessage(parser, "Signature 2 of the HP $FVMNSIG page is invalid") == isInvalid);

        const std::vector<INTEGRITY_RECORD> records = integrityOf(model, item, IntegrityMechanisms::HpSignature);
        if (!isJudged) {
            CHECK(records.empty());
            continue;
        }
        std::vector<std::pair<UINT32, UINT32>> expected;
        expected.push_back(std::make_pair(MAIN_VOLUME, MAIN_VOLUME_SIZE));
        expected.push_back(std::make_pair(PAGE, SECOND_SIGNATURE - PAGE));
        expected.push_back(
            std::make_pair(SECOND_SIGNATURE + 0x100, PAGE + REGION_SIZE - SECOND_SIGNATURE - 0x100));
        if (kind.isBackupUsed)
            expected.push_back(std::make_pair(BACKUP + 12, REGION_SIZE - 12));
        else
            expected.push_back(std::make_pair(BACKUP, REGION_SIZE));
        expected.push_back(std::make_pair(BOOT_BLOCK, REGION_SIZE));
        if (kind.hasPdFirmware)
            expected.push_back(std::make_pair(PD_FIRMWARE, REGION_SIZE));
        else if (!kind.hasSecondFirmware)
            expected.push_back(std::make_pair(EC_FIRMWARE, REGION_SIZE));
        if (kind.hasDescriptor)
            expected.push_back(std::make_pair((UINT32)0x10, (UINT32)4));
        REQUIRE(records.size() == expected.size());
        std::map<UINT32, std::string> ranges; // The lines of the info by their offset
        for (size_t j = 0; j < records.size(); j++) {
            CAPTURE(j);
            CHECK(records[j].offset == expected[j].first);
            CHECK(records[j].size == expected[j].second);
            CHECK(records[j].result == cases[i].record);
            CHECK(records[j].group == records[0].group);
            const UINT32 size = expected[j].second;
            ranges[expected[j].first] =
                str(usprintf("Signed range: base %Xh, size %Xh (%u)\n", expected[j].first, size, size));
        }
        std::string lines = "\n";
        for (std::map<UINT32, std::string>::const_iterator range = ranges.begin(); range != ranges.end(); ++range)
            lines += range->second;
        CHECK(info.find(lines) != std::string::npos);
        SIGNATURE_BLOCK_RECORD own = { };
        REQUIRE(model.record(item, own));
        CHECK(own.offset == SECOND_SIGNATURE);
        CHECK(own.size == 0x100);
    }
}

TEST_CASE("A ROM layout table with a region that is too small doesn't tell what HP's second signature covers")
{
    // The end of the flash cuts through the marker that the firmware writes over the start of the backup
    const struct {
        UINT32 pageSize;
        UINT32 backupSize;
        bool fits;
    } cases[] = {
        { 0x231, 12, true }, { 0x230, 12, false }, { 0x231, 11, false }, { 0x231, 4, false }, { 0x231, 1, false },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const UINT32 backup = FLASH_SIZE - cases[i].backupSize;
        std::vector<std::string> files;
        files.push_back(hpLayoutFile(hpLayoutEntry(0x02, 0xFFFF0000 + PAGE, cases[i].pageSize)
                                     + hpLayoutEntry(0x03, 0xFFFF0000 + backup, cases[i].backupSize)
                                     + std::string(16, '\0')));
        files.push_back(rawFile(HP_PUBLIC_KEY_FILE_GUID, weakTestKey()));
        files.push_back(ffsFileWithGuid(byteString(HP_BOOT_BLOCK_HEADER_FILE_GUID), EFI_FV_FILETYPE_FREEFORM,
                                        ffsSection(EFI_SECTION_RAW, deliveredHeader)));
        std::string page("$FVMNSIG\0\0\0\0\0\0\0\0", 16);
        page += std::string(0x100, '\x5A') + "SECURE_HP_SIGNATURE";
        page.resize(SECOND_SIGNATURE - PAGE, '\0');
        const std::string signature =
            weakKeySignature(TCG_HASH_ALGORITHM_ID_SHA256, std::string(SHA256_HASH_SIZE, '\x77'));
        page += std::string(signature.rbegin(), signature.rend()) + std::string("\0SIG_END", 8);
        std::string image(FLASH_SIZE + 0x40, '\xFF');
        image.replace(MAIN_VOLUME, MAIN_VOLUME_SIZE, ffsVolume(files, MAIN_VOLUME_SIZE));
        image.replace(PAGE, page.size(), page);
        image.replace(backup, 12, HP_BOOT_BLOCK_MARKER2);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(image)) == U_SUCCESS);
        const std::string info = str(model.info(firstItem(model, Types::HpSignaturePage)));
        CHECK((info.find("Signature 2: invalid") != std::string::npos) == cases[i].fits);
        CHECK((info.find("the ROM layout table doesn't fit the image") != std::string::npos) == !cases[i].fits);
    }
}

TEST_CASE("The flash that HP's page signs can have other bytes behind it in the file")
{
    const SignedFlash kind = { true, true, false, true, true, true, 0xFFFF0000 + PAGE, REGION_SIZE, 0 };
    const std::string flash = flashWithSignatures(kind);
    const struct {
        std::string image;
        bool isValid;
    } cases[] = {
        { flash + std::string(0x450, 'x'), true },
        { flash + std::string(FLASH_SIZE - 1, 'x'), true },
        { flash + std::string(FLASH_SIZE, 'x'), false }, // Of a flash of twice the size
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(cases[i].image)) == U_SUCCESS);
        const std::string info = str(model.info(firstItem(model, Types::HpSignaturePage)));
        CHECK((info.find("Signature 2: valid\n") != std::string::npos) == cases[i].isValid);
        CHECK(info.find("Signature 2: invalid") == std::string::npos);
    }
}

TEST_SUITE_END();

}
