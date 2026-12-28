/* hp_volume_blocks_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Tests of the $HS2, $HCS and $HSS blocks of HP.
 */

#include <cstring>
#include <string>
#include <utility>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../databases.h"
#include "../../ffsparser.h"
#include "../../parserinvariants.h"
#include "../../records.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "../../utility.h"
#include "../uefi/uefi_file.h"
#include "../uefi/uefi_section.h"
#include "hp_signature.h"
#include "hp_volume_blocks.h"

namespace {

TEST_SUITE_BEGIN("hp_volume_blocks");

static const UINT32 VOLUME_SIZE = 0x4000;
static const UINT32 HS2_SIZE = 0x120;
static const UINT32 HCS_SIZE = 0x10;
static const UINT32 HSS_SIZE = 0x120;
static const UINT32 BLOCKS_SIZE = HS2_SIZE + HCS_SIZE + HSS_SIZE;
static const UINT32 HS2_OFFSET = VOLUME_SIZE - BLOCKS_SIZE;
static const UINT32 HCS_OFFSET = HS2_OFFSET + HS2_SIZE;
static const UINT32 HSS_OFFSET = HCS_OFFSET + HCS_SIZE;

static std::string lowestFirst(const std::string & number)
{
    return std::string(number.rbegin(), number.rend());
}

static std::string keyFile(const UByteArray & guid, const std::string & key)
{
    return ffsFileWithGuid(byteString(guid), EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, key));
}

static std::string pemOfWeakKey()
{
    return byteString(rsaPublicKeyPem(lowestFirst(weakTestKey()), 65537));
}

// The volume that is packed, with the files that hold the keys
static std::string innerVolume(const bool hasKeys)
{
    std::vector<std::string> files(1, ffsFile(0x41, EFI_FV_FILETYPE_RAW, "inner"));
    if (hasKeys) {
        files.push_back(keyFile(HP_HS2_KEY_FILE_GUID, lowestFirst(weakTestKey())));
        files.push_back(keyFile(HP_HSS_KEY_FILE_GUID, pemOfWeakKey()));
    }
    return ffsVolume(files, 0x1000);
}

static std::string packedFile(const std::string & volume)
{
    return ffsFile(0x42, EFI_FV_FILETYPE_FIRMWARE_VOLUME_IMAGE,
                   lzmaSectionOf(ffsSection(EFI_SECTION_FIRMWARE_VOLUME_IMAGE, volume)));
}

static std::string signatureBlock(const bool isHss, const std::string & data)
{
    const UINT16 algorithm = isHss ? TCG_HASH_ALGORITHM_ID_SHA1 : TCG_HASH_ALGORITHM_ID_SHA256;
    std::string block = "$HS2";
    if (isHss)
        block = "$HSS";
    block += std::string(12, '\0');
    if (isHss)
        block += std::string(sizeof(EFI_GUID), '\0');
    else
        block += bytesOfHex("EE8CF19EF2D65641B6C6EE98927683C8");
    return block + lowestFirst(weakKeySignature(algorithm, byteString(hashOf(algorithm, toBytes(data)))));
}

static const std::string emptyChecksumBlock = std::string("$HCS") + std::string(12, '\0');

static void placeAtEnd(std::string & volume, const std::string & bytes)
{
    volume.replace(volume.size() - bytes.size(), bytes.size(), bytes);
}

// Fills in the checksum that is right for the volume, or one that is off by a number
static void setChecksum(std::string & volume, const UINT32 offset, const UINT32 error)
{
    put(volume, offset + 4, 0, 4);
    std::vector<UINT32> words(volume.size() / 4);
    memcpy(words.data(), volume.data(), volume.size());
    put(volume, offset + 4, calculateChecksum32(words.data(), (UINT32)volume.size()) + error, 4);
}

// A volume with the packed one given, and all three blocks for the one they were made for
static std::string outerVolume(const std::string & inner, const std::string & signedInner)
{
    std::string volume = ffsVolume({ packedFile(inner) }, VOLUME_SIZE);
    placeAtEnd(volume,
               signatureBlock(false, signedInner) + emptyChecksumBlock + signatureBlock(true, signedInner));
    setChecksum(volume, HCS_OFFSET, 0);
    return volume;
}

