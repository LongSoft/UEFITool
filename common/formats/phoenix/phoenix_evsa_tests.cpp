/* phoenix_evsa_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the parser of the EVSA stores of Phoenix firmware.
 */

#include <string>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffsparser.h"
#include "../../parserinvariants.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "../../utility.h"
#include "../uefi/uefi_file.h"
#include "../uefi/uefi_section.h"
#include "phoenix_evsa.h"
#include "phoenix_flash_map.h"

namespace {

TEST_SUITE_BEGIN("phoenix_evsa");

#define TEST_STORE_SIZE 0x200
#define TEST_GUID_ID    0x0101
#define TEST_NAME_ID    0x0202

// Sets the checksum of an entry, which covers everything behind it
static std::string withChecksum(std::string entry)
{
    put(entry, offsetof(EVSA_ENTRY_HEADER, Checksum), 0, 1);
    const UINT8* bytes = reinterpret_cast<const UINT8*>(entry.data());
    put(entry, offsetof(EVSA_ENTRY_HEADER, Checksum), calculateChecksum8(bytes + 2, (UINT32)entry.size() - 2), 1);
    return entry;
}

static std::string entryOf(const UINT8 type, const std::string & fields)
{
    std::string entry(sizeof(EVSA_ENTRY_HEADER), '\0');
    put(entry, offsetof(EVSA_ENTRY_HEADER, Type), type, 1);
    put(entry, offsetof(EVSA_ENTRY_HEADER, Size), sizeof(EVSA_ENTRY_HEADER) + fields.size(), 2);
    return withChecksum(entry + fields);
}

static std::string number(const UINT64 value, const size_t size)
{
    std::string bytes(size, '\0');
    put(bytes, 0, value, size);
    return bytes;
}

static std::string guidEntry(const UINT16 id = TEST_GUID_ID, const char fill = '\x22',
                             const UINT8 type = EVSA_ENTRY_TYPE_GUID1)
{
    return entryOf(type, number(id, 2) + std::string(16, fill));
}

static std::string nameEntry(const std::string & name, const UINT16 id = TEST_NAME_ID,
                             const UINT8 type = EVSA_ENTRY_TYPE_NAME1)
{
    std::string text;
    for (size_t i = 0; i < name.size(); i++)
        text += name.substr(i, 1) + std::string(1, '\0');
    return entryOf(type, number(id, 2) + text + std::string(2, '\0'));
}

static std::string dataEntry(const std::string & data, const UINT8 type = EVSA_ENTRY_TYPE_DATA1,
                             const UINT16 guidId = TEST_GUID_ID, const UINT16 nameId = TEST_NAME_ID)
{
    return entryOf(type, number(guidId, 2) + number(nameId, 2) + number(7, 4) + data);
}

// The size in the header of an entry with an extended header has no meaning
static std::string extendedEntry(const std::string & data, const UINT16 size, const UINT32 dataSize)
{
    std::string entry = entryOf(EVSA_ENTRY_TYPE_DATA1,
                                number(TEST_GUID_ID, 2)
                                    + number(TEST_NAME_ID, 2)
                                    + number(EVSA_DATA_EXTENDED_HEADER, 4)
                                    + number(dataSize, 4)
                                    + data);
    put(entry, offsetof(EVSA_ENTRY_HEADER, Size), size, 2);
    return entry;
}

static std::string evsaStore(const std::string & entries, const UINT32 size = TEST_STORE_SIZE)
{
    std::string header(sizeof(EVSA_STORE_ENTRY), '\0');
    put(header, offsetof(EVSA_ENTRY_HEADER, Type), EVSA_ENTRY_TYPE_STORE, 1);
    put(header, offsetof(EVSA_ENTRY_HEADER, Size), header.size(), 2);
    put(header, offsetof(EVSA_STORE_ENTRY, Signature), EVSA_STORE_SIGNATURE, 4);
    put(header, offsetof(EVSA_STORE_ENTRY, Attributes), 0xFFFFFFFF, 4);
    put(header, offsetof(EVSA_STORE_ENTRY, StoreSize), size, 4);
    put(header, offsetof(EVSA_STORE_ENTRY, Reserved), 0x10, 4);
    std::string store = withChecksum(header) + entries;
    if (store.size() < size)
        store.resize(size, '\xFF');
    return store;
}

static bool holds(const TreeModel & model, const UModelIndex & index, const std::string & text)
{
    return str(model.info(index)).find(text) != std::string::npos;
}

TEST_CASE("The file with the default settings holds a store and can move, as firmware only reads it")
{
    const std::string guid(PHOENIX_EVSA_FILE_GUID.constData(), sizeof(EFI_GUID));
    const std::string guids[] = { guid, std::string(sizeof(EFI_GUID), '\x61') };
    for (size_t i = 0; i < 2; i++) {
        CAPTURE(i);
        const std::string section = ffsSection(EFI_SECTION_RAW, evsaStore(dataEntry("abc")));
        const UByteArray image = toBytes(
            ffsVolume(std::vector<std::string>(1, ffsFileWithGuid(guids[i], EFI_FV_FILETYPE_FREEFORM, section))));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        // Another file with the same data holds none
        CHECK((countItems(model, Types::EvsaStore) == 1) == (i == 0));
        CHECK(pinCount(model, firstItem(model, Types::File), PinReasons::WrittenAtRunTime) == 0);
    }
}

TEST_CASE("A variable gets its GUID and its name from the entries with its IDs, wherever they are")
{
    // The types of the second kind mean the same, and the first entry with an ID counts
    for (int i = 0; i < 2; i++) {
        CAPTURE(i);
        const bool isSecond = i != 0;
        const UINT8 guidType = isSecond ? EVSA_ENTRY_TYPE_GUID2 : EVSA_ENTRY_TYPE_GUID1;
        const UINT8 nameType = isSecond ? EVSA_ENTRY_TYPE_NAME2 : EVSA_ENTRY_TYPE_NAME1;
        const UINT8 dataType = isSecond ? EVSA_ENTRY_TYPE_DATA2 : EVSA_ENTRY_TYPE_DATA1;
        const std::string variable = dataEntry("abc", dataType);
        const std::string entries = variable
            + guidEntry(TEST_GUID_ID, '\x22', guidType)
            + nameEntry("Setup", TEST_NAME_ID, nameType)
            + guidEntry(TEST_GUID_ID, '\x33', guidType)
            + nameEntry("Other", TEST_NAME_ID, nameType);
        const UByteArray image = toBytes(nvramVolume(evsaStore(entries)));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(parser.getMessages().empty());
        const UModelIndex store = firstItem(model, Types::EvsaStore);
        REQUIRE(store.isValid());
        CHECK(str(model.name(store)) == "Phoenix EVSA store");
        CHECK(holds(model, store, "\nAttributes: FFFFFFFFh\nReserved: 00000010h\nChecksum: "));
        CHECK(holds(model, store, "h, valid"));
        CHECK(model.headerSize(store) == sizeof(EVSA_STORE_ENTRY));
        REQUIRE(model.rowCount(store) == 6);

        const std::string guid = "22222222-2222-2222-2222-222222222222";
        const UModelIndex data = model.index(0, 0, store);
        CHECK(model.type(data) == Types::EvsaEntry);
        CHECK(model.subtype(data) == Subtypes::DataEvsaEntry);
        CHECK(str(model.name(data)) == guid);
        CHECK(str(model.text(data)) == "Setup");
        CHECK(model.headerSize(data) == sizeof(EVSA_DATA_ENTRY));
        CHECK((model.body(data) == ba("abc")));
        CHECK(holds(model, data, "\nGUID: " + guid + "\nName: Setup\nType: "));
        CHECK(holds(model, data, "h, valid\nVariable ID: 0202h\nGUID ID: 0101h\nAttributes: 00000007h"));

        const UModelIndex guidItem = model.index(1, 0, store);
        CHECK(model.subtype(guidItem) == Subtypes::GuidEvsaEntry);
        CHECK(str(model.name(guidItem)) == guid);
        CHECK(model.headerSize(guidItem) == sizeof(EVSA_GUID_ENTRY));
        CHECK(model.bodySize(guidItem) == sizeof(EFI_GUID));
        CHECK(holds(model, guidItem, "\nGUID: " + guid + "\nType: "));
        CHECK(holds(model, guidItem, "h, valid\nGUID ID: 0101h"));

        const UModelIndex nameItem = model.index(2, 0, store);
        CHECK(model.subtype(nameItem) == Subtypes::NameEvsaEntry);
        CHECK(str(model.name(nameItem)) == "Setup");
        CHECK(holds(model, nameItem, "\nName: Setup\nType: "));
        CHECK(holds(model, nameItem, "h, valid\nVariable ID: 0202h"));

        CHECK(model.type(model.index(5, 0, store)) == Types::FreeSpace);
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("A variable without its GUID or its name in the store is invalid, and so is a deleted one")
{
    struct InvalidVariable {
        std::string entries;
        const char* message;
    };
    const InvalidVariable cases[] = {
        { guidEntry() + nameEntry("A") + dataEntry("abc", EVSA_ENTRY_TYPE_DATA_INVALID), NULL },
        { guidEntry() + dataEntry("abc"), "Data variable with invalid variable ID" },
        { guidEntry() + nameEntry("") + dataEntry("abc"), "Data variable with invalid variable ID" },
        { nameEntry("A") + dataEntry("abc"), "Data variable with invalid GUID ID" },
        { guidEntry(5) + nameEntry("A", 6) + dataEntry("abc"),
          "Data variable with invalid GUID ID and invalid variable ID" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(nvramVolume(evsaStore(cases[i].entries)))) == U_SUCCESS);
        const UModelIndex store = firstItem(model, Types::EvsaStore);
        REQUIRE(store.isValid());
        const UModelIndex data = model.index(model.rowCount(store) - 2, 0, store);
        CHECK(model.subtype(data) == Subtypes::InvalidEvsaEntry);
        CHECK(str(model.name(data)) == "Invalid");
        CHECK(model.text(data).isEmpty());
        CHECK_FALSE(holds(model, data, "\nGUID: "));
        CHECK(holds(model, data, "\nVariable ID: 0202h\nGUID ID: 0101h\n"));
        CHECK(parser.getMessages().size() == (size_t)(cases[i].message != NULL));
        if (cases[i].message != NULL) {
            CHECK(str(parser.getMessages()[0].text) == cases[i].message);
            CHECK(parser.getMessages()[0].level == MessageLevels::Error);
            CHECK(parser.getMessages()[0].index == data);
        }
    }
}

TEST_CASE("An extended header has the size of the data, and the checksum is verified if its size fits")
{
    struct ExtendedCase {
        UINT16 size;
        const char* checksum;
    };
    const ExtendedCase cases[] = {
        { 0x10 + 5, "h, valid\n" },
        { 0x10, "h, invalid, should be " },
        { 0, "h, not verified, entry size is invalid\n" },
        { sizeof(EVSA_ENTRY_HEADER) - 1, "h, not verified, entry size is invalid\n" },
        { TEST_STORE_SIZE, "h, not verified, entry size is invalid\n" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const std::string entries = extendedEntry("12345", cases[i].size, 5) + guidEntry() + nameEntry("A");
        const UByteArray image = toBytes(nvramVolume(evsaStore(entries)));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        const UModelIndex data = firstItem(model, Types::EvsaEntry);
        REQUIRE(data.isValid());
        CHECK(model.subtype(data) == Subtypes::DataEvsaEntry);
        CHECK(model.headerSize(data) == sizeof(EVSA_DATA_ENTRY_EXTENDED));
        CHECK((model.body(data) == ba("12345")));
        CHECK(holds(model, data, cases[i].checksum));
        const std::string text = "EVSA entry checksum is invalid";
        CHECK(parser.getMessages().size() == (size_t)(i == 1));
        CHECK(countMessages(parser, text, data) == (size_t)(i == 1));
        if (i == 1)
            CHECK(messageLevel(parser, text) == MessageLevels::Error);
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("A wrong checksum of a store or of an entry in use is an error")
{
    const std::string guid = guidEntry();
    const std::string name = nameEntry("A");
    const std::string deleted = dataEntry("abc", EVSA_ENTRY_TYPE_DATA_INVALID);
    const size_t checksum = offsetof(EVSA_ENTRY_HEADER, Checksum);
    const size_t start = sizeof(EVSA_STORE_ENTRY);
    const struct {
        size_t entry;
        int row; // Of the item in the store, -1 for the store itself
        const char* message;
    } cases[] = {
        { 0, -1, "Phoenix EVSA store checksum is invalid" },
        { start, 0, "EVSA entry checksum is invalid" },
        { start + guid.size(), 1, "EVSA entry checksum is invalid" },
        { start + guid.size() + name.size(), 2, "EVSA entry checksum is invalid" },
        { start + guid.size() + name.size() + dataEntry("abc").size(), 3, NULL }, // The deleted one
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string store = evsaStore(guid + name + dataEntry("abc") + deleted);
        store[cases[i].entry + checksum] ^= 1;
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(nvramVolume(store))) == U_SUCCESS);
        UModelIndex item = firstItem(model, Types::EvsaStore);
        REQUIRE(model.rowCount(item) == 5);
        if (cases[i].row >= 0)
            item = model.index(cases[i].row, 0, item);
        CHECK(holds(model, item, "h, invalid, should be "));
        REQUIRE(parser.getMessages().size() == (size_t)(cases[i].message != NULL));
        if (cases[i].message == NULL)
            continue;
        CHECK(str(parser.getMessages()[0].text) == cases[i].message);
        CHECK(parser.getMessages()[0].level == MessageLevels::Error);
        CHECK(parser.getMessages()[0].index == item);
    }
}

TEST_CASE("The rest of a store is free space, a padding if it isn't blank, and missing if the entries fill it")
{
    const std::string entry = guidEntry();
    const std::string stores[] = {
        evsaStore(entry),
        evsaStore(entry + std::string("\x00\x11", 2)),
        evsaStore(entry, (UINT32)(sizeof(EVSA_STORE_ENTRY) + entry.size())),
    };
    for (size_t i = 0; i < sizeof(stores) / sizeof(stores[0]); i++) {
        CAPTURE(i);
        const UByteArray image = toBytes(nvramVolume(stores[i]));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        const UModelIndex store = firstItem(model, Types::EvsaStore);
        REQUIRE(store.isValid());
        const bool hasRest = i != 2;
        REQUIRE(model.rowCount(store) == 1 + hasRest);
        if (hasRest) {
            const UINT8 type = i == 0 ? Types::FreeSpace : Types::Padding;
            CHECK(model.type(model.index(1, 0, store)) == type);
        }
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("A damaged store is no item, and its message says why")
{
    std::string shortGuid = guidEntry();
    put(shortGuid, offsetof(EVSA_ENTRY_HEADER, Size), 21, 2);
    std::string shortName = nameEntry("A");
    put(shortName, offsetof(EVSA_ENTRY_HEADER, Size), 5, 2);
    std::string shortData = dataEntry("abc");
    put(shortData, offsetof(EVSA_ENTRY_HEADER, Size), 11, 2);
    const UINT32 fullSize = (UINT32)(sizeof(EVSA_STORE_ENTRY) + guidEntry().size());
    struct DamagedStore {
        std::string data;
        const char* reason;
    };
    const DamagedStore cases[] = {
        { evsaStore("", 0), "its size 0h is too small" },
        { evsaStore("", sizeof(EVSA_STORE_ENTRY)), "its size 14h is too small" },
        { evsaStore("").replace(offsetof(EVSA_STORE_ENTRY, StoreSize), 4, number(0x1F01, 4)),
          "its size 1F01h is larger than the rest of the volume" },
        { evsaStore("").replace(offsetof(EVSA_STORE_ENTRY, StoreSize), 4, number(0xFFFFFFFF, 4)),
          "its size FFFFFFFFh is larger than the rest of the volume" },
        { evsaStore(shortGuid), "the size of its entry at 14h is invalid" },
        { evsaStore(shortName), "the size of its entry at 14h is invalid" },
        { evsaStore(shortData), "the size of its entry at 14h is invalid" },
        { evsaStore(extendedEntry("", 0x10, 0xFFFFFFF0)), "the size of its entry at 14h is invalid" },
        { evsaStore(guidEntry(), fullSize - 1), "the size of its entry at 14h is invalid" },
        { evsaStore(guidEntry() + "\xED", fullSize + 1), "the size of its entry at 2Ah is invalid" },
        { evsaStore(guidEntry() + dataEntry(""), fullSize + 11), "the size of its entry at 2Ah is invalid" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const UByteArray image = toBytes(nvramVolume(cases[i].data));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(countItems(model, Types::EvsaStore) == 0);
        const std::string text =
            std::string("Phoenix EVSA store candidate at offset 100h can't be parsed: ") + cases[i].reason;
        CHECK(messageCount(parser, text) == 1);
        CHECK(messageLevel(parser, text) == MessageLevels::Error);
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("The entries of a damaged store aren't searched for another one, and what follows them is")
{
    // The header of a store without room for an entry, as the data of a variable and behind the damaged entry
    const std::string inside = evsaStore("", 0).substr(0, sizeof(EVSA_STORE_ENTRY));
    std::string damaged = dataEntry("abc");
    put(damaged, offsetof(EVSA_ENTRY_HEADER, Size), 11, 2);
    const std::string image = nvramVolume(evsaStore(dataEntry(inside) + damaged + inside));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(image)) == U_SUCCESS);
    CHECK(countItems(model, Types::EvsaStore) == 0);
    CHECK(messageCount(parser, "its size 0h is too small") == 1);
    CHECK(messageCount(parser, "Phoenix EVSA store candidate at offset 100h can't be parsed") == 1);
}

TEST_CASE("Data whose first entry has another type, size or signature is no store")
{
    const size_t offsets[] = { offsetof(EVSA_ENTRY_HEADER, Type), offsetof(EVSA_ENTRY_HEADER, Size),
                               offsetof(EVSA_ENTRY_HEADER, Size) + 1, offsetof(EVSA_STORE_ENTRY, Signature) };
    for (size_t i = 0; i < sizeof(offsets) / sizeof(offsets[0]); i++) {
        CAPTURE(i);
        std::string store = evsaStore(guidEntry());
        store[offsets[i]] = (char)(store[offsets[i]] + 1);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(nvramVolume(store))) == U_SUCCESS);
        CHECK(countItems(model, Types::EvsaStore) == 0);
        CHECK(parser.getMessages().empty());
    }
}

TEST_CASE("A copy of the flash map in a variable has its items below the variable")
{
    std::string map(sizeof(PHOENIX_FLASH_MAP_HEADER) + sizeof(PHOENIX_FLASH_MAP_ENTRY), '\0');
    map.replace(0, PHOENIX_FLASH_MAP_SIGNATURE_SIZE, "_FLASH_MAP");
    put(map, offsetof(PHOENIX_FLASH_MAP_HEADER, NumEntries), 1, 2);
    struct VariableData {
        std::string data;
        int rows;
    };
    const VariableData cases[] = {
        { map, 1 },
        { map + std::string(3, '\x11'), 2 },
        { map.substr(0, map.size() - 1), 0 },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const std::string entries = guidEntry() + nameEntry("FlashMap") + dataEntry(cases[i].data);
        const UByteArray image = toBytes(nvramVolume(evsaStore(entries)));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        const UModelIndex store = firstItem(model, Types::EvsaStore);
        REQUIRE(model.rowCount(store) == 4);
        const UModelIndex variable = model.index(2, 0, store);
        REQUIRE(model.rowCount(variable) == cases[i].rows);
        if (cases[i].rows > 0)
            CHECK(model.type(model.index(0, 0, variable)) == Types::PhoenixFlashMapStore);
        if (cases[i].rows > 1)
            CHECK(model.bodySize(model.index(1, 0, variable)) == 3);
        const std::string text =
            "Phoenix SCT flash map in variable data can't be parsed: its 1 entries are larger than the variable";
        CHECK(messageCount(parser, text) == (size_t)(cases[i].rows == 0));
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_SUITE_END();

}
