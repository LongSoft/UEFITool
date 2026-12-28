/* ffsfinder_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 What the searches of the GUI find in hand-built trees. The finder needs Qt, so only the Qt builds have it.
 */

#include "unit_tests.h"
#include "../../UEFITool/ffsfinder.h"
#include "../../common/types.h"

namespace {

// The messages of a search, one per line
static std::string found(FfsFinder & finder)
{
    std::string all;
    const std::vector<FinderMessage> messages = finder.getMessages();
    for (size_t i = 0; i < messages.size(); i++)
        all += str(messages[i].text) + "\n";
    finder.clearMessages();
    return all;
}

TEST_CASE("The searches look into the unpacked data of an item without children")
{
    // The same text is in the header and in the unpacked data, the GUID only in the unpacked data
    const char guid[] = "\x44\x33\x22\x11\x66\x55\x88\x77\x99\xAA\xBB\xCC\xDD\xEE\xFF\x00";
    const UByteArray unpacked = ba("..needle") + UByteArray(guid, 16);
    TreeModel model;
    const UModelIndex root = model.addItem(0, Types::Image, 0, UString("image"), UString(), UString(),
                                           UByteArray(), ba("needle") + ba("packed"), UByteArray(), UModelIndex());
    const UModelIndex module = model.addItem(0, Types::CpdPartition, 0, UString("module"), UString(), UString(),
                                             ba("needle"), ba("packed"), UByteArray(), root);
    model.setUncompressedData(module, unpacked);
    model.setCompressed(module, true);

    FfsFinder finder(&model);
    const std::string inHeader = "ASCII text \"needle\" found in module at header-offset 00h\n";
    const std::string inUnpacked = "ASCII text \"needle\" found in module at uncompressed-offset 02h\n";
    CHECK(finder.findTextPattern(UString("needle"), SEARCH_MODE_HEADER, false, Qt::CaseSensitive) == U_SUCCESS);
    CHECK(found(finder) == inHeader);
    CHECK(finder.findTextPattern(UString("needle"), SEARCH_MODE_BODY, false, Qt::CaseSensitive) == U_SUCCESS);
    CHECK(found(finder) == inUnpacked);
    CHECK(finder.findTextPattern(UString("needle"), SEARCH_MODE_ALL, false, Qt::CaseSensitive) == U_SUCCESS);
    CHECK(found(finder) == inHeader + inUnpacked);

    CHECK(finder.findHexPattern(ba("2e6e6565"), SEARCH_MODE_BODY) == U_SUCCESS);
    CHECK(found(finder)
          == "Hex pattern \"2e6e6565\" found as \"2E6E6565\" in module at uncompressed-offset 01h\n");
    CHECK(finder.findHexPattern(ba("2e6e6565"), SEARCH_MODE_HEADER) == U_ITEM_NOT_FOUND);
    finder.clearMessages();
    CHECK(finder.findGuidPattern(ba("11223344-5566-7788-99aa-bbccddeeff00"), SEARCH_MODE_ALL) == U_SUCCESS);
    CHECK(found(finder)
          == "GUID pattern \"11223344-5566-7788-99aa-bbccddeeff00\" found as "
             "\"443322116655887799AABBCCDDEEFF00\" in module at uncompressed-offset 08h\n");

    // With children, what was unpacked is found in them only
    model.addItem(0, Types::Padding, 0, UString("child"), UString(), UString(), UByteArray(), unpacked,
                  UByteArray(), module);
    CHECK(finder.findTextPattern(UString("needle"), SEARCH_MODE_BODY, false, Qt::CaseSensitive) == U_SUCCESS);
    CHECK(found(finder) == "ASCII text \"needle\" found in child at body-offset 02h\n");
    // ...and the packed data isn't searched, not even for what crosses into it from the header
    CHECK(finder.findHexPattern(ba("6c657061636b"), SEARCH_MODE_ALL) == U_ITEM_NOT_FOUND);
    finder.clearMessages();
    model.setUncompressedData(module, UByteArray());
    CHECK(finder.findHexPattern(ba("6c657061636b"), SEARCH_MODE_ALL) == U_SUCCESS);
    CHECK(found(finder)
          == "Hex pattern \"6c657061636b\" found as \"6C657061636B\" in module at header-offset 04h\n");
}

TEST_CASE("A Unicode text search takes the low byte of a character first, as images have it")
{
    // "Setup" in UCS-2 as an image has it, behind a byte that is not zero, then with the high bytes first
    const UByteArray inImage("\001S\0e\0t\0u\0p\0\0\0", 13);
    const UByteArray highFirst("\0S\0e\0t\0u\0p!", 11);
    TreeModel model;
    const UModelIndex root = model.addItem(0, Types::Image, 0, UString("image"), UString(), UString(),
                                           UByteArray(), inImage + highFirst, UByteArray(), UModelIndex());
    model.addItem(0, Types::Padding, 0, UString("low first"), UString(), UString(), UByteArray(), inImage,
                  UByteArray(), root);
    model.addItem(13, Types::Padding, 0, UString("high first"), UString(), UString(), UByteArray(), highFirst,
                  UByteArray(), root);

    FfsFinder finder(&model);
    CHECK(finder.findTextPattern(UString("Setup"), SEARCH_MODE_BODY, true, Qt::CaseSensitive) == U_SUCCESS);
    CHECK(found(finder) == "Unicode text \"Setup\" found in low first at body-offset 01h\n");
    CHECK(finder.findTextPattern(UString("SETUP"), SEARCH_MODE_ALL, true, Qt::CaseInsensitive) == U_SUCCESS);
    CHECK(found(finder) == "Unicode text \"SETUP\" found in low first at header-offset 01h\n");
    CHECK(finder.findTextPattern(UString("SETUP"), SEARCH_MODE_BODY, true, Qt::CaseSensitive) == U_ITEM_NOT_FOUND);
    finder.clearMessages();

    // A character whose high byte is not zero
    const UByteArray greek("\xA9\x03\x00\x00", 4);
    model.addItem(24, Types::Padding, 0, UString("omega"), UString(), UString(), UByteArray(), greek, UByteArray(),
                  root);
    const UString omega = UString(QChar(0x03A9));
    CHECK(finder.findTextPattern(omega, SEARCH_MODE_BODY, true, Qt::CaseSensitive) == U_SUCCESS);
    CHECK(found(finder) == "Unicode text \"" + str(omega) + "\" found in omega at body-offset 00h\n");
}

// The offset and the size of the only message of a search
static std::pair<UINT32, UINT32> place(FfsFinder & finder)
{
    const std::vector<FinderMessage> messages = finder.getMessages();
    finder.clearMessages();
    REQUIRE(messages.size() == 1);
    return std::make_pair(messages[0].offset, messages[0].size);
}

TEST_CASE("A match tells its place in the whole data of its item")
{
    // A header of 8 bytes, and a body with a text, the same text in Unicode and a GUID
    const char guid[] = "\x44\x33\x22\x11\x66\x55\x88\x77\x99\xAA\xBB\xCC\xDD\xEE\xFF\x00";
    const UByteArray body = ba("...needle") + UByteArray("n\0e\0e\0d\0l\0e\0", 12) + UByteArray(guid, 16);
    TreeModel model;
    const UModelIndex root = model.addItem(0, Types::Image, 0, UString("image"), UString(), UString(),
                                           UByteArray(), ba("headHEAD") + body, UByteArray(), UModelIndex());
    const UModelIndex module = model.addItem(0, Types::CpdPartition, 0, UString("module"), UString(),
                                             UString("Info: told"), ba("headHEAD"), body, UByteArray(), root);
    model.setUncompressedData(module, ba(".....unpacked"));

    typedef std::pair<UINT32, UINT32> Place;
    FfsFinder finder(&model);
    finder.findTextPattern(UString("HEAD"), SEARCH_MODE_HEADER, false, Qt::CaseSensitive);
    CHECK(place(finder) == Place(4, 4));
    // The same whether the offset in the message counts from the body or from the header
    finder.findTextPattern(UString("needle"), SEARCH_MODE_BODY, false, Qt::CaseSensitive);
    CHECK(place(finder) == Place(8 + 3, 6));
    finder.findTextPattern(UString("needle"), SEARCH_MODE_ALL, false, Qt::CaseSensitive);
    CHECK(place(finder) == Place(8 + 3, 6));
    // A character takes two bytes in Unicode
    finder.findTextPattern(UString("needle"), SEARCH_MODE_BODY, true, Qt::CaseSensitive);
    CHECK(place(finder) == Place(8 + 9, 12));
    finder.findGuidPattern(ba("11223344-5566-7788-99aa-bbccddeeff00"), SEARCH_MODE_BODY);
    CHECK(place(finder) == Place(8 + 21, 16));
    // Two digits are a byte, and half a byte is in a whole one
    finder.findHexPattern(ba("2e6e6565"), SEARCH_MODE_BODY);
    CHECK(place(finder) == Place(8 + 2, 4));
    finder.findHexPattern(ba("2e6e6"), SEARCH_MODE_BODY);
    CHECK(place(finder) == Place(8 + 2, 3));

    // What is in the info text or in the unpacked data, or nowhere, has no place in the data of the item
    finder.findTextPattern(UString("told"), SEARCH_MODE_INFO, false, Qt::CaseSensitive);
    CHECK(place(finder) == Place(0, 0));
    finder.findTextPattern(UString("unpacked"), SEARCH_MODE_BODY, false, Qt::CaseSensitive);
    CHECK(place(finder) == Place(0, 0));
    finder.findTextPattern(UString("missing"), SEARCH_MODE_ALL, false, Qt::CaseSensitive);
    CHECK(place(finder) == Place(0, 0));
}

TEST_CASE("Hex digits are found over the border of two items, and only there")
{
    // Two children with two bytes between them that are in neither, and four behind the last one
    const UByteArray body = ba("AAAone") + ba("..") + ba("BBBtwo") + ba("tail");
    TreeModel model;
    const UModelIndex root = model.addItem(0, Types::Image, 0, UString("image"), UString(), UString(), ba("HEAD"),
                                           body, UByteArray(), UModelIndex());
    model.addItem(4, Types::Padding, 0, UString("one"), UString(), UString(), ba("AAA"), ba("one"), UByteArray(),
                  root);
    model.addItem(12, Types::Padding, 0, UString("two"), UString(), UString(), ba("BBB"), ba("two"), UByteArray(),
                  root);
    typedef std::pair<UINT32, UINT32> Place;
    FfsFinder finder(&model);
    struct Case {
        const char* text;
        UINT32 offset; // In the whole data of the item
    };
    const Case cases[] = { { "ne..BB", 8 }, { "..", 10 },    { "o..B", 0 }, { "e.", 9 },
                           { ".B", 11 },    { "otail", 17 }, { "ail", 19 } };
    for (const Case & test : cases) {
        CAPTURE(test.text);
        const UByteArray digits = ba(test.text).toHex();
        const bool isThere = test.offset != 0;
        const UINT8 modes[] = { SEARCH_MODE_ALL, SEARCH_MODE_BODY };
        for (const UINT8 mode : modes) {
            CHECK((finder.findHexPattern(digits, mode) == U_SUCCESS) == isThere);
            if (isThere)
                CHECK(place(finder) == Place(test.offset, (UINT32)strlen(test.text)));
            finder.clearMessages();
        }
        CHECK(finder.findHexPattern(digits, SEARCH_MODE_HEADER) == U_ITEM_NOT_FOUND);
        finder.clearMessages();
    }
    // What a child holds as a whole is found in it, once
    CHECK(finder.findHexPattern(ba("two").toHex(), SEARCH_MODE_ALL) == U_SUCCESS);
    CHECK(found(finder) == "Hex pattern \"74776f\" found as \"74776F\" in two at header-offset 03h\n");
}

TEST_CASE("Hex digits are found over the border of two items that were packed")
{
    TreeModel model;
    const UModelIndex root = model.addItem(0, Types::Section, 0, UString("packed"), UString(), UString(),
                                           ba("HEAD"), ba("????"), UByteArray(), UModelIndex());
    model.setUncompressedData(root, ba("oneBBBtwo"));
    model.addItem(4, Types::Section, 0, UString("one"), UString(), UString(), UByteArray(), ba("one"),
                  UByteArray(), root);
    model.addItem(7, Types::Section, 0, UString("two"), UString(), UString(), ba("BBB"), ba("two"), UByteArray(),
                  root);
    FfsFinder finder(&model);
    CHECK(finder.findHexPattern(ba("eB").toHex(), SEARCH_MODE_BODY) == U_SUCCESS);
    CHECK(found(finder) == "Hex pattern \"6542\" found as \"6542\" in packed at uncompressed-offset 02h\n");
}

TEST_CASE("A text search finds names and information, whichever way the text would be in the data")
{
    TreeModel model;
    const UModelIndex root = model.addItem(0, Types::Image, 0, UString("image"), UString(), UString(),
                                           UByteArray(), ba("......"), UByteArray(), UModelIndex());
    model.addItem(0, Types::File, 0, UString("PciBus"), UString(), UString("Size: 6h (6)\nState: F8h"),
                  UByteArray(), ba("......"), UByteArray(), root);
    FfsFinder finder(&model);
    const std::string inName = "Text \"pcibus\" found in the name of PciBus\n";
    const std::string inInfo = "Text \"State: f8\" found in the information of PciBus\n";
    const UINT8 modes[] = { SEARCH_MODE_ALL, SEARCH_MODE_INFO, SEARCH_MODE_HEADER, SEARCH_MODE_BODY };
    for (size_t i = 0; i < 2 * sizeof(modes) / sizeof(modes[0]); i++) {
        CAPTURE(i);
        const UINT8 mode = modes[i / 2];
        const bool unicode = i % 2 != 0;
        const bool isShown = mode == SEARCH_MODE_ALL || mode == SEARCH_MODE_INFO;
        const USTATUS expected = isShown ? U_SUCCESS : U_ITEM_NOT_FOUND;
        CHECK(finder.findTextPattern(UString("pcibus"), mode, unicode, Qt::CaseInsensitive) == expected);
        CHECK((found(finder) == inName) == isShown);
        CHECK(finder.findTextPattern(UString("State: f8"), mode, unicode, Qt::CaseInsensitive) == expected);
        CHECK((found(finder) == inInfo) == isShown);
        CHECK(finder.findTextPattern(UString("pcibus"), mode, unicode, Qt::CaseSensitive) == U_ITEM_NOT_FOUND);
        finder.clearMessages();
    }
}
}
