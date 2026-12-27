/* hp_volume_signature_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Tests of the signature of a volume with the version block of HP.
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
#include "hp_signature.h"
#include "hp_volume_signature.h"

namespace {

TEST_SUITE_BEGIN("hp_volume_signature");

// The size of both volumes, the end of the first one with the signature and the version block, and the boot volume
static const UINT32 VOLUME_SIZE = 0x2000;
static const UINT32 SIGNATURE_OFFSET = VOLUME_SIZE - 0x120;
static const UINT32 BOOT_VOLUME = 0x20000;

struct SignedVolume {
    UINT32 base;
    UINT16 algorithm;
    UINT32 keyDistance; // From the end of the boot volume, or 0 for an image without the key
};

// A volume whose file is at the base given and which is signed, the way the firmware does it
static std::string signedVolume(const UINT16 algorithm)
{
    const std::string block = "$SIG0F.0A68PVI" + std::string(14, '\0') + std::string(4, '\xFF');
    std::string volume = ffsVolume({ ffsFile(0x31, EFI_FV_FILETYPE_FREEFORM, "signed") }, VOLUME_SIZE);
    volume.replace(volume.size() - block.size(), block.size(), block);
    const std::string signature = weakKeySignature(algorithm, byteString(hashOf(algorithm, toBytes(volume))));
    volume.replace(SIGNATURE_OFFSET, signature.size(), std::string(signature.rbegin(), signature.rend()));
    return volume;
}

// The signed volume, and the one with the key behind it
static std::string signedImage(const SignedVolume & kind)
{
    std::string image(BOOT_VOLUME, '\xFF');
    image.replace(kind.base, VOLUME_SIZE, signedVolume(kind.algorithm));
    return image + hpBootVolume(kind.keyDistance);
}

TEST_CASE("HP's signature of a volume is checked with the key in the boot volume")
{
    const char* const sha1 = "Hash algorithm: SHA1\n";
    const char* const sha256 = "Hash algorithm: SHA256\n";
    const char* const noKey = "Signature: not verified, the image doesn't hold the key";
    const char* const unknown = "Signature: not verified, the signed data isn't known\n";
    const struct {
        SignedVolume kind;
        UINT32 changed; // Offset of a changed byte in the volume, or 0
        const char* result;
        const char* hash;
        UINT8 record;
    } cases[] = {
        { { 0x10000, TCG_HASH_ALGORITHM_ID_SHA1, 0x208 }, 0, "Signature: valid\n", sha1, IntegrityResults::Valid },
        { { 0x10000, TCG_HASH_ALGORITHM_ID_SHA256, 0xA00 },
          0,
          "Signature: valid\n",
          sha256,
          IntegrityResults::Valid },
        { { 0x10000, TCG_HASH_ALGORITHM_ID_SHA1, 0xA00 },
          0x60,
          "Signature: invalid\n",
          sha1,
          IntegrityResults::Invalid },
        // The version, behind the signature
        { { 0x10000, TCG_HASH_ALGORITHM_ID_SHA1, 0xA00 },
          VOLUME_SIZE - 0x1C,
          "Signature: invalid\n",
          sha1,
          IntegrityResults::Invalid },
        // The checksum isn't signed, but it counts as the one of a volume without a signature then
        { { 0x10000, TCG_HASH_ALGORITHM_ID_SHA1, 0xA00 },
          VOLUME_SIZE - 1,
          "Signature: valid\n",
          sha1,
          IntegrityResults::Valid },
        // A volume at another place can be signed together with data in front of it
        { { 0x11000, TCG_HASH_ALGORITHM_ID_SHA1, 0xA00 }, 0, "Signature: valid\n", sha1, IntegrityResults::Valid },
        { { 0x11000, TCG_HASH_ALGORITHM_ID_SHA1, 0xA00 }, 0x60, unknown, sha1, IntegrityResults::NotVerified },
        { { 0x10000, TCG_HASH_ALGORITHM_ID_SHA1, 0 }, 0, noKey, "", IntegrityResults::NotVerified },
        // No key opens a changed signature
        { { 0x10000, TCG_HASH_ALGORITHM_ID_SHA1, 0xA00 },
          SIGNATURE_OFFSET,
          noKey,
          "",
          IntegrityResults::NotVerified },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const UINT32 base = cases[i].kind.base;
        std::string bytes = signedImage(cases[i].kind);
        if (cases[i].changed != 0)
            bytes[base + cases[i].changed] ^= 1;
        const UByteArray image = toBytes(bytes);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        CHECK_FALSE(unknownVolumeData(parser));
        REQUIRE(countItems(model, Types::HpVolumeSignature) == 1);
        const UModelIndex item = firstItem(model, Types::HpVolumeSignature);
        CHECK(model.name(item) == UString("HP volume signature"));
        CHECK(model.base(item) == base + SIGNATURE_OFFSET);
        CHECK(model.fullSize(item) == 0x100);
        CHECK(model.type(model.parent(item)) == Types::Volume);
        const UModelIndex block = model.index(item.row() + 1, 0, model.parent(item));
        CHECK(model.type(block) == Types::HpVersionBlock);

        const std::string info = str(model.info(item)) + "\n";
        CHECK(info.find(cases[i].result) != std::string::npos);
        CHECK(info.find(cases[i].hash) != std::string::npos);
        const bool isJudged = cases[i].record != IntegrityResults::NotVerified;
        const std::string place = str(usprintf("Signed volume: base %Xh, size 2000h (8192)\n", base));
        CHECK((info.find(place) != std::string::npos) == isJudged);
        const bool isInvalid = cases[i].record == IntegrityResults::Invalid;
        CHECK(hasMessage(parser, "HP volume signature is invalid") == isInvalid);

        const std::vector<INTEGRITY_RECORD> records = integrityOf(model, item, IntegrityMechanisms::HpSignature);
        REQUIRE(records.size() == 2);
        CHECK(records[0].offset == base);
        CHECK(records[0].size == SIGNATURE_OFFSET);
        CHECK(records[1].offset == base + SIGNATURE_OFFSET + 0x100);
        CHECK(records[1].size == 0x1C);
        CHECK(records[0].group == records[1].group);
        CHECK(records[0].result == cases[i].record);
        CHECK(records[1].result == cases[i].record);
        SIGNATURE_BLOCK_RECORD own = { };
        REQUIRE(model.record(item, own));
        CHECK(own.offset == base + SIGNATURE_OFFSET);
        CHECK(own.size == 0x100);

        const std::string security = str(parser.getSecurityInfo());
        const UINT32 key = BOOT_VOLUME + VOLUME_SIZE - cases[i].kind.keyDistance;
        const std::string keyLine = str(usprintf("Public key: at base %Xh\n", key));
        const std::string title =
            str(usprintf("HP volume signature found at base %Xh\n", base + SIGNATURE_OFFSET));
        CHECK(security.find(title) != std::string::npos);
        const bool isOpened = cases[i].hash[0] != '\0';
        CHECK((security.find(title + keyLine + "RSA signature:") != std::string::npos) == isOpened);
    }
}

TEST_CASE("The key of HP's signatures is searched for in the last volumes of the flash")
{
    const std::string volume = signedVolume(TCG_HASH_ALGORITHM_ID_SHA1);
    const std::string keyVolume = hpBootVolume(HP_BOOT_KEY_DISTANCE2);
    const std::string other = ffsVolume({ ffsFile(0x33, EFI_FV_FILETYPE_RAW, "other") }, 0x1000);
    const size_t others[] = { MAX_HP_KEY_VOLUMES - 1, MAX_HP_KEY_VOLUMES };
    for (size_t i = 0; i < 2; i++) {
        CAPTURE(i);
        std::string image = volume + keyVolume;
        for (size_t j = 0; j < others[i]; j++)
            image += other;
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(image)) == U_SUCCESS);
        const std::string info = str(model.info(firstItem(model, Types::HpVolumeSignature)));
        CHECK((info.find("Signature: valid") != std::string::npos) == (i == 0));
    }
}

TEST_CASE("Only bytes between free space and HP's version block at the end of a volume are a signature")
{
    const std::string whole = signedVolume(TCG_HASH_ALGORITHM_ID_SHA1);
    std::string cases[3] = { whole, whole, whole };
    cases[0].replace(SIGNATURE_OFFSET, 0x100, std::string(0x100, '\x5A')); // Not a number anybody would sign with
    cases[1][VOLUME_SIZE - 0x1A] = 'x';                                    // No version, and so no version block
    // Blank bytes behind the block
    cases[2].erase(SIGNATURE_OFFSET - 0x10, 0x10);
    cases[2] += std::string(0x10, '\xFF');
    for (size_t i = 0; i < 3; i++) {
        CAPTURE(i);
        const UByteArray image = toBytes(cases[i]);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(countItems(model, Types::HpVolumeSignature) == 0);
        const int blocks = i == 1 ? 0 : 1;
        CHECK(countItems(model, Types::HpVersionBlock) == blocks);
        CHECK(unknownVolumeData(parser));
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("HP's signature behind other data of a volume is found and checked too")
{
    std::string volume = signedVolume(TCG_HASH_ALGORITHM_ID_SHA1);
    volume.replace(SIGNATURE_OFFSET - 0x40, 0x40, std::string(0x40, '\x77'));
    const std::string keyVolume = hpBootVolume(HP_BOOT_KEY_DISTANCE2);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(volume + keyVolume)) == U_SUCCESS);
    CHECK(unknownVolumeData(parser));
    const UModelIndex item = firstItem(model, Types::HpVolumeSignature);
    REQUIRE(item.isValid());
    CHECK(str(model.info(item)).find("Signature: invalid") != std::string::npos);
}

TEST_CASE("HP's signature that isn't at the end of its volume isn't verified")
{
    const std::string end = signedVolume(TCG_HASH_ALGORITHM_ID_SHA1).substr(SIGNATURE_OFFSET);
    const std::string volume = ffsVolume({ ffsFile(0x31, EFI_FV_FILETYPE_RAW, end) }, VOLUME_SIZE);
    const std::string images[] = { volume, end };
    for (size_t i = 0; i < 2; i++) {
        CAPTURE(i);
        const UByteArray image = toBytes(images[i] + hpBootVolume(HP_BOOT_KEY_DISTANCE2));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        const std::string reason = "Signature: not verified, it isn't at the end of a volume";
        const UModelIndex item = firstItem(model, Types::HpVolumeSignature);
        REQUIRE(item.isValid() == (i == 0));
        if (i == 0) {
            CHECK(str(model.info(item)).find(reason) != std::string::npos);
            CHECK(integrityOf(model, item, IntegrityMechanisms::HpSignature).empty());
        }
    }
}

TEST_CASE("Only the first signatures of volumes in an image are verified")
{
    std::string image;
    for (int i = 0; i <= MAX_VERIFIED_ITEMS; i++)
        image += signedVolume(TCG_HASH_ALGORITHM_ID_SHA1);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(image + hpBootVolume(HP_BOOT_KEY_DISTANCE2))) == U_SUCCESS);
    REQUIRE(countItems(model, Types::HpVolumeSignature) == MAX_VERIFIED_ITEMS + 1);
    for (int i = 0; i <= MAX_VERIFIED_ITEMS; i++) {
        CAPTURE(i);
        const UModelIndex item = firstItem(model, Types::HpVolumeSignature, model.index(i, 0, model.index(0, 0)));
        REQUIRE(item.isValid());
        const bool isVerified = i < MAX_VERIFIED_ITEMS;
        CHECK((str(model.info(item)).find("Signature: valid") != std::string::npos) == isVerified);
    }
}

TEST_SUITE_END();

}
