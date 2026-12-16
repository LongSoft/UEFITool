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
    const std::vector<std::pair<UString, UModelIndex>> messages = finder.getMessages();
    for (size_t i = 0; i < messages.size(); i++)
        all += str(messages[i].first) + "\n";
    finder.clearMessages();
    return all;
}

TEST_CASE("The searches look into the unpacked data of an item without children")
{
    // The same text is in the header and in the unpacked data, the GUID only in the unpacked data
    const char guid[] = "\x44\x33\x22\x11\x66\x55\x88\x77\x99\xAA\xBB\xCC\xDD\xEE\xFF\x00";
    const UByteArray unpacked = ba("..needle") + UByteArray(guid, 16);
    TreeModel model;
    const UModelIndex root =
        model.addItem(0, Types::Image, 0, UString("image"), UString(), UString(), UByteArray(),
                      ba("needle") + ba("packed"), UByteArray(), Fixed, UModelIndex());
    const UModelIndex module = model.addItem(0, Types::CpdPartition, 0, UString("module"), UString(), UString(),
                                             ba("needle"), ba("packed"), UByteArray(), Fixed, root);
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
                  UByteArray(), Fixed, module);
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

}
