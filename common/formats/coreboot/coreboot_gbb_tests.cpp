/* coreboot_gbb_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Tests of the block with the root key of verified boot.
 */
#include <cstddef>
#include <string>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffsparser.h"
#include "../../parserinvariants.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "../../utility.h"
#include "../uefi/uefi_file.h"
#include "../uefi/uefi_section.h"
#include "coreboot_gbb.h"

namespace {

TEST_SUITE_BEGIN("coreboot_gbb");

// Where the parts of the block below are in it, and the block in the image
static const UINT32 ID_OFFSET = sizeof(VBOOT_GBB_HEADER);
static const UINT32 ID_SIZE = 0x20;
static const UINT32 ROOT_KEY_OFFSET = ID_OFFSET + ID_SIZE;
static const UINT32 KEY_SIZE = 0x30;
static const UINT32 PICTURES_OFFSET = ROOT_KEY_OFFSET + KEY_SIZE;
static const UINT32 RECOVERY_KEY_OFFSET = PICTURES_OFFSET;
static const UINT32 BLOCK_SIZE = RECOVERY_KEY_OFFSET + KEY_SIZE;
static const UINT32 BLOCK_OFFSET = 0x100;

static const UINT64 RSA_4096_SHA256 = 7;
static const UINT64 RSA_8192_SHA512 = 11;

// The parser reads only the fields of a key, not the key itself
static std::string key(const UINT64 algorithm, const UINT64 version)
{
    std::string bytes(KEY_SIZE, '\x22');
    put(bytes, offsetof(VBOOT_KEY, Offset), sizeof(VBOOT_KEY), 8);
    put(bytes, offsetof(VBOOT_KEY, Size), KEY_SIZE - sizeof(VBOOT_KEY), 8);
    put(bytes, offsetof(VBOOT_KEY, Algorithm), algorithm, 8);
    put(bytes, offsetof(VBOOT_KEY, Version), version, 8);
    return bytes;
}

static void putPart(std::string & block, const size_t field, const UINT32 offset, const UINT32 size)
{
    put(block, field, offset, 4);
    put(block, field + 4, size, 4);
}

static std::string rootKeyBlock(const UINT32 flags = 0)
{
    static const char* const name = "BOARD TEST 1234";
    const UByteArray hash = hashOf(TCG_HASH_ALGORITHM_ID_SHA256, UByteArray(name));
    std::string header(sizeof(VBOOT_GBB_HEADER), '\0');
    header.replace(0, 4, "$GBB");
    put(header, offsetof(VBOOT_GBB_HEADER, MajorVersion), 1, 2);
    put(header, offsetof(VBOOT_GBB_HEADER, MinorVersion), 2, 2);
    put(header, offsetof(VBOOT_GBB_HEADER, HeaderSize), header.size(), 4);
    put(header, offsetof(VBOOT_GBB_HEADER, Flags), flags, 4);
    putPart(header, offsetof(VBOOT_GBB_HEADER, HardwareIdOffset), ID_OFFSET, ID_SIZE);
    putPart(header, offsetof(VBOOT_GBB_HEADER, RootKeyOffset), ROOT_KEY_OFFSET, KEY_SIZE);
    putPart(header, offsetof(VBOOT_GBB_HEADER, PicturesOffset), PICTURES_OFFSET, 0);
    putPart(header, offsetof(VBOOT_GBB_HEADER, RecoveryKeyOffset), RECOVERY_KEY_OFFSET, KEY_SIZE);
    header.replace(offsetof(VBOOT_GBB_HEADER, HardwareIdHash), SHA256_HASH_SIZE,
                   std::string(hash.constData(), (size_t)hash.size()));
    return header + padTo(name, ID_SIZE, '\0') + key(RSA_8192_SHA512, 1) + key(RSA_4096_SHA256, 5);
}

static UByteArray imageWith(const std::string & block)
{
    std::string bytes(0x1000, '\xFF');
    bytes.replace(BLOCK_OFFSET, block.size(), block);
    return imageWithControllerFirmware(bytes);
}

// The info of the block, which has a message when the hash of its hardware ID is wrong
static std::string infoOf(const std::string & block, const bool isHashInvalid = false)
{
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(imageWith(block)) == U_SUCCESS);
    REQUIRE(countItems(model, Types::VbootGbb) == 1);
    const std::string text = "Hardware ID hash of the Google binary block is invalid";
    CHECK(countMessages(parser, text, firstItem(model, Types::VbootGbb)) == (size_t)isHashInvalid);
    if (isHashInvalid)
        CHECK(messageLevel(parser, text) == MessageLevels::Error);
    return str(model.info(firstItem(model, Types::VbootGbb))) + "\n";
}

