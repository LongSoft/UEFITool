/* hp_boot_copy_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Tests of the signed copy of the boot block in older firmware of HP.
 */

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
#include "hp_boot_copy.h"
#include "hp_signature.h"

namespace {

TEST_SUITE_BEGIN("hp_boot_copy");

// The volume with the copy, and the boot volume behind it. The boot block is the end of the latter
static const UINT32 COPY_VOLUME_SIZE = 0x4000;
static const UINT32 BOOT_BLOCK_SIZE = 0x1800;

static const std::string usedMark = std::string("HP BB BFR OK\x55\xAA\x55\xAA", 16);

static std::string copyBody(const std::string & bootBlock)
{
    return lzmaSectionOf(ffsSection(EFI_SECTION_RAW, bootBlock));
}

static std::string rawFile(const UByteArray & guid, const std::string & body)
{
    return ffsFileWithGuid(byteString(guid), EFI_FV_FILETYPE_RAW, body);
}

static std::string signatureFile(const std::string & signature)
{
    return rawFile(HP_BOOT_COPY_SIGNATURE_FILE_GUID, ffsSection(EFI_SECTION_RAW, signature));
}

static std::string signatureOf(const std::string & body, const UINT16 algorithm)
{
    const std::string signature = weakKeySignature(algorithm, byteString(hashOf(algorithm, toBytes(body))));
    return std::string(signature.rbegin(), signature.rend());
}

// The file with the text, or none
static UModelIndex fileWithText(const TreeModel & model, const char* text,
                                const UModelIndex & index = UModelIndex())
{
    if (model.type(index) == Types::File && model.text(index) == UString(text))
        return index;
    for (int i = 0; i < model.rowCount(index); i++) {
        const UModelIndex found = fileWithText(model, text, model.index(i, 0, index));
        if (found.isValid())
            return found;
    }
    return UModelIndex();
}

struct CopyCase {
    UINT16 algorithm;
    UINT32 keyDistance;
    bool isChanged; // The copy, after it was signed
    bool isUsed;
    const char* signature;
    UINT8 result;
};

TEST_CASE("The signature of HP's boot block copy is checked with the key in the boot volume")
{
    const char* const noKey = "Signature: not verified, the image doesn't hold the key\n";
    const UINT16 sha1 = TCG_HASH_ALGORITHM_ID_SHA1;
    const UINT16 sha256 = TCG_HASH_ALGORITHM_ID_SHA256;
    const CopyCase cases[] = {
        { sha1, HP_BOOT_KEY_DISTANCE, false, false, "Signature: valid\nHash algorithm: SHA1\n",
          IntegrityResults::Valid },
        { sha256, HP_BOOT_KEY_DISTANCE2, false, false, "Signature: valid\nHash algorithm: SHA256\n",
          IntegrityResults::Valid },
        { sha1, HP_BOOT_KEY_DISTANCE, true, false, "Signature: invalid\nHash algorithm: SHA1\n",
          IntegrityResults::Invalid },
        { sha1, HP_BOOT_KEY_DISTANCE, false, true, "Signature: valid\nHash algorithm: SHA1\n",
          IntegrityResults::Valid },
        { sha1, 0, false, false, noKey, IntegrityResults::NotVerified },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const CopyCase & kind = cases[i];
        const std::string bootVolume = hpBootVolume(kind.keyDistance);
        std::string body = copyBody(bootVolume.substr(bootVolume.size() - BOOT_BLOCK_SIZE));
        const std::string signature = signatureOf(body, kind.algorithm);
        if (kind.isChanged)
            body = copyBody(std::string(BOOT_BLOCK_SIZE, '\x33'));
        std::string volume =
            ffsVolume({ rawFile(HP_BOOT_COPY_FILE_GUID, body), signatureFile(signature) }, COPY_VOLUME_SIZE);
        if (kind.isUsed)
            volume.replace(0, usedMark.size(), usedMark);
        const UByteArray image = toBytes(volume + bootVolume);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        CHECK(countItems(model, Types::HpBootCopyMark) == 0);

        const UModelIndex copy = fileWithText(model, "Boot block copy");
        const UModelIndex file = fileWithText(model, "Signature of the boot block copy");
        REQUIRE(copy.isValid());
        REQUIRE(file.isValid());
        CHECK(model.header(copy).left(16) == HP_BOOT_COPY_FILE_GUID);
        CHECK(model.header(file).left(16) == HP_BOOT_COPY_SIGNATURE_FILE_GUID);

        const std::string info = str(model.info(file)) + "\n";
        CHECK(info.find(kind.signature) != std::string::npos);
        const UINT32 start = model.base(copy) + model.headerSize(copy);
        const UINT32 size = (UINT32)body.size();
        const std::string range = str(usprintf("Signed data: base %Xh, size %Xh (%u)\n", start, size, size));
        CHECK((info.find(range) != std::string::npos) == (kind.keyDistance != 0));
        const std::string place = "Boot block: base 4800h, size 1800h (6144)\n";
        CHECK((info.find(place) != std::string::npos) == (kind.keyDistance != 0));
        const char* const used = kind.isUsed ? "Already used: Yes\n" : "Already used: No\n";
        CHECK(info.find(used) != std::string::npos);
        CHECK(hasMessage(parser, "Signature of the HP boot block copy is invalid") == kind.isChanged);

        const std::vector<INTEGRITY_RECORD> records = integrityOf(model, file, IntegrityMechanisms::HpSignature);
        REQUIRE(records.size() == 1);
        CHECK(records[0].offset == start);
        CHECK(records[0].size == size);
        CHECK(records[0].result == kind.result);
        SIGNATURE_BLOCK_RECORD own = { };
        REQUIRE(model.record(file, own));
        CHECK(own.offset == model.base(file) + model.headerSize(file) + 4);
        CHECK(own.size == HP_SIGNATURE_SIZE);

        // Only a copy that firmware would use tells where it writes the boot block
        BOOT_BLOCK_COPY_RECORD bootBlock = { };
        const bool isWritten = kind.result == IntegrityResults::Valid && !kind.isUsed;
        CHECK(model.record(file, bootBlock) == isWritten);
        if (isWritten) {
            CHECK(bootBlock.offset == COPY_VOLUME_SIZE + 0x2000 - BOOT_BLOCK_SIZE);
            CHECK(bootBlock.size == BOOT_BLOCK_SIZE);
        }

        const std::string security = str(parser.getSecurityInfo());
        const std::string title =
            str(usprintf("Signature of the HP boot block copy found at base %Xh\n", model.base(file)));
        CHECK(security.find(title) != std::string::npos);
        CHECK((security.find(title + "Public key: at base ") != std::string::npos) == (kind.keyDistance != 0));
    }
}

TEST_CASE("Files that aren't HP's boot block copy with its signature are parsed as others")
{
    const std::string bootVolume = hpBootVolume(HP_BOOT_KEY_DISTANCE);
    const std::string body = copyBody(std::string(BOOT_BLOCK_SIZE, '\x33'));
    const std::string signature = signatureOf(body, TCG_HASH_ALGORITHM_ID_SHA1);
    const std::string copy = rawFile(HP_BOOT_COPY_FILE_GUID, body);
    const struct {
        std::vector<std::string> files;
        const char* signature; // The result, or NULL if the file isn't one with a signature
    } cases[] = {
        { { copy, signatureFile(signature.substr(1)) }, NULL },
        { { copy, signatureFile(signature + "X") }, NULL },
        { { signatureFile(signature) }, "Signature: not verified, its volume holds no copy" },
        // The file with the copy holds no packed boot block
        { { rawFile(HP_BOOT_COPY_FILE_GUID, "copy"),
            signatureFile(signatureOf("copy", TCG_HASH_ALGORITHM_ID_SHA1)) },
          "Signature: valid" },
        // The copy is larger than all of the flash
        { { rawFile(HP_BOOT_COPY_FILE_GUID, copyBody(std::string(0x6001, '\x33'))), signatureFile(signature) },
          "Signature: invalid" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const UByteArray image = toBytes(ffsVolume(cases[i].files, COPY_VOLUME_SIZE) + bootVolume);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        const UModelIndex file = fileWithText(model, "Signature of the boot block copy");
        CHECK(file.isValid() == (cases[i].signature != NULL));
        if (!file.isValid())
            continue;
        const std::string info = str(model.info(file));
        CHECK(info.find(cases[i].signature) != std::string::npos);
        CHECK(info.find("Boot block:") == std::string::npos);
        BOOT_BLOCK_COPY_RECORD bootBlock = { };
        CHECK_FALSE(model.record(file, bootBlock));
    }
}

TEST_CASE("Only the first signatures of HP's boot block copies in the flash itself are verified")
{
    const std::string body = copyBody(std::string(BOOT_BLOCK_SIZE, '\x33'));
    const std::string volume = ffsVolume(
        { rawFile(HP_BOOT_COPY_FILE_GUID, body), signatureFile(signatureOf(body, TCG_HASH_ALGORITHM_ID_SHA1)) },
        COPY_VOLUME_SIZE);
    std::string image;
    for (int i = 0; i <= MAX_VERIFIED_ITEMS; i++)
        image += volume;
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(image + hpBootVolume(HP_BOOT_KEY_DISTANCE))) == U_SUCCESS);
    for (int i = 0; i <= MAX_VERIFIED_ITEMS; i++) {
        CAPTURE(i);
        const char* text = "Signature of the boot block copy";
        const UModelIndex file = fileWithText(model, text, model.index(i, 0, model.index(0, 0)));
        REQUIRE(file.isValid());
        const bool isVerified = i < MAX_VERIFIED_ITEMS;
        CHECK((str(model.info(file)).find("Signature: valid") != std::string::npos) == isVerified);
    }

