/* phoenix_cmdb_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the parser of the CMDB store of Phoenix firmware.
 */

#include <string>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffsparser.h"
#include "../../parserinvariants.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "phoenix_cmdb.h"

namespace {

TEST_SUITE_BEGIN("phoenix_cmdb");

static std::string cmdbStore(const UINT32 totalSize)
{
    std::string store(PHOENIX_CMDB_STORE_SIZE, '\x33');
    put(store, offsetof(PHOENIX_CMDB_HEADER, Signature), PHOENIX_CMDB_SIGNATURE, 4);
    put(store, offsetof(PHOENIX_CMDB_HEADER, HeaderSize), sizeof(PHOENIX_CMDB_HEADER), 4);
    put(store, offsetof(PHOENIX_CMDB_HEADER, TotalSize), totalSize, 4);
    return store;
}

TEST_CASE("The header of a store includes its chunks, and the strings are its body")
{
    const UINT32 sizes[] = { sizeof(PHOENIX_CMDB_HEADER), 0x30, PHOENIX_CMDB_STORE_SIZE };
    for (size_t i = 0; i < sizeof(sizes) / sizeof(sizes[0]); i++) {
        CAPTURE(i);
        const UByteArray image = toBytes(nvramVolume(cmdbStore(sizes[i])));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(parser.getMessages().empty());
        const UModelIndex index = firstItem(model, Types::CmdbStore);
        REQUIRE(index.isValid());
        CHECK(str(model.name(index)) == "Phoenix CMDB store");
        CHECK(model.offset(index) == 0x100);
        CHECK(model.headerSize(index) == sizes[i]);
        CHECK(model.bodySize(index) == PHOENIX_CMDB_STORE_SIZE - sizes[i]);
        CHECK(model.fixed(index));
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("A store whose header and chunks don't fit in it is no item, and has a message")
{
    const UINT32 sizes[] = { 0, sizeof(PHOENIX_CMDB_HEADER) - 1, PHOENIX_CMDB_STORE_SIZE + 1, 0xFFFFFFFF };
    for (size_t i = 0; i < sizeof(sizes) / sizeof(sizes[0]); i++) {
        CAPTURE(i);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(nvramVolume(cmdbStore(sizes[i])))) == U_SUCCESS);
        CHECK(countItems(model, Types::CmdbStore) == 0);
        const std::string text = "Phoenix CMDB store candidate at offset 100h has invalid TotalSize ";
        CHECK(messageCount(parser, text) == 1);
        CHECK(messageLevel(parser, text) == MessageLevels::Error);
    }
}

TEST_CASE("A store cut short by the end of its volume is no item")
{
    for (int i = 0; i < 2; i++) {
        CAPTURE(i);
        const bool isCut = i != 0;
        const std::string store = cmdbStore(0x30).substr(0, PHOENIX_CMDB_STORE_SIZE - isCut);
        std::string volume = nvramVolume(std::string());
        volume.replace(volume.size() - store.size(), store.size(), store);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(volume)) == U_SUCCESS);
        CHECK(countItems(model, Types::CmdbStore) == (int)!isCut);
        CHECK(parser.getMessages().empty());
    }
}

TEST_SUITE_END();

}
