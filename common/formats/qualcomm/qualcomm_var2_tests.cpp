/* qualcomm_var2_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the parser of Qualcomm's VAR2 stores.
 */

#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/parsed_image.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffsparser.h"
#include "../../parsercontext.h"
#include "../../parserinvariants.h"
#include "../../third-party/zlib/zlib.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "../../utility.h"
#include "../formats.h"
#include "../uefi/uefi_file.h"
#include "../uefi/uefi_section.h"
#include "qualcomm_var2.h"

namespace {

TEST_SUITE_BEGIN("qualcomm_var2");

static const size_t PAGE = 0x1000;
static const UINT32 PLAIN = 7;
static const UINT32 WITH_TIME = 0x27;

static std::string padTo4(std::string bytes, const char fill)
{
    bytes.resize((bytes.size() + 3) & ~(size_t)3, fill);
    return bytes;
}

static std::string nameOf(const std::string & letters)
{
    std::string name;
    for (size_t i = 0; i < letters.size(); i++)
        name += std::string(1, letters[i]) + '\0';
    return name + std::string(2, '\0');
}

// A variable whose leftovers and alignment bytes hold other data, as in real stores. Its size counts two bytes of
// the name twice
static std::string variable(const std::string & letters, const std::string & data, const std::string & extra = "")
{
    const std::string name = nameOf(letters);
    std::string bytes = std::string(4, '\0') + "LEFTOVER" + std::string(6, '\0') + name;
    put(bytes, 12, data.size(), 4);
    put(bytes, 16, name.size(), 2);
    const size_t size = ((20 + name.size() + 3) & ~(size_t)3) + ((data.size() + 3) & ~(size_t)3) + extra.size();
    bytes = padTo4(padTo4(bytes, 'l') + data, 'l') + extra;
    bytes.resize(size, 'l');
    put(bytes, 0, size, 4);
    return bytes;
}

static std::string group(const char guidByte, const std::string & variables)
{
    std::string bytes = std::string(4, '\0') + std::string(16, guidByte) + variables;
    put(bytes, 0, bytes.size(), 4);
    return bytes;
}

static std::string store(const UINT32 attributes, const std::string & groups, const size_t pages = 2,
                         const char fill = '\0')
{
    std::string bytes = "VAR2" + std::string(16, '\0') + groups;
    put(bytes, 4, 2, 2);
    put(bytes, 6, 1, 2);
    put(bytes, 8, bytes.size(), 4);
    put(bytes, 12, pages * PAGE, 4);
    put(bytes, 16, attributes, 4);
    REQUIRE(bytes.size() <= pages * PAGE);
    bytes.resize(pages * PAGE, fill);
    return bytes;
}

static UINT32 crcOf(const std::string & bytes)
{
    return (UINT32)crc32(0, reinterpret_cast<const UINT8*>(bytes.data()), (uInt)bytes.size());
}

static size_t usedSizeOf(const std::string & store)
{
    return (UINT8)store[8] | (size_t)(UINT8)store[9] << 8;
}

// The page of a store
static std::string page(const std::string & store, const UINT32 generation, const char unknownData = 'u')
{
    const size_t used = usedSizeOf(store);
    std::string bytes = "DStr" + std::string(0x28, '\0') + std::string(0x40, unknownData);
    put(bytes, 4, 0x105, 2);
    put(bytes, 6, generation % 4, 2);
    put(bytes, 8, 1, 4);
    put(bytes, 12, store.size() / PAGE, 2);
    put(bytes, 14, (used + PAGE - 1) / PAGE, 2);
    put(bytes, 16, generation, 4);
    put(bytes, 20, crcOf(store.substr(0, used)), 4);
    put(bytes, 40, crcOf(bytes.substr(0, 40)), 4);
    bytes.resize(PAGE, '\0');
    return bytes;
}

static std::string wrapped(const std::string & store, const UINT32 generation)
{
    return page(store, generation) + store + page(store, generation);
}

// Where the parser finds them: in raw data, here in front of a volume
static std::string imageWith(const std::string & bytes)
{
    return std::string(0x100, '\x5A') + bytes + ffsVolume(std::vector<std::string>());
}

static std::vector<UModelIndex> storesIn(const TreeModel & model)
{
    std::vector<UModelIndex> stores;
    const std::vector<UModelIndex> items = childrenOf(model, model.index(0, 0));
    for (size_t i = 0; i < items.size(); i++) {
        if (model.type(items[i]) == Types::Var2Store)
            stores.push_back(items[i]);
    }
    return stores;
}

static bool hasLine(const TreeModel & model, const UModelIndex & index, const std::string & line)
{
    return ("\n" + str(model.info(index)) + "\n").find("\n" + line + "\n") != std::string::npos;
}

TEST_CASE("A VAR2 store shows its pages, its groups and their variables")
{
    const std::string first = group('\x11', variable("Setting", "abc") + variable("Order", "12345678"));
    const std::string second = group('\x22', variable("Even", "z"));
    const std::string bytes = store(PLAIN, first + second);
    const std::string front = page(bytes, 0x2E);
    const Parsed image(imageWith(front + bytes + front));
    const TreeModel & model = image.model;
    CHECK(image.messagesWith("VAR2") == 0);
    CHECK(image.messagesWith("DStr") == 0);

    const std::vector<UModelIndex> items = childrenOf(model, model.index(0, 0));
    REQUIRE(items.size() == 5);
    CHECK(model.type(items[0]) == Types::Padding);
    CHECK(model.type(items[4]) == Types::Volume);
    for (size_t i = 1; i < 4; i += 2) {
        CAPTURE(i);
        CHECK(model.type(items[i]) == Types::DstrPage);
        CHECK(str(model.name(items[i])) == "DStr page");
        CHECK(model.headerSize(items[i]) == 0x6C);
        CHECK(model.fullSize(items[i]) == PAGE);
        CHECK(str(model.info(items[i]))
                  .find(str(usprintf("\nVersion: 1.5\nGeneration: 2Eh\nGeneration modulo 4: 2\n"
                                     "Store size: 2000h (8192)\nUsed pages: 1\n"
                                     "Store CRC32: %08Xh, valid\nHeader CRC32: %08Xh, valid\n"
                                     "Unknown: 1h\nUnknown data: 40h bytes at 2Ch, not zero",
                                     crcOf(bytes.substr(0, usedSizeOf(bytes))), crcOf(front.substr(0, 40)))))
              != std::string::npos);
        CHECK(pinsOf(model, items[i]).size() == 1);
    }

    const UModelIndex index = items[2];
    CHECK(model.type(index) == Types::Var2Store);
    CHECK(str(model.name(index)) == "VAR2 store");
    CHECK(model.base(index) == 0x100 + PAGE);
    CHECK(model.headerSize(index) == 0x14);
    CHECK(model.fullSize(index) == 2 * PAGE);
    const UINT32 usedSize = (UINT32)usedSizeOf(bytes);
    CAPTURE(str(model.info(index)));
    CHECK(hasLine(model, index, "Version: 2.1"));
    CHECK(hasLine(model, index, str(usprintf("Used size: %Xh (%u)", usedSize, usedSize))));
    CHECK(hasLine(model, index, "Attributes: 00000007h (NonVolatile, BootService, Runtime)"));
    CHECK(str(model.info(index)).find("Newer copy") == std::string::npos);
    REQUIRE(pinsOf(model, index).size() == 1);
    CHECK(pinsOf(model, index)[0].reason == PinReasons::WrittenAtRunTime);

    REQUIRE(model.rowCount(index) == 3);
    const UModelIndex group = model.index(0, 0, index);
    CHECK(model.type(group) == Types::Var2Entry);
    CHECK(model.subtype(group) == Subtypes::GroupVar2Entry);
    CHECK(str(model.name(group)) == "11111111-1111-1111-1111-111111111111");
    CHECK(hasLine(model, group, "Variable GUID: 11111111-1111-1111-1111-111111111111"));
    CHECK(model.offset(group) == 0x14);
    CHECK(model.headerSize(group) == 0x14);
    CHECK(model.fullSize(group) == first.size());
    CHECK(model.type(model.index(2, 0, index)) == Types::FreeSpace);
    CHECK(model.offset(model.index(2, 0, index)) == usedSizeOf(bytes));

    const struct {
        int group;
        const char* name;
        const char* guid;
        const char* data;
        UINT32 headerSize;
        UINT32 tailSize;
    } expected[] = {
        { 0, "Setting", "11111111-1111-1111-1111-111111111111", "abc", 0x24, 1 },
        { 0, "Order", "11111111-1111-1111-1111-111111111111", "12345678", 0x20, 0 },
        { 1, "Even", "22222222-2222-2222-2222-222222222222", "z", 0x1C, 7 },
    };
    REQUIRE(model.rowCount(group) == 2);
    REQUIRE(model.rowCount(model.index(1, 0, index)) == 1);
    for (int i = 0; i < 3; i++) {
        CAPTURE(i);
        const UModelIndex entry = model.index(i % 2, 0, model.index(expected[i].group, 0, index));
        CHECK(model.type(entry) == Types::Var2Entry);
        CHECK(model.subtype(entry) == Subtypes::VariableVar2Entry);
        CHECK(str(model.name(entry)) == expected[i].guid);
        CHECK(str(model.text(entry)) == expected[i].name);
        // Its name in a dump
        CHECK(str(uniqueItemName(entry))
              == std::string("VAR2_entry_Variable_") + expected[i].guid + "_" + expected[i].name);
        CHECK(byteString(model.body(entry)) == expected[i].data);
        CHECK(model.headerSize(entry) == expected[i].headerSize);
        CHECK(model.tailSize(entry) == expected[i].tailSize);
        CHECK(
            str(model.info(entry))
                .find("\nVariable name: " + std::string(expected[i].name) + "\nVariable GUID: " + expected[i].guid)
            != std::string::npos);
        CHECK(str(model.info(entry)).find("Time") == std::string::npos);
        CHECK(str(model.info(entry)).find("Unknown") == std::string::npos);
    }
}

TEST_CASE("The checksums of a DStr page are the CRC32 of the store's used bytes and of the fields in front")
{
    const std::string bytes = store(PLAIN, group('\x33', variable("Name", "value")));
    const Parsed image(imageWith(wrapped(bytes, 9)));
    const UModelIndex index = firstItem(image.model, Types::DstrPage);
    REQUIRE(index.isValid());
    // Calculated by other software
    CHECK(hasLine(image.model, index, "Store CRC32: 2F8B08D3h, valid"));
    CHECK(hasLine(image.model, index, "Header CRC32: 1B1DA794h, valid"));
}

TEST_CASE("An empty VAR2 store is a header with free space")
{
    const std::string bytes = store(0xF, "");
    const Parsed image(imageWith(page(bytes, 1, '\0') + bytes + page(bytes, 1, '\0')));
    CHECK(image.messagesWith("VAR2") == 0);
    CHECK(countItems(image.model, Types::DstrPage) == 2);
    CHECK(
        hasLine(image.model, firstItem(image.model, Types::DstrPage), "Unknown data: 40h bytes at 2Ch, all zero"));
    const std::vector<UModelIndex> stores = storesIn(image.model);
    REQUIRE(stores.size() == 1);
    CHECK(hasLine(image.model, stores[0], "Used size: 14h (20)"));
    REQUIRE(image.model.rowCount(stores[0]) == 1);
    CHECK(image.model.type(image.model.index(0, 0, stores[0])) == Types::FreeSpace);
}

TEST_CASE("What lies behind the used size of a VAR2 store is no part of its variables")
{
    // Leftovers of a variable that looks like a group of its own
    const std::string old = group('\x44', variable("Old", "data"));
    std::string bytes = store(PLAIN, group('\x11', variable("New", "data")));
    bytes.replace(usedSizeOf(bytes), old.size(), old);
    const Parsed image(imageWith(wrapped(bytes, 5)));
    CHECK(image.messagesWith("VAR2") == 0);
    const std::vector<UModelIndex> stores = storesIn(image.model);
    REQUIRE(stores.size() == 1);
    REQUIRE(image.model.rowCount(stores[0]) == 2);
    const UModelIndex rest = image.model.index(1, 0, stores[0]);
    CHECK(image.model.type(rest) == Types::Padding);
    CHECK(image.model.offset(rest) == usedSizeOf(bytes));

    // A store that is full has nothing behind its variables
    const std::string full = store(PLAIN, group('\x11', variable("New", std::string(PAGE - 0x44, 'x'))), 1);
    REQUIRE(usedSizeOf(full) == PAGE);
    const Parsed fullImage(imageWith(wrapped(full, 5)));
    REQUIRE(storesIn(fullImage.model).size() == 1);
    CHECK(fullImage.model.rowCount(storesIn(fullImage.model)[0]) == 1);
}

static std::string timeOf(const UINT8 reserved, const UINT16 year, const UINT8 month, const UINT8 day,
                          const UINT8 hour, const UINT8 minute, const UINT8 second)
{
    const UINT8 fields[] = { reserved, second, minute, hour, day, month, (UINT8)year, (UINT8)(year >> 8) };
    return std::string(reinterpret_cast<const char*>(fields), sizeof(fields));
}

TEST_CASE("Variables that are written with a time show it when it is a date")
{
    const struct {
        std::string time;
        const char* text;
    } cases[] = {
        { timeOf(0, 2021, 3, 4, 5, 6, 7), "2021-03-04T05:06:07" },
        { timeOf(0, 1970, 1, 1, 0, 0, 0), "1970-01-01T00:00:00" },
        { timeOf(0, 9999, 12, 31, 23, 59, 59), "9999-12-31T23:59:59" },
        { timeOf(0, 1900, 1, 1, 0, 0, 0), "1900-01-01T00:00:00" },
        { timeOf(0, 1899, 1, 1, 0, 0, 0), "no valid date" },
        { timeOf(0, 10000, 1, 1, 0, 0, 0), "no valid date" },
        { timeOf(0, 2021, 0, 4, 5, 6, 7), "no valid date" },
        { timeOf(0, 2021, 13, 4, 5, 6, 7), "no valid date" },
        { timeOf(0, 2021, 3, 0, 5, 6, 7), "no valid date" },
        { timeOf(0, 2021, 3, 32, 5, 6, 7), "no valid date" },
        { timeOf(0, 2021, 3, 4, 24, 6, 7), "no valid date" },
        { timeOf(0, 2021, 3, 4, 5, 60, 7), "no valid date" },
        { timeOf(0, 2021, 3, 4, 5, 6, 60), "no valid date" },
        { timeOf(1, 2021, 3, 4, 5, 6, 7), "no valid date" },
        { std::string(8, '\0'), "no valid date" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        // The name of the first ends 2 bytes in front of a multiple of 4, that of the second at one
        const std::string variables = variable("Policy", "abcde", cases[i].time)
            + variable("Policies", "ab", cases[i].time + std::string(0x20, 'h'));
        const Parsed image(imageWith(wrapped(store(WITH_TIME, group('\x11', variables)), 7)));
        const UModelIndex group = firstItem(image.model, Types::Var2Entry);
        REQUIRE(image.model.rowCount(group) == 2);
        const UModelIndex first = image.model.index(0, 0, group);
        const UModelIndex second = image.model.index(1, 0, group);
        CHECK(hasLine(image.model, first, std::string("Time: ") + cases[i].text));
        CHECK(str(image.model.info(first)).find("Unknown data") == std::string::npos);
        CHECK(hasLine(image.model, second, std::string("Time: ") + cases[i].text));
        CHECK(hasLine(image.model, second, "Unknown data: 20h bytes at the end"));
        CHECK(byteString(image.model.body(second)) == "ab");
    }
}

TEST_CASE("Bytes behind a variable of a VAR2 store without times are no time")
{
    const std::string bytes =
        store(PLAIN, group('\x11', variable("Name", "data", timeOf(0, 2021, 3, 4, 5, 6, 7))));
    const Parsed image(imageWith(wrapped(bytes, 7)));
    const UModelIndex index = image.model.index(0, 0, firstItem(image.model, Types::Var2Entry));
    REQUIRE(index.isValid());
    CHECK(str(image.model.info(index)).find("Time") == std::string::npos);
    CHECK(hasLine(image.model, index, "Unknown data: 8h bytes at the end"));
}

TEST_CASE("The keys of Secure Boot in a VAR2 store show their lists")
{
    // One list of SHA-256 hashes with two of them, behind the GUID of their owner
    std::string list = bytesOfHex("2616C4C14C509240ACA941F936934328")
        + std::string(12, '\0')
        + std::string(16, 'o')
        + std::string(32, 'h')
        + std::string(16, 'o')
        + std::string(32, 'i');
    put(list, 16, list.size(), 4);
    put(list, 24, 48, 4);
    const std::string time = timeOf(0, 2021, 3, 4, 5, 6, 7);
    const std::string variables = variable("dbx", list, time) + variable("Other", list, time);
    const Parsed image(imageWith(wrapped(store(WITH_TIME, group('\x11', variables)), 7)));
    REQUIRE(countItems(image.model, Types::SignatureList) == 1);
    const UModelIndex lists = firstItem(image.model, Types::SignatureList);
    CHECK(str(image.model.text(image.model.parent(lists))) == "dbx");
    CHECK(str(image.model.name(lists)) == "SHA-256 hashes");
    CHECK(hasLine(image.model, lists, "Signatures: 2"));
}

// The lines that say which copy is newer, y, n or - for a store without one
static std::string newerCopies(const std::string & bytes)
{
    const Parsed image(imageWith(bytes));
    std::string lines;
    const std::vector<UModelIndex> stores = storesIn(image.model);
    for (size_t i = 0; i < stores.size(); i++) {
        if (hasLine(image.model, stores[i], "Newer copy: Yes"))
            lines += 'y';
        else if (hasLine(image.model, stores[i], "Newer copy: No"))
            lines += 'n';
        else
            lines += '-';
    }
    return lines;
}

TEST_CASE("The newer one of two copies of a VAR2 store has the higher generation")
{
    const std::string first = store(PLAIN, group('\x11', variable("Name", "first")));
    const std::string second = store(PLAIN, group('\x11', variable("Name", "second")));
    const std::string other = store(WITH_TIME, group('\x11', variable("Name", "other")));
    const std::string wrongPage = page(first, 9);
    CHECK(newerCopies(wrapped(first, 6)) == "-");
    CHECK(newerCopies(wrapped(first, 6) + wrapped(second, 7)) == "ny");
    CHECK(newerCopies(wrapped(first, 0x100) + wrapped(second, 0xFF)) == "yn");
    // Nothing tells which one is newer
    CHECK(newerCopies(wrapped(first, 6) + wrapped(second, 6)) == "--");
    // Not copies of one store
    CHECK(newerCopies(wrapped(first, 6) + wrapped(other, 7)) == "--");
    CHECK(newerCopies(wrapped(first, 6) + std::string(PAGE, '\0') + wrapped(second, 7)) == "--");
    // The first two belong together
    CHECK(newerCopies(wrapped(first, 6) + wrapped(second, 7) + wrapped(first, 8)) == "ny-");
    // A page that is wrong for its store says nothing, and the one behind it can be right
    CHECK(newerCopies(wrapped(first, 6) + wrongPage + second + page(second, 7)) == "ny");
    CHECK(newerCopies(wrapped(first, 6) + wrongPage + second + wrongPage) == "--");
    CHECK(newerCopies(wrongPage + second + wrongPage + wrapped(first, 6)) == "--");
}

TEST_CASE("The generation of a DStr page with a wrong header checksum isn't used")
{
    const std::string bytes = store(PLAIN, group('\x11', variable("Name", "first")));
    std::string changed = page(bytes, 5);
    changed[16] = 9;
    CHECK(newerCopies(wrapped(bytes, 6) + changed + bytes + changed) == "--");
    CHECK(newerCopies(wrapped(bytes, 6) + page(bytes, 5) + bytes + changed) == "yn");
}

TEST_CASE("Wrong checksums in the pages around a VAR2 store have messages")
{
    const std::string bytes = store(PLAIN, group('\x11', variable("Name", "first")));
    const std::string right = page(bytes, 6);
    std::string wrongHeader = right;
    wrongHeader[8] = 2;
    std::string changed = bytes;
    changed[0x40] = 'F';
    const char* const headerText = "DStr page header checksum is invalid";
    const char* const storeText = "VAR2 store doesn't match the checksum in its DStr page";
    const char* const pagesText = "DStr pages in front of a VAR2 store and behind it differ";
    const struct {
        std::string bytes;
        size_t header;
        size_t store;
        size_t pages;
    } cases[] = {
        { right + bytes + right, 0, 0, 0 },
        { wrongHeader + bytes + wrongHeader, 1, 0, 0 },
        { right + changed + right, 0, 1, 0 },
        { wrongHeader + bytes + right, 1, 0, 1 },
        { right + bytes + wrongHeader, 1, 0, 1 },
        { right + changed + page(changed, 7), 0, 1, 1 },
        // No page behind the store, and none in front of it
        { right + bytes + std::string(PAGE, '\0'), 0, 0, 0 },
        { std::string(PAGE, '\0') + bytes + right, 0, 0, 0 },
        { std::string(PAGE, '\0') + bytes + wrongHeader, 1, 0, 0 },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const Parsed image(imageWith(cases[i].bytes));
        CHECK(storesIn(image.model).size() == 1);
        CHECK(image.messagesWith(headerText) == cases[i].header);
        CHECK(image.messagesWith(storeText) == cases[i].store);
        CHECK(image.messagesWith(pagesText) == cases[i].pages);
    }
    const Parsed image(imageWith(wrongHeader + changed + wrongHeader));
    const UModelIndex index = firstItem(image.model, Types::DstrPage);
    CHECK(str(image.model.info(index)).find("h, invalid, should be ") != std::string::npos);
}

TEST_CASE("DStr pages with right checksums stay items when their VAR2 store can't be read")
{
    const char* const text = "No usable VAR2 store belongs to the DStr page";
    const std::string good = store(PLAIN, group('\x11', variable("Name", "first")));
    const std::string right = page(good, 6);
    std::string wrong = right;
    wrong[8] = 2;
    const struct {
        size_t offset; // In the header of the store
        UINT32 value;
    } faults[] = {
        { 0, 0 },       // No signature
        { 4, 3 },       // An unknown version
        { 8, 0x2001 },  // More used than there is
        { 8, 0x13 },    // Less used than the header has
        { 12, 0x2001 }, // Not a number of pages
    };
    for (size_t i = 0; i < sizeof(faults) / sizeof(faults[0]); i++) {
        CAPTURE(i);
        std::string bytes = good;
        put(bytes, faults[i].offset, faults[i].value, 4);
        const Parsed image(imageWith(right + bytes + right + wrapped(good, 7)));
        const TreeModel & model = image.model;
        // Once for both pages, and the other copy is read
        CHECK(image.messagesWith(text) == 1);
        CHECK(image.messagesWith("checksum") == 0);
        CHECK(storesIn(model).size() == 1);
        const std::vector<UModelIndex> items = childrenOf(model, model.index(0, 0));
        REQUIRE(items.size() == 8);
        for (size_t j = 1; j < 4; j += 2) {
            CHECK(model.type(items[j]) == Types::DstrPage);
            CHECK(model.fullSize(items[j]) == PAGE);
            CHECK(hasLine(model, items[j], "Generation: 6h"));
            CHECK(str(model.info(items[j])).find("h, not verified, no usable store\nHeader CRC32: ")
                  != std::string::npos);
            CHECK(pinsOf(model, items[j]).size() == 1);
        }
        CHECK(model.type(items[2]) == Types::Padding);
        CHECK(byteString(model.body(items[2])) == bytes);
        CHECK(str(model.info(items[5])).find("Newer copy") == std::string::npos);
    }

    std::string broken = good;
    put(broken, 8, 0x2001, 4);
    const struct {
        std::string bytes;
        size_t pages;
        size_t messages;
    } cases[] = {
        { right + broken, 1, 1 },
        { right + broken + page(good, 7), 2, 2 },
        { right + broken + wrong, 1, 1 },
        // The page behind the store is right alone
        { wrong + broken + right, 1, 1 },
        { std::string(PAGE, '\0') + broken + right, 1, 1 },
        // Without a right checksum it can be other data with the same letters
        { wrong + broken + wrong, 0, 0 },
        // The page states another size than its store has
        { page(store(PLAIN, "", 3), 6) + good, 1, 1 },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const Parsed image(imageWith(cases[i].bytes));
        CHECK(countItems(image.model, Types::DstrPage) == cases[i].pages);
        CHECK(image.messagesWith("DStr page") == cases[i].messages);
        CHECK(image.messagesWith(text) == cases[i].messages);
    }
    CHECK(storesIn(Parsed(imageWith(cases[6].bytes)).model).size() == 1);
}

TEST_CASE("A VAR2 store with a group or variable that doesn't fit keeps those in front of it")
{
    const std::string good = variable("Good", "data");
    const std::string next = group('\x22', good);
    const size_t firstGroup = 0x14 + 0x14;
    const struct {
        size_t offset; // In the first group's second variable
        UINT32 value;
        size_t width;
    } variableFaults[] = {
        { 0, 0x100, 4 },                     // Its size is more than the group has
        { 0, 0, 4 },                         // or none
        { 0, 0xFFFFFFFF, 4 },                // or none that can be
        { 12, 9, 4 },                        // Its data don't fit
        { 12, 0xFFFFFFFF, 4 }, { 16, 0, 2 }, // It has no name
        { 16, 9, 2 },                        // or half a letter
        { 16, 0xFFFE, 2 },                   // or one that doesn't fit
    };
    for (size_t i = 0; i < sizeof(variableFaults) / sizeof(variableFaults[0]); i++) {
        CAPTURE(i);
        std::string bytes = store(PLAIN, group('\x11', good + variable("Next", "data")) + next);
        put(bytes, firstGroup + good.size() + variableFaults[i].offset, variableFaults[i].value,
            variableFaults[i].width);
        const Parsed image(imageWith(wrapped(bytes, 3)));
        CHECK(image.messagesWith(str(usprintf("VAR2 variable at offset %Xh doesn't fit in its group",
                                              (UINT32)(0x14 + good.size())))
                                     .c_str())
              == 1);
        const std::vector<UModelIndex> stores = storesIn(image.model);
        REQUIRE(stores.size() == 1);
        // The next group is still there
        REQUIRE(image.model.rowCount(stores[0]) == 3);
        const UModelIndex broken = image.model.index(0, 0, stores[0]);
        REQUIRE(image.model.rowCount(broken) == 2);
        CHECK(image.model.type(image.model.index(1, 0, broken)) == Types::Padding);
        CHECK(image.model.rowCount(image.model.index(1, 0, stores[0])) == 1);
    }

    const UINT32 groupSizes[] = { 0, 0x13, (UINT32)next.size() + 1, 0xFFFFFFFF };
    for (size_t i = 0; i < sizeof(groupSizes) / sizeof(groupSizes[0]); i++) {
        CAPTURE(i);
        const std::string first = group('\x11', good);
        std::string bytes = store(PLAIN, first + next);
        put(bytes, 0x14 + first.size(), groupSizes[i], 4);
        const Parsed image(imageWith(wrapped(bytes, 3)));
        CHECK(image.messagesWith(str(usprintf("VAR2 group at offset %Xh doesn't fit in the used part of its store",
                                              (UINT32)(0x14 + first.size())))
                                     .c_str())
              == 1);
        const std::vector<UModelIndex> stores = storesIn(image.model);
        REQUIRE(stores.size() == 1);
        REQUIRE(image.model.rowCount(stores[0]) == 3);
        CHECK(image.model.subtype(image.model.index(0, 0, stores[0])) == Subtypes::GroupVar2Entry);
        CHECK(image.model.type(image.model.index(1, 0, stores[0])) == Types::Padding);
        CHECK(image.model.type(image.model.index(2, 0, stores[0])) == Types::FreeSpace);
    }
}

TEST_CASE("The size of a VAR2 store needs a sound header, and pages that belong to it")
{
    const std::string bytes = store(PLAIN, group('\x11', variable("Name", "data")));
    const std::string right = page(bytes, 6);
    const auto changed = [&bytes](const size_t offset, const UINT32 value, const size_t width) {
        std::string data = bytes;
        put(data, offset, value, width);
        return data;
    };
    std::string otherPage = right;
    otherPage[12] = 3;
    const std::string broken = changed(8, 0x2001, 4);
    const std::string smaller = store(PLAIN, group('\x11', variable("Name", "data")), 1) + std::string(PAGE, '\0');
    // Its checksum is right, but it isn't a page
    std::string otherData = right;
    otherData[0] = 'd';
    put(otherData, 40, crcOf(otherData.substr(0, 40)), 4);
    const std::string withoutPages = page("VAR2" + std::string(16, '\0'), 6);
    const struct {
        std::string data;
        size_t size;
    } cases[] = {
        { bytes, bytes.size() },
        { right + bytes, PAGE + bytes.size() },
        { right + bytes + right, 2 * PAGE + bytes.size() },
        { right + bytes + right + right, 2 * PAGE + bytes.size() },
        { right + bytes + right.substr(0, PAGE - 1), PAGE + bytes.size() },
        { right + bytes + otherPage, PAGE + bytes.size() },
        { otherPage + bytes + right, 0 },
        // A page without a store that can be read, alone or with what is there up to the same page behind it
        { right, PAGE },
        { right + right + bytes, PAGE },
        { right + broken + right, 2 * PAGE + bytes.size() },
        { right + broken + right.substr(0, PAGE - 1), PAGE },
        { right + broken + page(bytes, 7), PAGE },
        { right + smaller + right, PAGE },
        { withoutPages + withoutPages, PAGE },
        { right.substr(0, PAGE - 1), 0 },
        { otherPage + broken + otherPage, 0 },
        { otherData + broken + otherData, 0 },
        { bytes.substr(0, bytes.size() - 1), 0 },
        { right + bytes.substr(0, bytes.size() - 1), 0 },
        { bytes.substr(0, 0x13), 0 },
        { changed(0, 0x32524157, 4), 0 },
        { changed(4, 3, 2), 0 },
        { changed(6, 2, 2), 0 },
        { changed(8, 0x13, 4), 0 },
        { changed(8, 0x14, 4), bytes.size() },
        { changed(8, 0x2000, 4), bytes.size() },
        { changed(8, 0x2001, 4), 0 },
        { changed(12, 0x1FFF, 4), 0 },
        { changed(12, 0, 4), 0 },
        { changed(12, 0xFFFFF000, 4), 0 },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const UByteArray data = toBytes(cases[i].data);
        TreeModel model;
        ParserContext context(&model);
        RawAreaSearch search(context, data);
        CHECK(qualcommVar2Size(search, 0) == cases[i].size);
    }
}

TEST_CASE("A VAR2 store stays with its file outside a volume, which the brute-force search finds")
{
    const std::string bytes = wrapped(store(PLAIN, group('\x11', variable("Name", "data"))), 4);
    const std::string file = ffsFile(0x41, EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, bytes));
    // The data of a padding file is a raw area, in which the normal parse finds no files
    const std::string data = std::string(8, '\x3C') + file + std::string(8, '\x3C');
    const UByteArray image = toBytes(topVolume({ ffsFile(0xFF, EFI_FV_FILETYPE_PAD, data) }));
    TreeModel normalModel;
    TreeModel model;
    FfsParser normal(&normalModel);
    FfsParser parser(&model);
    REQUIRE(normal.parse(image) == U_SUCCESS);
    parser.setBruteForce(true);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    REQUIRE(countItems(normalModel, Types::Var2Store) == 1);
    // The items of the normal parse are marked for removal, and those in the file follow them
    CHECK(countItems(model, Types::Var2Store) == 2);
    CHECK(countItems(model, Types::File) == countItems(normalModel, Types::File) + 1);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("A VAR2 store behind the files of a volume is an item of the volume")
{
    const std::string bytes = wrapped(store(PLAIN, group('\x11', variable("Name", "data"))), 4);
    std::string image = ffsVolume({ ffsFile(0x51, EFI_FV_FILETYPE_RAW, "content1") }, 0x8000);
    const size_t place = image.size() - bytes.size();
    image.replace(place, bytes.size(), bytes);
    const Parsed parsed(image);
    const UModelIndex index = firstItem(parsed.model, Types::Var2Store);
    REQUIRE(index.isValid());
    CHECK(parsed.model.type(parsed.model.parent(index)) == Types::Volume);
    CHECK(parsed.model.base(index) == place + PAGE);
    CHECK(countItems(parsed.model, Types::DstrPage) == 2);
}

TEST_SUITE_END();

}
