/* parsercontext_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 What the parsers of all formats share.
 */

#include "image_helpers.h"
#include "unit_tests.h"
#include "../../common/parsercontext.h"
#include "../../common/parserinvariants.h"
#include "../../common/records.h"
#include "../../common/formats/uefi/uefi_file.h"
#include "../../common/formats/uefi/uefi_section.h"

namespace {

TEST_CASE("All formats share one limit for the bytes they hash")
{
    TreeModel model;
    ParserContext context(&model);
    CHECK_FALSE(context.takeHashingBudget(1));

    const UINT32 imageSize = 0x100;
    const UINT64 limit = (UINT64)imageSize * MAX_HASHED_IMAGE_SIZES;
    context.reset(UByteArray(imageSize, '\xFF'));
    CHECK(context.takeHashingBudget(limit - 1));
    // What doesn't fit takes nothing, so a smaller piece still can
    CHECK_FALSE(context.takeHashingBudget(2));
    CHECK(context.takeHashingBudget(1));
    CHECK_FALSE(context.takeHashingBudget(1));

    // Each image has a limit of its own
    context.reset(UByteArray(imageSize, '\xFF'));
    CHECK(context.takeHashingBudget(limit));
}

TEST_CASE("Packed data is kept up to a limit, and nothing is unpacked once it is reached")
{
    TreeModel model;
    ParserContext context(&model);
    const UModelIndex item = model.addItem(0, Types::Image, Subtypes::UefiImage, "Image", UString(), UString(),
                                           UByteArray(), UByteArray("data"), UByteArray());
    context.reset(UByteArray(0x100, '\xFF'));
    CHECK(context.mayUnpack(item, MIN_UNPACKING_BUDGET - 1));
    CHECK(context.getMessages().empty());
    CHECK_FALSE(context.mayUnpack(item, 2));
    CHECK(context.unpackingStopped);
    CHECK_FALSE(context.mayUnpack(item, 1));
    CHECK(context.getMessages().size() == 1);

    // Each image has a limit of its own, which hashing doesn't take from
    context.reset(UByteArray(0x100, '\xFF'));
    CHECK_FALSE(context.unpackingStopped);
    CHECK(context.takeHashingBudget(0x100 * MAX_HASHED_IMAGE_SIZES));
    CHECK(context.mayUnpack(item, MIN_UNPACKING_BUDGET));
}

TEST_CASE("A section stays packed when the image would unpack to too much")
{
    const std::string plain = ffsSection(EFI_SECTION_RAW, std::string(0x200, 'r'));
    const std::string file = ffsFile(0x51, EFI_FV_FILETYPE_FREEFORM, lzmaSectionOf(plain));
    for (UINT64 budget = plain.size() - 1; budget <= plain.size(); budget++) {
        CAPTURE(budget);
        TreeModel model;
        ParserContext context(&model);
        const UByteArray header = toBytes(file).left(sizeof(EFI_FFS_FILE_HEADER));
        const UByteArray body = toBytes(file).mid(sizeof(EFI_FFS_FILE_HEADER));
        context.reset(body);
        const UModelIndex item = model.addItem(0, Types::File, EFI_FV_FILETYPE_FREEFORM, "File", UString(),
                                               UString(), header, body, UByteArray());
        context.unpackingBudget = budget;
        REQUIRE(parseSections(context, body, item, false) == U_SUCCESS);
        const UModelIndex section = model.index(0, 0, item);
        REQUIRE(section.isValid());
        const bool fits = budget == plain.size();
        CHECK(model.compressed(section) == fits);
        CHECK(context.unpackingStopped == !fits);
        CHECK((model.rowCount(section) > 0) == fits);
        CHECK(context.getMessages().empty() == fits);
    }
}

TEST_CASE("The signatures and the hash files of an image are verified up to a limit")
{
    TreeModel model;
    ParserContext context(&model);
    for (int round = 0; round < 2; round++) {
        CAPTURE(round);
        context.reset(UByteArray(0x100, '\xFF'));
        for (int i = 0; i < MAX_VERIFIED_SIGNATURES; i++)
            REQUIRE(context.mayVerifySignature());
        CHECK_FALSE(context.mayVerifySignature());
        for (int i = 0; i < MAX_VERIFIED_HASH_FILES; i++)
            REQUIRE(context.mayVerifyHashFile());
        CHECK_FALSE(context.mayVerifyHashFile());
    }
}

TEST_CASE("An image starts with nothing known of the one before it")
{
    TreeModel model;
    ParserContext context(&model);
    const UModelIndex item = model.addItem(0, Types::Image, Subtypes::UefiImage, "Image", UString(), UString(),
                                           UByteArray(), UByteArray("data"), UByteArray());
    context.reset(UByteArray(0x100, '\xFF'));
    context.imageState.lastVtf = item;
    context.imageState.addressDiff = 0xFFFFF000;
    context.imageState.amd.romSize = 0x2000000;
    context.verifyLater(ItemLists::ControllerFirmware, item);
    CHECK(context.itemsToVerify[ItemLists::ControllerFirmware].size() == 1);
    CHECK(context.itemsToVerify[ItemLists::IntelPfrBlocks].empty());

    context.reset(UByteArray(0x100, '\xFF'));
    CHECK_FALSE(context.imageState.lastVtf.isValid());
    CHECK(context.imageState.addressDiff == 0x100000000ULL);
    CHECK(context.imageState.amd.romSize == AMD_DEFAULT_ROM_SIZE);
    CHECK(context.itemsToVerify[ItemLists::ControllerFirmware].empty());
}

TEST_CASE("An item without room for more records is pinned, and one message says so")
{
    TreeModel model;
    ParserContext context(&model);
    const UModelIndex image = model.addItem(0, Types::Image, Subtypes::UefiImage, "Image", UString(), UString(),
                                            UByteArray(), UByteArray("data"), UByteArray());
    const UModelIndex item = model.addItem(0, Types::Padding, Subtypes::DataPadding, "Padding", UString(),
                                           UString(), UByteArray(), UByteArray("data"), UByteArray(), image);
    for (UINT32 i = 0; i < MAX_ITEM_RECORDS + 10; i++) {
        const bool fits = i < MAX_ITEM_RECORDS - 1;
        CHECK(context.addReference(item, i, 1, 0, ReferenceEncodings::PhysicalAddress) == fits);
    }
    CHECK(model.recordCount(item) == MAX_ITEM_RECORDS);
    PIN_RECORD pinRecord = { };
    REQUIRE(ByteReader(model.records(item).back().data).read(0, pinRecord));
    CHECK(model.records(item).back().kind == RecordKinds::Pin);
    CHECK(pinRecord.reason == PinReasons::NotUnderstood);
    CHECK(pinRecord.detail == NotUnderstoodCauses::RecordsDropped);
    REQUIRE(context.getMessages().size() == 1);
    CHECK(str(context.getMessages()[0].text).find("Too many records for one item") == 0);
}

// The block of a signature in decompressed data has no place in the image either
TEST_CASE("Only an item in the image has a signature block, and only one with bytes")
{
    TreeModel model;
    ParserContext context(&model);
    const UModelIndex image = model.addItem(0, Types::Image, Subtypes::UefiImage, "Image", UString(), UString(),
                                            UByteArray(), UByteArray("data"), UByteArray());
    const UModelIndex section = model.addItem(0, Types::Section, 0, "Section", UString(), UString(), UByteArray(),
                                              UByteArray("data"), UByteArray(), image);
    const UModelIndex unpacked = model.addItem(0, Types::FspManifest, 0, "Manifest", UString(), UString(),
                                               UByteArray(), UByteArray("data"), UByteArray(), section);
    model.setCompressed(section, true);
    model.setCompressed(unpacked, true);
    context.addSignatureBlock(unpacked, 1, 3);
    CHECK(model.records(unpacked, RecordKinds::SignatureBlock).empty());
    context.addSignatureBlock(image, 3, 3);
    context.addSignatureBlock(image, 3, 2);
    CHECK(model.records(image, RecordKinds::SignatureBlock).empty());
    context.addSignatureBlock(image, 1, 3);
    CHECK(model.records(image, RecordKinds::SignatureBlock).size() == 1);
}

// A message for each would only repeat that the item lies in decompressed data
TEST_CASE("A hash an item has of itself is recorded in the image, and passed over in decompressed data")
{
    TreeModel model;
    ParserContext context(&model);
    const UModelIndex image = model.addItem(0, Types::Image, Subtypes::UefiImage, "Image", UString(), UString(),
                                            UByteArray(), UByteArray(0x40, 'x'), UByteArray());
    const UModelIndex inside = model.addItem(0x10, Types::Padding, 0, "Firmware", UString(), UString(),
                                             UByteArray(), UByteArray(0x30, 'x'), UByteArray(), image);
    const UModelIndex unpacked = model.addItem(0, Types::Padding, 0, "Firmware", UString(), UString(),
                                               UByteArray(), UByteArray(0x30, 'x'), UByteArray(), inside);
    model.setCompressed(inside, true);
    model.setCompressed(unpacked, true);
    const ItemProtection protection = { IntegrityMechanisms::ControllerHash,
                                        TCG_HASH_ALGORITHM_ID_SHA256,
                                        IntegrityResults::Valid,
                                        { 0, 0x10 },
                                        { 0x10, 0x20 } };
    context.addOwnProtection(unpacked, protection);
    CHECK(integrityOf(model, unpacked).empty());
    CHECK(model.records(unpacked, RecordKinds::SignatureBlock).empty());
    CHECK(context.getMessages().empty());

    context.addOwnProtection(inside, protection);
    CHECK(ownProtections(model, inside) == "SHA-256 hash valid 0h+10h own 10h+20h\n");
    CHECK(integrityOf(model, inside)[0].offset == 0x10);
}

TEST_CASE("A hash or signature of no bytes isn't recorded, unless nothing tells which bytes it covers")
{
    TreeModel model;
    ParserContext context(&model);
    const UString none;
    const UByteArray data(0x100, 'a');
    const UModelIndex image =
        model.addItem(0, Types::Image, 0, UString("image"), none, none, UByteArray(), data, UByteArray());
    const ItemProtection protection = { IntegrityMechanisms::ControllerSignature,
                                        TCG_HASH_ALGORITHM_ID_SHA256,
                                        IntegrityResults::Valid,
                                        { 0x10, 0 },
                                        { 0x10, 0x20 } };
    context.addOwnProtection(image, protection);
    context.addIntegrity(image, IntegrityMechanisms::CbfsFileHash, TCG_HASH_ALGORITHM_ID_SHA256,
                         IntegrityResults::Valid, 1, 0x20, 0);
    CHECK(integrityOf(model, image).empty());
    CHECK(model.records(image, RecordKinds::SignatureBlock).empty());
    CHECK(ParserInvariants(&model).verify(data).empty());

    context.addUnplacedHash(image, IntegrityMechanisms::BootGuardObb, TCG_HASH_ALGORITHM_ID_SHA256,
                            IntegrityResults::NotVerified);
    CHECK(hasUnplacedHash(model, image, IntegrityMechanisms::BootGuardObb));
    CHECK(ParserInvariants(&model).verify(data).empty());
}
}