// The blocks of an image by their order, with their info
struct ParsedBlocks {
    ParsedBlocks(const std::string & bytes) : parser(&model)
    {
        const UByteArray image = toBytes(bytes);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        collect(UModelIndex());
    }

    void collect(const UModelIndex & index)
    {
        if (model.type(index) == Types::HpVolumeBlock) {
            items.push_back(index);
            infos.push_back(str(model.info(index)) + "\n");
        }
        for (int i = 0; i < model.rowCount(index); i++)
            collect(model.index(i, 0, index));
    }

    TreeModel model;
    FfsParser parser;
    std::vector<UModelIndex> items;
    std::vector<std::string> infos;
};

TEST_CASE("HP's blocks at the end of a volume verify the volume packed in it")
{
    const std::string inner = innerVolume(true);
    const ParsedBlocks image(outerVolume(inner, inner));
    CHECK_FALSE(unknownVolumeData(image.parser));
    CHECK(countItems(image.model, Types::Padding) == 0);
    REQUIRE(image.items.size() == 3);
    const struct {
        const char* name;
        UINT32 offset;
        UINT32 size;
    } blocks[] = { { "HP $HS2 block", HS2_OFFSET, HS2_SIZE },
                   { "HP $HCS block", HCS_OFFSET, HCS_SIZE },
                   { "HP $HSS block", HSS_OFFSET, HSS_SIZE } };
    for (size_t i = 0; i < 3; i++) {
        CAPTURE(i);
        CHECK(image.model.name(image.items[i]) == UString(blocks[i].name));
        CHECK(image.model.base(image.items[i]) == blocks[i].offset);
        CHECK(image.model.fullSize(image.items[i]) == blocks[i].size);
        CHECK(image.model.type(image.model.parent(image.items[i])) == Types::Volume);
    }
    CHECK(image.infos[0].find("GUID: 9EF18CEE-D6F2-4156-B6C6-EE98927683C8\n"
                              "Signature: valid\nHash algorithm: SHA256\n"
                              "Signed data: unpacked volume, size 1000h (4096)\n")
          != std::string::npos);
    CHECK(image.infos[1].find("Checksum: ") != std::string::npos);
    CHECK(image.infos[1].find("h, valid\n") != std::string::npos);
    CHECK(image.infos[2].find("Signature: valid\nHash algorithm: SHA1\n"
                              "Signed data: unpacked volume, size 1000h (4096)\n")
          != std::string::npos);
    CHECK_FALSE(hasMessage(image.parser, "is invalid"));

    // The record covers what the signed volume was unpacked from
    const UModelIndex section = firstItem(image.model, Types::Section);
    for (size_t i = 0; i < 3; i += 2) {
        CAPTURE(i);
        const std::vector<INTEGRITY_RECORD> records =
            integrityOf(image.model, image.items[i], IntegrityMechanisms::HpSignature);
        REQUIRE(records.size() == 1);
        CHECK(records[0].offset == image.model.base(section));
        CHECK(records[0].size == image.model.fullSize(section));
        CHECK(records[0].result == IntegrityResults::Valid);
        SIGNATURE_BLOCK_RECORD own = { };
        REQUIRE(image.model.record(image.items[i], own));
        CHECK(own.offset == blocks[i].offset + 0x20);
        CHECK(own.size == HP_SIGNATURE_SIZE);
    }

    const std::string security = str(image.parser.getSecurityInfo());
    CHECK(security.find(str(usprintf("HP $HS2 block found at base %Xh\n", HS2_OFFSET))
                        + "Public key: in the file 69B6D35F-F052-4E73-9D07-19442EEB3F38\nRSA signature:")
          != std::string::npos);
    CHECK(security.find(str(usprintf("HP $HSS block found at base %Xh\n", HSS_OFFSET))
                        + "Public key: in the file 298CAC74-76C2-4705-8DD2-26E44664E93D\nRSA signature:")
          != std::string::npos);
}

