/* apple_sysf_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the parser of Apple's SysF and Diag stores.
 */

#include <string>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffsparser.h"
#include "../../messages.h"
#include "../../parsercontext.h"
#include "../../parserinvariants.h"
#include "../../third-party/zlib/zlib.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "../formats.h"
#include "apple_sysf.h"

namespace {

TEST_SUITE_BEGIN("apple_sysf");

#define TEST_STORE_SIZE 0x60

static std::string variable(const std::string & name, const std::string & data, const bool isInvalid = false)
{
    const UINT8 flag = isInvalid ? APPLE_SYSF_INVALID_FLAG : 0;
    std::string size(2, '\0');
    put(size, 0, data.size(), 2);
    return std::string(1, (char)(name.size() | flag)) + name + size + data;
}

static std::string lastVariable()
{
    return std::string(1, '\x03') + APPLE_SYSF_LAST_NAME;
}

static void updateChecksum(std::string & store)
{
    const size_t offset = store.size() - 4;
    put(store, offset, crc32(0, reinterpret_cast<const Bytef*>(store.data()), (uInt)offset), 4);
}

// A store with the variables given and zeros behind them
static std::string sysfStore(const std::string & variables, const UINT32 signature = APPLE_SYSF_STORE_SIGNATURE,
                             const size_t size = TEST_STORE_SIZE)
{
    std::string store(sizeof(APPLE_SYSF_STORE_HEADER), '\0');
    put(store, offsetof(APPLE_SYSF_STORE_HEADER, Signature), signature, 4);
    put(store, offsetof(APPLE_SYSF_STORE_HEADER, Unknown), 1, 1);
    put(store, offsetof(APPLE_SYSF_STORE_HEADER, Unknown1), 0x58, 4);
    put(store, offsetof(APPLE_SYSF_STORE_HEADER, Size), size, 2);
    store += variables;
    store.resize(size, '\0');
    updateChecksum(store);
    return store;
}

TEST_CASE("A store has its variables and the zeros behind them as items")
{
    for (int i = 0; i < 2; i++) {
        CAPTURE(i);
        const bool isDiag = i != 0;
        const UINT32 signature = isDiag ? APPLE_DIAG_STORE_SIGNATURE : APPLE_SYSF_STORE_SIGNATURE;
        const std::string name = isDiag ? "Apple Diag store" : "Apple SysF store";
        const std::string variables =
            variable("ssn", "ABC") + variable("old", "\x01\x02", true) + variable("none", "") + lastVariable();
        const std::string store = sysfStore(variables, signature);
        const UByteArray image = toBytes(nvramVolume(store));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(parser.getMessages().empty());
        const UModelIndex index = firstItem(model, Types::SysFStore);
        REQUIRE(index.isValid());
        CHECK(str(model.name(index)) == name);
        CHECK((model.header(index) + model.body(index) == toBytes(store)));
        CHECK(model.headerSize(index) == sizeof(APPLE_SYSF_STORE_HEADER));
        CHECK(str(model.info(index)).find("\nUnknown: 01h\nUnknown1: 00000058h\nCRC32: ") != std::string::npos);
        CHECK(str(model.info(index)).find("h, valid") != std::string::npos);

        struct ExpectedEntry {
            const char* name;
            UINT8 subtype;
            UINT32 headerSize;
            UINT32 bodySize;
        };
        const ExpectedEntry expected[] = {
            { "ssn", Subtypes::NormalSysFEntry, 6, 3 },
            { "Invalid", Subtypes::InvalidSysFEntry, 6, 2 },
            { "none", Subtypes::NormalSysFEntry, 7, 0 },
            { "EOF", Subtypes::NormalSysFEntry, 4, 0 },
        };
        REQUIRE(model.rowCount(index) == 5);
        for (int row = 0; row < 4; row++) {
            CAPTURE(row);
            const UModelIndex entry = model.index(row, 0, index);
            CHECK(model.type(entry) == Types::SysFEntry);
            CHECK(model.subtype(entry) == expected[row].subtype);
            CHECK(str(model.name(entry)) == expected[row].name);
            CHECK(model.headerSize(entry) == expected[row].headerSize);
            CHECK(model.bodySize(entry) == expected[row].bodySize);
        }
        CHECK(model.type(model.index(4, 0, index)) == Types::FreeSpace);
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("What follows the last variable is a padding if it has more than zeros, and the checksum doesn't count")
{
    std::string store = sysfStore(lastVariable());
    store[store.size() - 5] = 1;
    for (int i = 0; i < 2; i++) {
        CAPTURE(i);
        const bool isValid = i != 0;
        if (isValid)
            updateChecksum(store);
        const UByteArray image = toBytes(nvramVolume(store));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        const UModelIndex index = firstItem(model, Types::SysFStore);
        REQUIRE(model.rowCount(index) == 2);
        CHECK(model.type(model.index(1, 0, index)) == Types::Padding);
        CHECK((str(model.info(index)).find("h, invalid, should be ") == std::string::npos) == isValid);
        const std::string text = "Apple SysF store checksum is invalid";
        CHECK(countMessages(parser, text, index) == (size_t)!isValid);
        if (!isValid)
            CHECK(messageLevel(parser, text) == MessageLevels::Error);
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("A store without a last variable ends where its variables fill it")
{
    const std::string variables = variable("a", "12") + variable("b", std::string(0x10, 'x'));
    const size_t size = sizeof(APPLE_SYSF_STORE_HEADER) + variables.size() + 4;
    const UByteArray image = toBytes(nvramVolume(sysfStore(variables, APPLE_SYSF_STORE_SIGNATURE, size)));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(parser.getMessages().empty());
    const UModelIndex index = firstItem(model, Types::SysFStore);
    REQUIRE(model.rowCount(index) == 3);
    CHECK(model.type(model.index(2, 0, index)) == Types::FreeSpace);
    CHECK(model.bodySize(model.index(2, 0, index)) == 4);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("A damaged store is no item, and its message says why")
{
    struct DamagedStore {
        std::string data;
        const char* reason;
    };
    const std::string first = variable("a", "12");
    const size_t fullSize = sizeof(APPLE_SYSF_STORE_HEADER) + first.size() + 4;
    std::string longStore = sysfStore(lastVariable());
    put(longStore, offsetof(APPLE_SYSF_STORE_HEADER, Size), 0x1F01, 2);
    const DamagedStore cases[] = {
        { sysfStore("", APPLE_SYSF_STORE_SIGNATURE, sizeof(APPLE_SYSF_STORE_HEADER) + 4),
          "its size Fh is too small" },
        { longStore, "its size 1F01h is larger than the rest of the volume" },
        // The zeros behind the variables are read as variables without a name, 3 bytes each
        { sysfStore(first, APPLE_SYSF_STORE_SIGNATURE, fullSize + 1), "its variable at 11h doesn't fit in it" },
        { sysfStore(first, APPLE_SYSF_STORE_SIGNATURE, fullSize + 2), "its variable at 11h doesn't fit in it" },
        { sysfStore(first, APPLE_SYSF_STORE_SIGNATURE, fullSize - 1), "its variable at Bh doesn't fit in it" },
        { sysfStore("\x7F", APPLE_SYSF_STORE_SIGNATURE), "its variable at Bh doesn't fit in it" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const UByteArray image = toBytes(nvramVolume(cases[i].data));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(countItems(model, Types::SysFStore) == 0);
        const std::string text =
            std::string("Apple SysF store candidate at offset 100h can't be parsed: ") + cases[i].reason;
        CHECK(messageCount(parser, text) == 1);
        CHECK(messageLevel(parser, text) == MessageLevels::Error);
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("Headers of Apple's stores in each other's data are read only so often")
{
    const UByteArray data = toBytes(sysfStore(lastVariable()));
    TreeModel model;
    ParserContext context(&model);
    RawAreaSearch search(context, data);
    CHECK(appleSysfStoreSize(search, 0) == (UINT32)data.size());
    CHECK(search.mayRead((UINT64)(MAX_SEARCHED_DATA_SIZES - 1) * data.size()));
    CHECK(appleSysfStoreSize(search, 0) == 0);
}

TEST_SUITE_END();

}
