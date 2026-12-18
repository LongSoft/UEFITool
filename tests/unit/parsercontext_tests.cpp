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

TEST_CASE("An image starts with nothing known of the one before it")
{
    TreeModel model;
    ParserContext context(&model);
    const UModelIndex item = model.addItem(0, Types::Image, Subtypes::UefiImage, "Image", UString(), UString(),
                                           UByteArray(), UByteArray("data"), UByteArray(), Fixed);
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

// The block of a signature in decompressed data has no place in the image either
TEST_CASE("Only an item in the image has a signature block, and only one with bytes")
{
    TreeModel model;
    ParserContext context(&model);
    const UModelIndex image = model.addItem(0, Types::Image, Subtypes::UefiImage, "Image", UString(), UString(),
                                            UByteArray(), UByteArray("data"), UByteArray(), Fixed);
    const UModelIndex section = model.addItem(0, Types::Section, 0, "Section", UString(), UString(), UByteArray(),
                                              UByteArray("data"), UByteArray(), Fixed, image);
    const UModelIndex unpacked = model.addItem(0, Types::FspManifest, 0, "Manifest", UString(), UString(),
                                               UByteArray(), UByteArray("data"), UByteArray(), Fixed, section);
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
                                            UByteArray(), UByteArray(0x40, 'x'), UByteArray(), Fixed);
    const UModelIndex inside = model.addItem(0x10, Types::Padding, 0, "Firmware", UString(), UString(),
                                             UByteArray(), UByteArray(0x30, 'x'), UByteArray(), Fixed, image);
    const UModelIndex unpacked = model.addItem(0, Types::Padding, 0, "Firmware", UString(), UString(),
                                               UByteArray(), UByteArray(0x30, 'x'), UByteArray(), Fixed, inside);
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

TEST_CASE("A hash or signature of no bytes isn't recorded, except for that of an OBB, whose bytes aren't named")
{
    TreeModel model;
    ParserContext context(&model);
    const UString none;
    const UByteArray data(0x100, 'a');
    const UModelIndex image =
        model.addItem(0, Types::Image, 0, UString("image"), none, none, UByteArray(), data, UByteArray(), Fixed);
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

    context.addIntegrity(image, IntegrityMechanisms::BootGuardObb, TCG_HASH_ALGORITHM_ID_SHA256,
                         IntegrityResults::Valid, 1, 0, 0);
    CHECK(integrityOf(model, image).size() == 1);
    CHECK(ParserInvariants(&model).verify(data).empty());
}
}