TEST_CASE("HP's signatures of a packed volume don't fit another one")
{
    const ParsedBlocks image(outerVolume(innerVolume(true), innerVolume(false)));
    REQUIRE(image.items.size() == 3);
    for (size_t i = 0; i < 3; i += 2) {
        CAPTURE(i);
        CHECK(image.infos[i].find("Signature: invalid\n") != std::string::npos);
        const std::vector<INTEGRITY_RECORD> records =
            integrityOf(image.model, image.items[i], IntegrityMechanisms::HpSignature);
        REQUIRE(records.size() == 1);
        CHECK(records[0].result == IntegrityResults::Invalid);
    }
    CHECK(hasMessage(image.parser, "Signature of the HP $HS2 block is invalid"));
    CHECK(hasMessage(image.parser, "Signature of the HP $HSS block is invalid"));
}

TEST_CASE("A signature of HP that can't be judged isn't called invalid")
{
    const std::string inner = innerVolume(true);
    const std::string withoutKeys = innerVolume(false);
    std::string plain = ffsVolume(
        { ffsFile(0x41, EFI_FV_FILETYPE_RAW, "plain"), keyFile(HP_HS2_KEY_FILE_GUID, lowestFirst(weakTestKey())) },
        VOLUME_SIZE);
    placeAtEnd(plain, signatureBlock(false, inner));
    std::string twice = ffsVolume({ packedFile(inner), packedFile(withoutKeys) }, VOLUME_SIZE);
    placeAtEnd(twice, signatureBlock(false, inner));
    const std::string outside = signatureBlock(false, inner) + ffsVolume({ packedFile(inner) }, VOLUME_SIZE);
    std::string wrongKey = outerVolume(inner, inner);
    wrongKey[HS2_OFFSET + 0x20] ^= 1;
    const std::pair<std::string, const char*> cases[] = {
        { outerVolume(withoutKeys, withoutKeys), "the image doesn't hold the key" },
        { wrongKey, "the image doesn't hold the key" },
        { plain, "its volume holds no unpacked volume" },
        { twice, "its volume holds more than one unpacked volume" },
        { outside, "the block isn't in a volume" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const ParsedBlocks image(cases[i].first);
        REQUIRE_FALSE(image.items.empty());
        CHECK(image.infos[0].find("Signature: not verified") != std::string::npos);
        CHECK(image.infos[0].find(std::string(cases[i].second) + "\n") != std::string::npos);
        CHECK_FALSE(hasMessage(image.parser, "Signature of the HP $HS2 block is invalid"));
    }
}

TEST_CASE("HP's $HSS block without a $HCS block signs the bytes in front of it")
{
    for (UINT32 i = 0; i < 2; i++) {
        CAPTURE(i);
        std::string volume = ffsVolume({ packedFile(innerVolume(true)) }, VOLUME_SIZE);
        placeAtEnd(volume, signatureBlock(true, volume.substr(0, HSS_OFFSET)));
        if (i == 1)
            volume[HSS_OFFSET - 1] = '\0';
        const ParsedBlocks image(std::string(0x1000, '\xFF') + volume);
        REQUIRE(image.items.size() == 1);
        const char* const result = i == 0 ? "valid" : "invalid";
        const std::string expected = str(usprintf("Signature: %s\nHash algorithm: SHA1\n"
                                                  "Signed data: base 1000h, size %Xh (%u)\n",
                                                  result, HSS_OFFSET, HSS_OFFSET));
        CHECK(image.infos[0].find(expected) != std::string::npos);
        const std::vector<INTEGRITY_RECORD> records =
            integrityOf(image.model, image.items[0], IntegrityMechanisms::HpSignature);
        REQUIRE(records.size() == 1);
        CHECK(records[0].offset == 0x1000);
        CHECK(records[0].size == HSS_OFFSET);
    }
}

TEST_CASE("HP's $HCS block makes the words of its volume add up to zero")
{
    const struct {
        UINT32 stored; // 0 for the right one
        const char* result;
        bool isInvalid;
    } cases[] = {
        { 0, "h, valid\n", false },
        { 0x12345678, "Checksum: 12345678h, invalid, should be ", true },
        { 1, "Checksum: 00000001h, invalid, should be ", true },
    };
    std::string volume = ffsVolume({ packedFile(innerVolume(true)) }, VOLUME_SIZE);
    placeAtEnd(volume, emptyChecksumBlock);
    const ParsedBlocks unset(volume);
    REQUIRE(unset.items.size() == 1);
    CHECK(unset.infos[0].find("Checksum: not set\n") != std::string::npos);
    CHECK_FALSE(hasMessage(unset.parser, "Checksum of the HP $HCS block is invalid"));

    const UINT32 offset = VOLUME_SIZE - HCS_SIZE;
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        setChecksum(volume, offset, 0);
        if (cases[i].stored != 0)
            put(volume, offset + 4, cases[i].stored, 4);
        const ParsedBlocks image(volume);
        REQUIRE(image.items.size() == 1);
        CHECK(image.infos[0].find(cases[i].result) != std::string::npos);
        CHECK(hasMessage(image.parser, "Checksum of the HP $HCS block is invalid") == cases[i].isInvalid);
    }

    // A word in front of the block makes 0 the right checksum
    put(volume, offset + 4, 0, 4);
    setChecksum(volume, offset - 8, 0);
    const ParsedBlocks zero(volume);
    REQUIRE(zero.items.size() == 1);
    CHECK(zero.infos[0].find("Checksum: 00000000h, valid\n") != std::string::npos);

    const ParsedBlocks outside(emptyChecksumBlock + ffsVolume({ packedFile(innerVolume(true)) }, VOLUME_SIZE));
    REQUIRE(outside.items.size() == 1);
    CHECK(outside.infos[0].find("Checksum: not verified, the block isn't in a volume\n") != std::string::npos);
}

