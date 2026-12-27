/* lenovo_lenv_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the parser of Lenovo's LENV stores.
 */

#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffsparser.h"
#include "../../parserinvariants.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "lenovo_lenv.h"

namespace {

TEST_SUITE_BEGIN("lenovo_lenv");

// A record of a Lenovo LENV store before it is XORed: a GUID of the given byte, the data size, the attributes and
// the data
static std::string lenvRecord(const UINT8 guidByte, const std::string & data, const UINT32 attributes = 0)
{
    std::string record = std::string(16, (char)guidByte) + std::string(8, '\0') + data;
    put(record, 16, data.size(), 4);
    put(record, 20, attributes, 4);
    return record;
}

// A 1000h copy of a LENV store: its header, then the records and the zeros after them XORed with the key. The
// checksum is the 16-bit sum of the stored bytes after the header
static std::string lenvCopy(const UINT32 sequence, const UINT32 count, const UINT8 key,
                            const std::string & records)
{
    std::string copy(0x1000, '\0');
    copy.replace(0, 4, "LENV");
    put(copy, 4, sequence, 4);
    put(copy, 8, count, 4);
    copy[0xD] = (char)key;
    UINT16 sum = 0;
    for (size_t i = 0x10; i < copy.size(); i++) {
        const int plainByte = i - 0x10 < records.size() ? (UINT8)records[i - 0x10] : 0;
        copy[i] = (char)(plainByte ^ key);
        sum = (UINT16)(sum + (UINT8)copy[i]);
    }
    put(copy, 0xE, sum, 2);
    return copy;
}

// LENV store copies at the start of an image, then an empty volume
static UByteArray lenvImage(const std::string & copies)
{
    return toBytes(copies + ffsVolume(std::vector<std::string>()));
}

TEST_CASE("A LENV store copy shows its records, decoded with the key in its header")
{
    const std::string records = lenvRecord(0x11, "Model name") + lenvRecord(0x22, std::string("\x01\x00\xFF", 3));
    const UByteArray image =
        lenvImage(lenvCopy(0x21, 2, 0x5A, records) + lenvCopy(0x20, 1, 0x5A, lenvRecord(0x11, "Model name")));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(countItems(model, Types::LenvStore) == 2);
    const UModelIndex store = firstItem(model, Types::LenvStore);
    REQUIRE(store.isValid());
    CHECK(str(model.name(store)) == "LENV store");
    CHECK(model.header(store) == image.left(0x10));
    CHECK(model.body(store) == image.mid(0x10, 0xFF0));
    CHECK(model.compressed(store));
    CHECK(model.uncompressedData(store) == toBytes(records + std::string(0xFF0 - records.size(), '\0')));
    CHECK(model.packing(store) == COMPRESSION_ALGORITHM_XOR);
    const std::string info = str(model.info(store));
    CHECK(info.find("Sequence: 21h\nRecord count: 2\nReserved: 00h\nXOR key: 5Ah\nChecksum: ")
          != std::string::npos);
    CHECK(info.find("h, valid") != std::string::npos);

    REQUIRE(model.rowCount(store) == 3);
    const UModelIndex first = model.index(0, 0, store);
    CHECK(model.type(first) == Types::LenvEntry);
    CHECK(str(model.name(first)) == "11111111-1111-1111-1111-111111111111");
    CHECK(model.offset(first) == 0x10);
    CHECK(model.header(first).size() == 0x18);
    CHECK(model.body(first) == toBytes("Model name"));
    CHECK(str(model.info(first)).find("Data size: Ah (10)\nAttributes: 00000000h (none)\nText: Model name")
          != std::string::npos);
    const UModelIndex second = model.index(1, 0, store);
    CHECK(model.offset(second) == 0x10 + 0x18 + 10);
    CHECK(str(model.info(second)).find("Text:") == std::string::npos);
    const UModelIndex rest = model.index(2, 0, store);
    CHECK(model.type(rest) == Types::FreeSpace);
    CHECK(model.offset(rest) == 0x10 + records.size());
    CHECK_FALSE(hasMessage(parser, "LENV"));
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("An empty LENV store holds erased bytes and no checksum")
{
    const std::string copy = std::string("LENV") + std::string(12, '\0') + std::string(0xFF0, '\xFF');
    const UByteArray image = lenvImage(copy + copy);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(countItems(model, Types::LenvStore) == 2);
    const UModelIndex store = firstItem(model, Types::LenvStore);
    REQUIRE(store.isValid());
    CHECK_FALSE(model.compressed(store));
    CHECK(str(model.info(store)).find("Checksum: 0000h, the store is empty") != std::string::npos);
    REQUIRE(model.rowCount(store) == 1);
    CHECK(model.type(model.index(0, 0, store)) == Types::FreeSpace);
    CHECK_FALSE(hasMessage(parser, "LENV"));
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("A LENV store with a wrong checksum is still a store, and says so")
{
    std::string copy = lenvCopy(1, 1, 0x21, lenvRecord(0x11, "abc"));
    const UINT16 right = (UINT16)((UINT8)copy[0xE] | ((UINT8)copy[0xF] << 8));
    copy[0xE] ^= 1;
    const UByteArray image = lenvImage(copy);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex store = firstItem(model, Types::LenvStore);
    REQUIRE(store.isValid());
    CHECK(str(model.info(store)).find(str(usprintf(", invalid, should be %04Xh", right))) != std::string::npos);
    CHECK(hasMessage(parser, "LENV store checksum is invalid"));
    CHECK(model.rowCount(store) == 2);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("A LENV record that runs past the store ends the records, and the rest of the store is padding")
{
    std::string records = lenvRecord(0x11, "abc") + lenvRecord(0x22, "");
    put(records, 0x18 + 3 + 16, 0x1000, 4);
    const UByteArray image = lenvImage(lenvCopy(1, 2, 0x21, records));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex store = firstItem(model, Types::LenvStore);
    REQUIRE(store.isValid());
    REQUIRE(model.rowCount(store) == 2);
    CHECK(model.type(model.index(1, 0, store)) == Types::Padding);
    CHECK(model.offset(model.index(1, 0, store)) == 0x10 + 0x18 + 3);
    CHECK(hasMessage(parser, "LENV record at 2Bh doesn't fit in the store"));
    CHECK_FALSE(hasMessage(parser, "header counts"));
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("A locked LENV record doesn't end the records")
{
    const std::string records = lenvRecord(0x11, "abc") + lenvRecord(0x22, "de", 1) + lenvRecord(0x33, "f", 6);
    const UByteArray image = lenvImage(lenvCopy(1, 3, 0x21, records));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex store = firstItem(model, Types::LenvStore);
    REQUIRE(store.isValid());
    REQUIRE(model.rowCount(store) == 4);
    const char* const attributes[] = { "00000000h (none)", "00000001h (locked)", "00000006h (unknown 6h)" };
    for (int i = 0; i < 3; i++) {
        CAPTURE(i);
        const UModelIndex record = model.index(i, 0, store);
        CHECK(model.type(record) == Types::LenvEntry);
        CHECK(str(model.info(record)).find("\nAttributes: " + std::string(attributes[i]) + "\nText: ")
              != std::string::npos);
    }
    CHECK_FALSE(hasMessage(parser, "LENV"));
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("A LENV store whose header counts more records than it holds says so")
{
    const UByteArray image = lenvImage(lenvCopy(1, 3, 0x21, lenvRecord(0x11, "abc") + lenvRecord(0x22, "de")));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex store = firstItem(model, Types::LenvStore);
    REQUIRE(store.isValid());
    CHECK(model.rowCount(store) == 3);
    CHECK(hasMessage(parser, "LENV store holds 2 records, its header counts 3"));
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("A LENV store of the newer form has its number of records in the upper half of the field")
{
    const std::string records = lenvRecord(0x11, "abc") + lenvRecord(0x22, "de");
    const UINT32 newerForm = 2;
    const UINT32 counts[] = { 2, 3 };
    for (size_t i = 0; i < sizeof(counts) / sizeof(counts[0]); i++) {
        CAPTURE(i);
        const UByteArray image = lenvImage(lenvCopy(1, (counts[i] << 16) | newerForm, 0x21, records));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        const UModelIndex store = firstItem(model, Types::LenvStore);
        REQUIRE(store.isValid());
        const std::string shown = str(usprintf("\nRecord count: %u\nUnknown: 0002h\n", counts[i]));
        CHECK(str(model.info(store)).find(shown) != std::string::npos);
        CHECK(messageCount(parser, "LENV store holds 2 records, its header counts 3") == (int)i);
        CHECK(messageCount(parser, "header counts") == (int)i);
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("A LENV record with a known GUID has a name")
{
    // C20E5755-1169-4C56-A48A-9824AB43xxxx, where the last two bytes are the number of the record
    const std::string family("\x55\x57\x0E\xC2\x69\x11\x56\x4C\xA4\x8A\x98\x24\xAB\x43", 14);
    const std::string keyboard = family + std::string("\x00\x07", 2);
    const std::string unknown = family + std::string("\x00\x11", 2);
    const std::string recovery("\x46\x8F\x44\x64\x23\x6E\x88\x42\x93\x49\xFD\xD8\x87\xC4\x0D\xE1", 16);
    const std::string guids[] = { keyboard, unknown, recovery,
                                  std::string(14, '\x11') + std::string("\x00\x07", 2) };
    const char* const names[] = { "Keyboard ID", "", "OneKey Recovery data", "" };
    std::string records;
    for (size_t i = 0; i < 4; i++)
        records += lenvRecord(0, "\x01").replace(0, 16, guids[i]);
    const UByteArray image = lenvImage(lenvCopy(1, 4, 0x21, records));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex store = firstItem(model, Types::LenvStore);
    REQUIRE(store.isValid());
    REQUIRE(model.rowCount(store) == 5);
    for (int i = 0; i < 4; i++) {
        CAPTURE(i);
        const UModelIndex record = model.index(i, 0, store);
        const std::string name = names[i];
        CHECK(str(model.text(record)) == name);
        CHECK((str(model.info(record)).find("\nName: " + name + "\nData size: ") != std::string::npos)
              == !name.empty());
    }
    CHECK(str(model.name(model.index(0, 0, store))) == "C20E5755-1169-4C56-A48A-9824AB430007");
}

static std::vector<UModelIndex> storesIn(const TreeModel & model)
{
    std::vector<UModelIndex> stores = childrenOf(model, model.parent(firstItem(model, Types::LenvStore)));
    for (size_t i = stores.size(); i > 0; i--) {
        if (model.type(stores[i - 1]) != Types::LenvStore)
            stores.erase(stores.begin() + (std::ptrdiff_t)(i - 1));
    }
    return stores;
}

// A copy with a wrong checksum
static std::string damaged(std::string copy)
{
    copy[0xE] = (char)(copy[0xE] ^ 1);
    return copy;
}

TEST_CASE("The current one of two LENV store copies is the last one written with a right checksum")
{
    const std::string records = lenvRecord(0x11, "abc");
    const std::string older = lenvCopy(7, 1, 0x21, records);
    const std::string newer = lenvCopy(8, 1, 0x21, records);
    const std::string unwritten = "LENV" + std::string(12, '\0') + std::string(0xFF0, '\xFF');
    const char* const yes = "\nCurrent copy: Yes";
    const char* const no = "\nCurrent copy: No";
    const struct {
        std::string first;
        std::string second;
        const char* lines[2];
    } cases[] = {
        { older, newer, { no, yes } },          { newer, older, { yes, no } },
        { newer, newer, { no, yes } },          { older, damaged(newer), { yes, no } },
        { damaged(older), newer, { no, yes } }, { damaged(newer), older, { no, yes } },
        { newer, unwritten, { yes, no } },      { unwritten, older, { no, yes } },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const UByteArray image = lenvImage(cases[i].first + cases[i].second);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        const std::vector<UModelIndex> stores = storesIn(model);
        REQUIRE(stores.size() == 2);
        for (size_t copy = 0; copy < 2; copy++) {
            CAPTURE(copy);
            CHECK(str(model.info(stores[copy])).find(cases[i].lines[copy]) != std::string::npos);
        }
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("Nothing says which LENV store copy is current when none of two is right, or there is one")
{
    const std::string copy = lenvCopy(7, 1, 0x21, lenvRecord(0x11, "abc"));
    const std::string unwritten = "LENV" + std::string(12, '\0') + std::string(0xFF0, '\xFF');
    const std::string twoApart = copy + std::string(0x1000, '\xFF') + copy;
    const std::string images[] = { copy, damaged(copy) + damaged(copy), unwritten + unwritten, twoApart };
    for (size_t i = 0; i < sizeof(images) / sizeof(images[0]); i++) {
        CAPTURE(i);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(lenvImage(images[i])) == U_SUCCESS);
        const std::vector<UModelIndex> stores = storesIn(model);
        REQUIRE_FALSE(stores.empty());
        for (size_t s = 0; s < stores.size(); s++)
            CHECK(str(model.info(stores[s])).find("Current copy") == std::string::npos);
    }
}

TEST_CASE("Of three LENV store copies behind each other the first two belong together")
{
    const std::string records = lenvRecord(0x11, "abc");
    const std::string copies =
        lenvCopy(1, 1, 0x21, records) + lenvCopy(2, 1, 0x21, records) + lenvCopy(3, 1, 0x21, records);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(lenvImage(copies)) == U_SUCCESS);
    const std::vector<UModelIndex> stores = storesIn(model);
    REQUIRE(stores.size() == 3);
    CHECK(str(model.info(stores[1])).find("\nCurrent copy: Yes") != std::string::npos);
    CHECK(str(model.info(stores[2])).find("Current copy") == std::string::npos);
}

TEST_CASE("A LENV record of software licensing data shows its fields and the product key")
{
    std::string data(20, '\0');
    put(data, 0, 1, 4);
    put(data, 8, 1, 4);
    put(data, 16, 29, 4);
    data += "AAAAA-BBBBB-CCCCC-DDDDD-EEEEE";
    const UByteArray image = lenvImage(lenvCopy(1, 1, 0x21, lenvRecord(0x11, data)));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex store = firstItem(model, Types::LenvStore);
    REQUIRE(store.isValid());
    REQUIRE(model.rowCount(store) == 2);
    const std::string wanted =
        "Data size: 31h (49)\nAttributes: 00000000h (none)\n"
        "Licensing data version: 1\nLicensing data type: 1\nLicensing data length: 1Dh (29)\n"
        "Product key: AAAAA-BBBBB-CCCCC-DDDDD-EEEEE";
    CHECK(str(model.info(model.index(0, 0, store))).find(wanted) != std::string::npos);
}

TEST_SUITE_END();

}
