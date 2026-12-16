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

#include "unit_tests.h"
#include "../../common/parsercontext.h"

namespace {

struct TestContext : public ParserContext {
    explicit TestContext(TreeModel* treeModel) : ParserContext(treeModel) { }
    USTATUS parseRawArea(const UModelIndex &, const UINT32, const UINT32) { return U_SUCCESS; }
    USTATUS findNextRawAreaItem(RawAreaSearch &, const UINT32, RawAreaItem &) { return U_ITEM_NOT_FOUND; }
    USTATUS parseSections(const UByteArray &, const UModelIndex &, const bool, const UINT32) { return U_SUCCESS; }
    USTATUS parseFile(const UByteArray &, const UINT32, const UModelIndex &) { return U_SUCCESS; }
    void parseExecutable(const UByteArray &, const UINT32, const UModelIndex &) { }
    USTATUS parseNvramStores(const UModelIndex &) { return U_SUCCESS; }
    USTATUS parseNvarStore(const UModelIndex &, const UINT32, const UINT32) { return U_SUCCESS; }
    void reportFirstPassProgress(const UModelIndex &) { }
    bool parseHpBootBlockSection(const UModelIndex &) { return false; }
    USTATUS parseFileBody(const UModelIndex &) { return U_SUCCESS; }
    void parseGaps(const UModelIndex &) { }
    void parseGaps(const UModelIndex &, const bool, const bool) { }
    void parseGap(const UModelIndex &, const UINT32, const UINT32) { }
    USTATUS parseImage(const UByteArray &, const UINT32, const UModelIndex &, UModelIndex &) { return U_SUCCESS; }
    USTATUS parseGenericImage(const UByteArray &, const UINT32, const UModelIndex &, UModelIndex &)
    {
        return U_SUCCESS;
    }
    void addPspDecompression(const UModelIndex &) { }
    void splitExecutableAtBiosInfo(const UModelIndex &) { }
};

TEST_CASE("All formats share one limit for the bytes they hash")
{
    TreeModel model;
    TestContext context(&model);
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
    TestContext context(&model);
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

}