TEST_CASE("HP's checksum block is found at the end of a volume and in front of the $HSS block there")
{
    const std::string hss = std::string("$HSS") + std::string(HSS_SIZE - 4, '\0');
    std::string otherZeros = emptyChecksumBlock;
    otherZeros[15] = '\1';
    const struct {
        std::string volume;
        bool isFound;
        UINT32 offset;
    } cases[] = {
        { std::string(0x40, 'x') + emptyChecksumBlock, true, 0x40 },
        { std::string(0x40, 'x') + emptyChecksumBlock + hss, true, 0x40 },
        { emptyChecksumBlock, true, 0 },
        { emptyChecksumBlock + std::string(0x10, 'x'), false, 0 },
        { std::string(0x40, 'x') + otherZeros, false, 0 },
        { emptyChecksumBlock.substr(1), false, 0 },
        { std::string(), false, 0 },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        UINT32 offset = 0;
        HP_VOLUME_CHECKSUM_BLOCK block = { };
        CHECK(findHpVolumeChecksum(toBytes(cases[i].volume), offset, block) == cases[i].isFound);
        if (cases[i].isFound)
            CHECK(offset == cases[i].offset);
    }
}

TEST_CASE("HP's blocks need all their bytes and the zeros behind the signature")
{
    const std::string hs2 = signatureBlock(false, "data");
    const std::string hss = signatureBlock(true, "data");
    const struct {
        std::string block;
        size_t zeros; // How many of the bytes behind the signature have to be zero
    } cases[] = { { hs2, 12 }, { hss, 12 + sizeof(EFI_GUID) }, { emptyChecksumBlock, 0 } };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const std::string & block = cases[i].block;
        const std::string volume = ffsVolume({ ffsFile(0x41, EFI_FV_FILETYPE_RAW, "file") }, 0x1000);
        const std::string rest = std::string(0x40, 'x');
        CHECK(ParsedBlocks(volume + rest + block + rest).items.size() == 1);
        CHECK(ParsedBlocks(volume + rest + block).items.size() == 1);
        CHECK(ParsedBlocks(volume + rest + block.substr(0, block.size() - 1)).items.empty());
        const size_t start = cases[i].zeros == 0 ? 8 : 4; // Behind the checksum
        const size_t end = cases[i].zeros == 0 ? block.size() : 4 + cases[i].zeros;
        for (size_t j = start; j < end; j++) {
            CAPTURE(j);
            std::string other = block;
            other[j] = '\1';
            CHECK(ParsedBlocks(volume + rest + other + rest).items.empty());
        }
    }
}

