/* formats_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The table of the formats the raw area search finds.
 */

#include "unit_tests.h"
#include "image_helpers.h"
#include "../../common/formats/formats.h"
#include "../../common/messagenumbers.h"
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

// Formats that state their size in the byte behind their value, or are told by nothing but a byte of EEh
UINT32 statedSize(RawAreaSearch & search, const UINT32 offset)
{
    UINT8 size = 0;
    (void)search.reader.read((UINT64)offset + sizeof(UINT32), size);
    if (size == 0 && !search.placeOnly)
        search.context.msgWarning(RawAreaMessages::ItemCutShort, UString("No size"), search.index);
    return size;
}

UINT32 fixedSize(RawAreaSearch & search, const UINT32 offset)
{
    UINT8 first = 0;
    return search.reader.read(offset, first) && first == 0xEE ? 2 : 0;
}

USTATUS parseNothing(ParserContext &, const UByteArray &, const UINT32, const UModelIndex &)
{
    return U_SUCCESS;
}

enum { First, Masked, Inner, Unmarked, FormatCount };
const RawAreaFormat testFormats[FormatCount] = {
    { 0x44434241, 0xFFFFFFFF, 0, 1, 0, statedSize, parseNothing },
    { 0x00005000, 0x0000F0F0, 0, 3, 0, statedSize, parseNothing },
    { 0x4856465F, 0xFFFFFFFF, 0x28, 4, 0, fixedSize, parseNothing },
    { 0, 0, 0, 5, 0, fixedSize, parseNothing },
};

TEST_CASE("A format of the raw area search is found by its value")
{
    TreeModel model;
    TestContext context(&model);
    const RawAreaFormats formats(testFormats, FormatCount);

    std::string inner(0x30, '\0');
    inner[0] = '\xEE';
    inner.replace(0x28, 4, "_FVH");
    const struct {
        std::string data;
        UINT32 start;
        UINT32 offset;
        int format; // Or none
        UINT32 itemOffset;
        UINT32 size;
    } cases[] = {
        { std::string("ABCD\x07", 5), 0, 0, First, 0, 7 },
        { std::string("xABCD\x07", 6), 1, 1, First, 1, 7 },
        { std::string("xABCD\x07", 6), 0, 0, -1, 0, 0 },
        { std::string("ABCx\x07", 5), 0, 0, -1, 0, 0 },
        // Only the bits of the mask count
        { std::string("\x0A\x5B\xCC\xDD\x09", 5), 0, 0, Masked, 0, 9 },
        { std::string("\x1A\x5B\xCC\xDD\x09", 5), 0, 0, -1, 0, 0 },
        { std::string("\x0A\x6B\xCC\xDD\x09", 5), 0, 0, -1, 0, 0 },
        // The value of some formats stands behind their start, which the search must not have passed
        { inner, 0, 0x28, Inner, 0, 2 },
        { inner, 1, 0x28, -1, 0, 0 },
        // A format without a value is asked everywhere
        { std::string("\xEE\x01\x02\x03", 4), 0, 0, Unmarked, 0, 2 },
        // There is no value in the last bytes
        { std::string("ABC", 3), 0, 0, -1, 0, 0 },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const UByteArray data = toBytes(cases[i].data);
        RawAreaSearch search(context, data);
        RawAreaItem item;
        const bool found = formats.find(search, cases[i].start, cases[i].offset, item);
        REQUIRE(found == (cases[i].format >= 0));
        if (!found)
            continue;
        CHECK(item.format->itemType == testFormats[cases[i].format].itemType);
        CHECK(item.type == testFormats[cases[i].format].itemType);
        CHECK(item.offset == cases[i].itemOffset);
        CHECK(item.size == cases[i].size);
        CHECK(item.alternativeSize == cases[i].size);
    }
}

TEST_CASE("The first format that finds its data wins, and a search for a place adds no messages")
{
    TreeModel model;
    TestContext context(&model);
    const RawAreaFormat sameValue[] = {
        { 0x444342EE, 0xFFFFFFFF, 0, 1, 0, statedSize, parseNothing },
        { 0x444342EE, 0xFFFFFFFF, 0, 2, 0, fixedSize, parseNothing },
    };
    const RawAreaFormats formats(sameValue, sizeof(sameValue) / sizeof(sameValue[0]));
    const UByteArray both = toBytes(std::string("\xEE"
                                                "BCD\x07",
                                                5));
    const UByteArray onlySecond = toBytes(std::string("\xEE"
                                                      "BCD\0",
                                                      5));

    RawAreaItem item;
    RawAreaSearch search(context, both);
    REQUIRE(formats.find(search, 0, 0, item));
    CHECK(item.type == 1);
    CHECK(context.getMessages().empty());

    RawAreaSearch placeSearch(context, onlySecond);
    placeSearch.placeOnly = true;
    REQUIRE(formats.find(placeSearch, 0, 0, item));
    CHECK(item.type == 2);
    CHECK(context.getMessages().empty());

    RawAreaSearch itemSearch(context, onlySecond);
    REQUIRE(formats.find(itemSearch, 0, 0, item));
    CHECK(item.type == 2);
    CHECK(context.getMessages().size() == 1);
}

}