    // Unpacked data has no place in the flash that a record could name
    const std::string packed = ffsFile(0x34, EFI_FV_FILETYPE_FIRMWARE_VOLUME_IMAGE,
                                       lzmaSectionOf(ffsSection(EFI_SECTION_FIRMWARE_VOLUME_IMAGE, volume)));
    TreeModel unpacked;
    FfsParser unpacking(&unpacked);
    REQUIRE(unpacking.parse(toBytes(ffsVolume({ packed }, 0x8000) + hpBootVolume(HP_BOOT_KEY_DISTANCE)))
            == U_SUCCESS);
    const UModelIndex file = fileWithText(unpacked, "Signature of the boot block copy");
    REQUIRE(file.isValid());
    CHECK_FALSE(unpacked.inImage(file));
    CHECK(str(unpacked.info(file)).find("Signature:") == std::string::npos);
}

TEST_CASE("The mark over a used boot block copy of HP is an item")
{
    const std::string page = padTo(usedMark, HP_BOOT_COPY_PAGE_SIZE, '\xFF');
    std::string otherNumber = page;
    otherNumber[15] = 'x';
    std::string otherData = page;
    otherData[HP_BOOT_COPY_PAGE_SIZE - 1] = 'x';
    const struct {
        std::string area;
        int items;
    } cases[] = {
        { page, 1 },
        { std::string(0x1000, '\xFF') + page + std::string(0x1000, '\x33'), 1 },
        { otherNumber, 0 },
        { otherData, 0 },
        { page.substr(0, HP_BOOT_COPY_PAGE_SIZE - 1), 0 },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const UByteArray image = toBytes(hpBootVolume(0) + cases[i].area);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        REQUIRE(countItems(model, Types::HpBootCopyMark) == cases[i].items);
        if (cases[i].items == 0)
            continue;
        const UModelIndex mark = firstItem(model, Types::HpBootCopyMark);
        CHECK(model.name(mark) == UString("HP boot block copy, already used"));
        CHECK(model.fullSize(mark) == HP_BOOT_COPY_PAGE_SIZE);
        CHECK(str(model.info(mark)).find("Marker: HP BB BFR OK") != std::string::npos);
    }
}

TEST_SUITE_END();

}