TEST_CASE("The key of HP's $HSS block is in one of two files, and only the first keys are tried")
{
    const std::string wrong(HP_SIGNATURE_SIZE, '\x77');
    const struct {
        const UByteArray & guid;
        std::string key;
        int others; // Files with another key in front of it
        bool isValid;
    } cases[] = {
        { HP_HSS_KEY_FILE_GUID, pemOfWeakKey(), 0, true },
        { HP_HSS_KEY_FILE_GUID_2, pemOfWeakKey(), 0, true },
        { HP_HSS_KEY_FILE_GUID_2, "x" + pemOfWeakKey(), 0, true },
        { HP_HSS_KEY_FILE_GUID, lowestFirst(weakTestKey()), 0, false }, // Not a PEM text
        { HP_HSS_KEY_FILE_GUID, pemOfWeakKey().substr(0, 0x100), 0, false },
        { HP_HS2_KEY_FILE_GUID, lowestFirst(weakTestKey()), 0, false }, // The key of the other block
        { HP_HSS_KEY_FILE_GUID, pemOfWeakKey(), MAX_HP_KEY_FILES - 1, true },
        { HP_HSS_KEY_FILE_GUID, pemOfWeakKey(), MAX_HP_KEY_FILES, false },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::vector<std::string> files((size_t)cases[i].others, keyFile(HP_HS2_KEY_FILE_GUID, wrong));
        files.push_back(keyFile(cases[i].guid, cases[i].key));
        std::string volume = ffsVolume(files, VOLUME_SIZE);
        placeAtEnd(volume, signatureBlock(true, volume.substr(0, HSS_OFFSET)));
        const ParsedBlocks image(volume);
        REQUIRE(image.items.size() == 1);
        CHECK((image.infos[0].find("Signature: valid\n") != std::string::npos) == cases[i].isValid);
        const bool hasNoKey = image.infos[0].find("the image doesn't hold the key\n") != std::string::npos;
        CHECK(hasNoKey == !cases[i].isValid);
    }
}

TEST_CASE("HP's $HCS block isn't verified in a volume with a part of a word, or behind many others")
{
    std::string volume = ffsVolume({ ffsFile(0x41, EFI_FV_FILETYPE_RAW, "file") }, VOLUME_SIZE + 2);
    placeAtEnd(volume, emptyChecksumBlock);
    const ParsedBlocks image(volume);
    REQUIRE(image.items.size() == 1);
    CHECK(image.infos[0].find("Checksum: not verified") != std::string::npos);
    CHECK(image.infos[0].find("its volume has no whole number of words\n") != std::string::npos);

    std::string many = ffsVolume({ ffsFile(0x41, EFI_FV_FILETYPE_RAW, "file") }, 0x1000);
    for (int i = 0; i <= MAX_VERIFIED_ITEMS; i++)
        many += emptyChecksumBlock;
    const ParsedBlocks blocks(many);
    REQUIRE(blocks.items.size() == MAX_VERIFIED_ITEMS + 1);
    for (size_t i = 0; i < blocks.items.size(); i++) {
        CAPTURE(i);
        const bool isVerified = i < MAX_VERIFIED_ITEMS;
        CHECK((blocks.infos[i].find("Checksum: ") != std::string::npos) == isVerified);
        CHECK((blocks.infos[i].find("the image has too many HP volume blocks") == std::string::npos)
              == isVerified);
    }
}

TEST_SUITE_END();

}