TEST_CASE("The block with the root key is an item with its flags, the hardware ID and both keys")
{
    const UByteArray image = imageWith(rootKeyBlock(0x39));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(image).empty());
    REQUIRE(countItems(model, Types::VbootGbb) == 1);
    const UModelIndex item = firstItem(model, Types::VbootGbb);
    CHECK(str(itemTypeToUString(Types::VbootGbb)) == "Google binary block");
    CHECK(str(model.name(item)) == "Google binary block");
    CHECK(str(model.text(item)) == "BOARD TEST 1234");
    CHECK(model.base(item) == BLOCK_OFFSET);
    CHECK(model.headerSize(item) == (int)sizeof(VBOOT_GBB_HEADER));
    CHECK(model.bodySize(item) == (int)(BLOCK_SIZE - sizeof(VBOOT_GBB_HEADER)));
    const std::string info = str(model.info(item));
    CHECK(info.find("Version: 1.2\n") != std::string::npos);
    CHECK(info.find("Flags: 00000039h\n  short developer screen\n  developer mode\n  boot from USB\n"
                    "  no rollback check\n")
          != std::string::npos);
    CHECK(info.find("Hardware ID: BOARD TEST 1234\nHardware ID hash: valid\n"
                    "Root key algorithm: Bh (RSA-8192 with SHA-512)\nRoot key version: 1\n"
                    "Recovery key algorithm: 7h (RSA-4096 with SHA-256)\nRecovery key version: 5")
          != std::string::npos);
    CHECK(info.find("Pictures") == std::string::npos);
}

TEST_CASE("Pictures, a wrong hash of the hardware ID, and a version without this hash are shown as they are")
{
    std::string changed = rootKeyBlock();
    changed[ID_OFFSET] = 'X';
    CHECK(infoOf(changed, true).find("Hardware ID: XOARD TEST 1234\nHardware ID hash: invalid")
          != std::string::npos);
    put(changed, offsetof(VBOOT_GBB_HEADER, MinorVersion), 1, 2);
    CHECK(infoOf(changed).find("Hardware ID hash") == std::string::npos);

    std::string withPictures = rootKeyBlock() + std::string(0x40, '\x33');
    putPart(withPictures, offsetof(VBOOT_GBB_HEADER, PicturesOffset), BLOCK_SIZE, 0x40);
    CHECK(infoOf(withPictures).find("Size of the pictures: 40h (64)\n") != std::string::npos);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(imageWith(withPictures)) == U_SUCCESS);
    CHECK(model.bodySize(firstItem(model, Types::VbootGbb))
          == (int)(BLOCK_SIZE + 0x40 - sizeof(VBOOT_GBB_HEADER)));
}

TEST_CASE("Data with the signature of a root key block and fields that make no sense is none")
{
    const struct {
        size_t offset;
        UINT32 value;
    } cases[] = {
        { 0, 0x42424725 },
        { offsetof(VBOOT_GBB_HEADER, MajorVersion), 0x00020002 },
        { offsetof(VBOOT_GBB_HEADER, HeaderSize), 0x7F },
        { offsetof(VBOOT_GBB_HEADER, HeaderSize), 0x81 },
        { offsetof(VBOOT_GBB_HEADER, HardwareIdOffset), 0x10 }, // In the header
        { offsetof(VBOOT_GBB_HEADER, HardwareIdOffset), 0xFFFFFFFF },
        { offsetof(VBOOT_GBB_HEADER, HardwareIdSize), 0xFFFFFFFF },
        { offsetof(VBOOT_GBB_HEADER, RootKeyOffset), 0x10000 }, // Behind the end of the data
        { offsetof(VBOOT_GBB_HEADER, RootKeySize), 0 },
        { offsetof(VBOOT_GBB_HEADER, RootKeySize), sizeof(VBOOT_KEY) - 1 },
        { offsetof(VBOOT_GBB_HEADER, RootKeySize), KEY_SIZE - 1 }, // The key doesn't end in it
        { offsetof(VBOOT_GBB_HEADER, PicturesSize), 0x10000 },
        { offsetof(VBOOT_GBB_HEADER, RecoveryKeySize), 0 },
        { ROOT_KEY_OFFSET + offsetof(VBOOT_KEY, Offset) + 4, 1 },
        { RECOVERY_KEY_OFFSET + offsetof(VBOOT_KEY, Size) + 4, 0xFFFFFFFF },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string block = rootKeyBlock();
        put(block, cases[i].offset, cases[i].value, 4);
        const UByteArray image = imageWith(block);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        CHECK(countItems(model, Types::VbootGbb) == 0);
    }
}

TEST_CASE("The end of a root key block that the data cuts off makes it none")
{
    const std::string block = rootKeyBlock();
    for (size_t cut = 0; cut < 2; cut++) {
        CAPTURE(cut);
        const std::string section = ffsSection(EFI_SECTION_RAW, block.substr(0, block.size() - cut));
        const UByteArray image =
            toBytes(ffsVolume({ ffsFile(1, EFI_FV_FILETYPE_FREEFORM, zlibSection(section)) }, 0x1000));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        const bool isWhole = cut == 0;
        CHECK((countItems(model, Types::VbootGbb) == 1) == isWhole);
    }
}

TEST_SUITE_END();
}
