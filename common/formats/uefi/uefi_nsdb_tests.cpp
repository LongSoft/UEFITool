/* uefi_nsdb_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the parser of NSDB stores.
 */

#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffsparser.h"
#include "../../parserinvariants.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "uefi_nsdb.h"

namespace {

TEST_SUITE_BEGIN("uefi_nsdb");

// A change an NSDB record makes to the default settings: an offset in the first record's store and a byte
static std::string nsdbChange(const UINT32 offset, const UINT8 value)
{
    std::string change(4, '\0');
    put(change, 0, offset, 3);
    put(change, 3, value, 1);
    return change;
}

TEST_CASE("An NSDB store shows its records, the variables of the first and the changes of the others")
{
    const std::string records = nsdbRecord(0, 0, nsdbSettings())
        + nsdbRecord(1, 0, std::string())
        + nsdbRecord(0x10280030, 1, nsdbChange(0x43, 0x7F));
    // The store fills a raw file, or lies behind other data
    const std::string before[] = { std::string(), std::string(0x20, 'x') };
    for (int i = 0; i < 2; i++) {
        CAPTURE(i);
        const UByteArray image = nsdbImage(before[i] + nsdbStore(records));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        const UModelIndex store = firstItem(model, Types::NsdbStore);
        REQUIRE(store.isValid());
        CHECK(str(model.name(store)) == "NSDB store");
        CHECK(model.headerSize(store) == 0x10);
        CHECK(str(model.info(store)).find("Records: 3") != std::string::npos);
        REQUIRE(model.rowCount(store) == 3);

        const UModelIndex settings = model.index(0, 0, store);
        CHECK(model.type(settings) == Types::NsdbEntry);
        CHECK(str(model.name(settings)) == "SKU 0h, default 0h");
        CHECK(model.headerSize(settings) == 0x18);
        REQUIRE(model.rowCount(settings) == 1);
        const UModelIndex variables = model.index(0, 0, settings);
        CHECK(model.type(variables) == Types::Vss2Store);
        REQUIRE(model.rowCount(variables) == 1);
        CHECK(str(model.text(model.index(0, 0, variables))) == "Ab");

        const UModelIndex same = model.index(1, 0, store);
        CHECK(str(model.name(same)) == "SKU 1h, default 0h");
        CHECK(str(model.info(same)).find("Changes: 0") != std::string::npos);
        const UModelIndex changed = model.index(2, 0, store);
        CHECK(str(model.name(changed)) == "SKU 10280030h, default 1h");
        CHECK(str(model.info(changed)).find("Changes: 1\n43h: 7Fh (Ab, offset 1h)") != std::string::npos);
        CHECK_FALSE(hasMessage(parser, "NSDB"));
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("An NSDB store is shown outside of files, too")
{
    const UByteArray image =
        toBytes(nsdbStore(nsdbRecord(0, 0, nsdbSettings())) + ffsVolume(std::vector<std::string>()));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex store = firstItem(model, Types::NsdbStore);
    REQUIRE(store.isValid());
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("An NSDB store whose first record has no variables is none")
{
    const UByteArray image =
        nsdbImage(nsdbStore(nsdbRecord(0, 0, std::string()) + nsdbRecord(1, 0, std::string())));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(countItems(model, Types::NsdbStore) == 0);
}

TEST_CASE("An NSDB record with many changes shows the first ones")
{
    std::string changes;
    for (size_t i = 0; i < 10007; i++)
        changes += nsdbChange(0x43, (UINT8)i);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(nsdbImage(nsdbStore(nsdbRecord(0, 0, nsdbSettings()) + nsdbRecord(1, 0, changes))))
            == U_SUCCESS);
    const UModelIndex store = firstItem(model, Types::NsdbStore);
    REQUIRE(model.rowCount(store) == 2);
    const std::string info = str(model.info(model.index(1, 0, store)));
    CHECK(info.find("\nChanges: 10007\n43h: 00h") != std::string::npos);
    CHECK(info.substr(info.size() - 11) == "\nand 7 more");
}

TEST_CASE("The changes of an NSDB record repeat only the start of a long variable name")
{
    const std::string name(100, 'A');
    const UINT32 dataOffset = 0x1C + 0x20 + 2 * ((UINT32)name.size() + 1);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(nsdbImage(nsdbStore(nsdbRecord(0, 0, nsdbSettings(name))
                                             + nsdbRecord(1, 0, nsdbChange(dataOffset + 4, 0x7F)))))
            == U_SUCCESS);
    const UModelIndex store = firstItem(model, Types::NsdbStore);
    REQUIRE(model.rowCount(store) == 2);
    CHECK(str(model.info(model.index(1, 0, store))).find("7Fh\n  " + std::string(64, 'A') + "...\n  offset 4h")
          != std::string::npos);
}

TEST_CASE(
    "A change of an NSDB record is one line of up to 60 characters, and a longer one has its variable below it")
{
    // "8Eh: 7Fh (, offset 4h)" has 22 characters without the name
    for (size_t size = 38; size <= 39; size++) {
        CAPTURE(size);
        const std::string name(size, 'A');
        const UINT32 dataOffset = 0x1C + 0x20 + 2 * ((UINT32)size + 1);
        TreeModel model;
        FfsParser parser(&model);
        const std::string changes = nsdbChange(dataOffset + 4, 0x7F) + nsdbChange(0, 1);
        REQUIRE(
            parser.parse(nsdbImage(nsdbStore(nsdbRecord(0, 0, nsdbSettings(name)) + nsdbRecord(1, 0, changes))))
            == U_SUCCESS);
        const UModelIndex store = firstItem(model, Types::NsdbStore);
        REQUIRE(model.rowCount(store) == 2);
        const std::string info = str(model.info(model.index(1, 0, store)));
        CAPTURE(info);
        const std::string oneLine = "h: 7Fh (" + name + ", offset 4h)\n0h: 01h";
        const std::string threeLines = "h: 7Fh\n  " + name + "\n  offset 4h\n0h: 01h";
        const std::string & expected = size == 38 ? oneLine : threeLines;
        CHECK(info.find(expected) != std::string::npos);
    }
}

TEST_CASE("An NSDB record that doesn't fit ends the records, and the rest of the store is padding")
{
    std::string damaged = nsdbRecord(1, 0, nsdbChange(0x43, 0x7F));
    SUBCASE("Longer than the store")
    {
        put(damaged, 0, 0x1000, 4);
    }
    SUBCASE("Shorter than its header")
    {
        put(damaged, 0, 0x10, 4);
    }
    SUBCASE("Of an unknown header size")
    {
        put(damaged, 4, 0x24, 1);
    }
    SUBCASE("With a change cut short")
    {
        put(damaged, 0, 0x1B, 4);
    }
    const UByteArray image = nsdbImage(nsdbStore(nsdbRecord(0, 0, nsdbSettings()) + damaged));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex store = firstItem(model, Types::NsdbStore);
    REQUIRE(store.isValid());
    REQUIRE(model.rowCount(store) == 2);
    CHECK(model.type(model.index(1, 0, store)) == Types::Padding);
    CHECK(messageCount(parser, "NSDB record at") == 1);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_SUITE_END();

}
