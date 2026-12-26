/* dell_dvar_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the parser of Dell's stores of variables.
 */

#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffsparser.h"
#include "../../parserinvariants.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "../ami/ami_nvar.h"
#include "../uefi/uefi_file.h"
#include "dell_dvar.h"

namespace {

TEST_SUITE_BEGIN("dell_dvar");

// A stored DVAR entry: all but the GUID, the characters of a name and the data are kept inverted. The name is a
// string, or an ID of one byte given as the string
static std::string dvarEntry(const UINT8 flags, const UINT8 type, const UINT8 namespaceId,
                             const std::string & guid, const std::string & name, const std::string & data)
{
    const UINT8 fields[] = { DVAR_ENTRY_STATE_STORED, flags, type, 7, namespaceId };
    std::string entry;
    for (size_t i = 0; i < sizeof(fields); i++)
        entry += (char)(0xFF - fields[i]);
    entry += guid;
    if (flags & DVAR_ENTRY_FLAG_NAME_STRING)
        entry += (char)(0xFF - name.size()) + name;
    else
        entry += (char)(0xFF - (UINT8)name[0]);
    entry += (char)(0xFF - (UINT8)data.size());
    if (type == DVAR_ENTRY_TYPE_DATA_SIZE_16)
        entry += (char)(0xFF - (UINT8)(data.size() >> 8));
    return entry + data;
}

TEST_CASE("DVAR entries hold their name as an ID or a string, and a string one can have a 16-bit data size")
{
    const std::string guid(16, 'N');
    std::string dvar = std::string("DVAR") + std::string(4, '\0') + std::string(1, '\xFE');
    dvar += dvarEntry(DVAR_ENTRY_FLAG_NAME_STRING + DVAR_ENTRY_FLAG_NAMESPACE_GUID, 0, 2, guid, "TimeZone", "abc");
    dvar += dvarEntry(DVAR_ENTRY_FLAG_NAME_STRING, 0, 2, std::string(), "Timeout", "de");
    dvar += dvarEntry(DVAR_ENTRY_FLAG_NAME_STRING, DVAR_ENTRY_TYPE_DATA_SIZE_16, 2, std::string(), "Boot0000",
                      std::string(0x123, 'f'));
    dvar += dvarEntry(DVAR_ENTRY_FLAG_NAME_STRING, 0, 3, std::string(), "Orphan", "g");
    dvar += dvarEntry(DVAR_ENTRY_FLAG_NAME_ID, 0, 2, std::string(), "\x15", "h");
    dvar += std::string(0x300 - dvar.size(), '\xFF');
    put(dvar, 4, 0xFFFFFFFF - 0x300, 4);
    const UByteArray image = toBytes(ffsVolume(
        std::vector<std::string>(1,
                                 ffsFileWithGuid(std::string(NVRAM_NVAR_STORE_FILE_GUID.constData(), 16),
                                                 EFI_FV_FILETYPE_RAW, std::string(0x100, '\xFF') + dvar))));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex store = firstItem(model, Types::DellDvarStore);
    REQUIRE(model.rowCount(store) == 6);
    const struct {
        UINT8 subtype;
        const char* text;
        int headerSize;
        int bodySize;
    } expected[] = {
        { Subtypes::NamespaceGuidDvarEntry, "TimeZone", 5 + 16 + 9 + 1, 3 },
        { Subtypes::NameStringDvarEntry, "Timeout", 5 + 8 + 1, 2 },
        { Subtypes::NameStringDvarEntry, "Boot0000", 5 + 9 + 2, 0x123 },
        { Subtypes::NameStringDvarEntry, "", 5 + 7 + 1, 1 },
        { Subtypes::NameIdDvarEntry, "15", 5 + 1 + 1, 1 },
    };
    for (int i = 0; i < 5; i++) {
        CAPTURE(i);
        const UModelIndex entry = model.index(i, 0, store);
        CHECK(model.subtype(entry) == expected[i].subtype);
        CHECK(str(model.text(entry)) == expected[i].text);
        CHECK(model.header(entry).size() == expected[i].headerSize);
        CHECK(model.body(entry).size() == expected[i].bodySize);
        const char* expectedName = i == 3 ? "Invalid" : "4E4E4E4E-4E4E-4E4E-4E4E-4E4E4E4E4E4E";
        CHECK(str(model.name(entry)) == expectedName);
    }
    CHECK(str(model.info(model.index(0, 0, store))).find("Name: TimeZone\n") != std::string::npos);
    CHECK(model.type(model.index(5, 0, store)) == Types::FreeSpace);
    CHECK_FALSE(hasMessage(parser, "DVAR entry with unknown"));
    CHECK(messageCount(parser, "variable with invalid namespace GUID") == 1);

    // Labels are words, whatever the fields are called in the structures
    const std::string guidInfo = str(model.info(model.index(0, 0, store)));
    CHECK(guidInfo.find("Namespace ID: 2h\n") != std::string::npos);
    CHECK(guidInfo.find("Namespace GUID: 4E4E4E4E-4E4E-4E4E-4E4E-4E4E4E4E4E4E") != std::string::npos);
    CHECK(str(model.info(model.index(4, 0, store))).find("Name ID: 15h\n") != std::string::npos);
    const std::string volumeInfo = str(model.info(firstItem(model, Types::Volume)));
    CHECK(volumeInfo.find("Zero vector:\n") != std::string::npos);
    CHECK(volumeInfo.find("File system GUID: 8C8CE578-8A3D-4F1C-9935-896185C32DD3") != std::string::npos);
    CHECK(volumeInfo.find("Number of blocks: 1h (1), valid") != std::string::npos);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

// An entry with all of its fields given, in the order they have in the store
static std::string rawEntry(const UINT8 state, const UINT8 flags, const UINT8 type, const std::string & rest)
{
    const UINT8 fields[] = { state, flags, type, 0, 2 };
    std::string entry;
    for (size_t i = 0; i < sizeof(fields); i++)
        entry += (char)(0xFF - fields[i]);
    return entry + rest;
}

// The variable that gives namespace 2 its GUID, with a name ID of 1 and one byte of data
static std::string namespaceEntry()
{
    return rawEntry(DVAR_ENTRY_STATE_STORED, DVAR_ENTRY_FLAG_NAME_ID + DVAR_ENTRY_FLAG_NAMESPACE_GUID, 0,
                    std::string(16, 'N') + "\xFE\xFE" + "n");
}

static std::string dvarStore(const std::string & entries, const UINT32 size)
{
    std::string store = std::string("DVAR") + std::string(4, '\0') + std::string(1, '\xFE') + entries;
    put(store, 4, 0xFFFFFFFF - size, 4);
    if (store.size() < size)
        store.resize(size, '\xFF');
    return store;
}

// The store between two volumes, with bytes behind it that aren't blank
static UByteArray imageWith(const std::string & store)
{
    return toBytes(ffsVolume(std::vector<std::string>())
                   + std::string(0x21, '\x11')
                   + store
                   + std::string(0x40, '\x22')
                   + ffsVolume(std::vector<std::string>(1, ffsFile(0x51, EFI_FV_FILETYPE_RAW, "abc")), 0x1000));
}

TEST_CASE("The type of a DVAR entry says how long its name ID and its data size are")
{
    const struct {
        UINT8 type;
        std::string fields;
        const char* text;
        int dataSize;
    } cases[] = {
        { DVAR_ENTRY_TYPE_NAME_ID_8_DATA_SIZE_8, "\xDC\xFD", "23", 2 },
        { DVAR_ENTRY_TYPE_NAME_ID_16_DATA_SIZE_8, "\xDC\xEE\xFD", "1123", 2 },
        { DVAR_ENTRY_TYPE_NAME_ID_16_DATA_SIZE_16, "\xDC\xEE\xFD\xFE", "1123", 0x102 },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const std::string entry = rawEntry(DVAR_ENTRY_STATE_STORED, DVAR_ENTRY_FLAG_NAME_ID, cases[i].type,
                                           cases[i].fields + std::string(cases[i].dataSize, 'd'));
        const UByteArray image = imageWith(dvarStore(namespaceEntry() + entry, 0x200));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(messageCount(parser, "DVAR") + messageCount(parser, "variable") == 0);
        const UModelIndex store = firstItem(model, Types::DellDvarStore);
        REQUIRE(model.rowCount(store) == 3);
        const UModelIndex index = model.index(1, 0, store);
        CHECK(str(model.text(index)) == cases[i].text);
        CHECK(str(model.info(index)).find("\nName ID: " + std::string(cases[i].text) + "h\n")
              != std::string::npos);
        CHECK(model.body(index).size() == cases[i].dataSize);
        CHECK(model.header(index).size() == (int)(sizeof(DVAR_ENTRY_HEADER) + cases[i].fields.size()));
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("A DVAR entry that isn't stored is invalid, and one with a namespace GUID stays in use")
{
    const UINT8 states[] = { DVAR_ENTRY_STATE_STORING, DVAR_ENTRY_STATE_DELETING, DVAR_ENTRY_STATE_DELETED };
    for (size_t i = 0; i < sizeof(states); i++) {
        CAPTURE(i);
        std::string namespaceInAnyState = namespaceEntry();
        namespaceInAnyState[0] = (char)(0xFF - states[i]);
        const std::string variable =
            rawEntry(states[i], DVAR_ENTRY_FLAG_NAME_ID, 0, "\xDC\xFE" + std::string("d"));
        const std::string stored =
            rawEntry(DVAR_ENTRY_STATE_STORED, DVAR_ENTRY_FLAG_NAME_ID, 0, "\xDB\xFE" + std::string("d"));
        // The entry with the GUID can be behind the variables of its namespace
        const UByteArray image = imageWith(dvarStore(variable + stored + namespaceInAnyState, 0x200));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(messageCount(parser, "DVAR") + messageCount(parser, "variable") == 0);
        const UModelIndex store = firstItem(model, Types::DellDvarStore);
        REQUIRE(model.rowCount(store) == 4);
        const UModelIndex invalid = model.index(0, 0, store);
        CHECK(model.subtype(invalid) == Subtypes::InvalidDvarEntry);
        CHECK(str(model.name(invalid)) == "Invalid");
        CHECK(str(model.text(invalid)).empty());
        CHECK(str(model.info(invalid)).find("Namespace GUID") == std::string::npos);
        const UModelIndex valid = model.index(1, 0, store);
        CHECK(model.subtype(valid) == Subtypes::NameIdDvarEntry);
        CHECK(str(model.name(valid)) == "4E4E4E4E-4E4E-4E4E-4E4E-4E4E4E4E4E4E");
        CHECK(model.subtype(model.index(2, 0, store)) == Subtypes::NamespaceGuidDvarEntry);
        CHECK(str(model.name(model.index(2, 0, store))) == "4E4E4E4E-4E4E-4E4E-4E4E-4E4E4E4E4E4E");
    }
}

TEST_CASE("A DVAR entry whose data is stale is read like any other, and so are the entries behind it")
{
    const UINT8 states[] = { DVAR_ENTRY_STATE_DELETED, DVAR_ENTRY_STATE_STORED };
    for (size_t i = 0; i < sizeof(states); i++) {
        CAPTURE(i);
        const UINT8 flags = DVAR_ENTRY_FLAG_NAME_STRING | DVAR_ENTRY_FLAG_DATA_STALE;
        const std::string flagged = rawEntry(states[i], flags, DVAR_ENTRY_TYPE_DATA_SIZE_16,
                                             "\xFA"
                                             "Setup"
                                             "\xFD\xFE"
                                                 + std::string(0x102, 'd'));
        const std::string behind =
            dvarEntry(DVAR_ENTRY_FLAG_NAME_ID, DVAR_ENTRY_TYPE_NAME_ID_8_DATA_SIZE_8, 2, "", "\x23", "ab");
        const UByteArray image = imageWith(dvarStore(namespaceEntry() + flagged + behind, 0x200));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(messageCount(parser, "DVAR") + messageCount(parser, "variable") == 0);
        const UModelIndex store = firstItem(model, Types::DellDvarStore);
        REQUIRE(model.rowCount(store) == 4);
        const UModelIndex index = model.index(1, 0, store);
        const bool isStored = states[i] == DVAR_ENTRY_STATE_STORED;
        const UINT8 wanted = isStored ? Subtypes::NameStringDvarEntry : Subtypes::InvalidDvarEntry;
        CHECK(model.subtype(index) == wanted);
        CHECK(str(model.info(index)).find("\nFlags: 11h\n") != std::string::npos);
        CHECK(str(model.info(index)).find("\nName: Setup") != std::string::npos);
        CHECK(model.body(index).size() == 0x102);
        CHECK(str(model.text(model.index(2, 0, store))) == "23");
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("The data of a DVAR entry with an ID for a name can be stale too")
{
    const UINT8 flags = DVAR_ENTRY_FLAG_NAME_ID | DVAR_ENTRY_FLAG_DATA_STALE;
    const std::string stale = dvarEntry(flags, DVAR_ENTRY_TYPE_NAME_ID_8_DATA_SIZE_8, 2, "", "\x23", "ab");
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(imageWith(dvarStore(namespaceEntry() + stale, 0x200))) == U_SUCCESS);
    CHECK(messageCount(parser, "DVAR") == 0);
    const UModelIndex index = model.index(1, 0, firstItem(model, Types::DellDvarStore));
    CHECK(model.subtype(index) == Subtypes::NameIdDvarEntry);
    CHECK(str(model.text(index)) == "23");
    CHECK(model.body(index) == toBytes("ab"));
}

TEST_CASE("A deleted DVAR entry needs no namespace, and the first GUID of a namespace counts for its variables")
{
    const std::string deleted =
        rawEntry(DVAR_ENTRY_STATE_DELETED, DVAR_ENTRY_FLAG_NAME_ID, 0, "\xDC\xFE" + std::string("d"));
    const std::string stored =
        rawEntry(DVAR_ENTRY_STATE_STORED, DVAR_ENTRY_FLAG_NAME_ID, 0, "\xDB\xFE" + std::string("d"));
    std::string secondNamespace = namespaceEntry();
    secondNamespace.replace(sizeof(DVAR_ENTRY_HEADER), 16, std::string(16, 'O'));

    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(imageWith(dvarStore(deleted, 0x200))) == U_SUCCESS);
    CHECK(countItems(model, Types::DellDvarEntry) == 1);
    CHECK(messageCount(parser, "variable") == 0);

    TreeModel secondModel;
    FfsParser secondParser(&secondModel);
    const std::string entries = namespaceEntry() + secondNamespace + stored;
    REQUIRE(secondParser.parse(imageWith(dvarStore(entries, 0x200))) == U_SUCCESS);
    const UModelIndex store = firstItem(secondModel, Types::DellDvarStore);
    REQUIRE(secondModel.rowCount(store) == 4);
    CHECK(str(secondModel.name(secondModel.index(0, 0, store))) == "4E4E4E4E-4E4E-4E4E-4E4E-4E4E4E4E4E4E");
    CHECK(str(secondModel.name(secondModel.index(1, 0, store))) == "4F4F4F4F-4F4F-4F4F-4F4F-4F4F4F4F4F4F");
    CHECK(str(secondModel.name(secondModel.index(2, 0, store))) == "4E4E4E4E-4E4E-4E4E-4E4E-4E4E4E4E4E4E");
}

TEST_CASE("An unknown DVAR entry has a message for each unknown field, and the rest of the store is a padding")
{
    const struct {
        UINT8 state;
        UINT8 flags;
        UINT8 type;
        const char* message;
    } cases[] = {
        { 0x02, DVAR_ENTRY_FLAG_NAME_ID, 0, "DVAR entry with unknown state 02" },
        { DVAR_ENTRY_STATE_STORED, 0x03, 0, "DVAR entry with unknown flags 03" },
        { DVAR_ENTRY_STATE_STORED, 0x00, 0, "DVAR entry with unknown flags 00" },
        { DVAR_ENTRY_STATE_STORED, 0x0A, 0, "DVAR entry with unknown flags 0A" },
        // The flag for stale data alone names no kind of name
        { DVAR_ENTRY_STATE_STORED, DVAR_ENTRY_FLAG_DATA_STALE, 0, "DVAR entry with unknown flags 10" },
        { DVAR_ENTRY_STATE_STORED, 0x13, 0, "DVAR entry with unknown flags 13" },
        { DVAR_ENTRY_STATE_STORED, 0x22, 0, "DVAR entry with unknown flags 22" },
        { DVAR_ENTRY_STATE_STORED, DVAR_ENTRY_FLAG_NAME_ID, 0x02, "DVAR entry with unknown type 02" },
        // A data size of 16 bits comes with a string, or with a name ID of 16 bits
        { DVAR_ENTRY_STATE_STORED, DVAR_ENTRY_FLAG_NAME_ID, 0x01, "DVAR entry with unknown type 01" },
        { DVAR_ENTRY_STATE_STORED, DVAR_ENTRY_FLAG_NAME_STRING, 0x04, "DVAR entry with unknown type 04" },
        { DVAR_ENTRY_STATE_STORED, DVAR_ENTRY_FLAG_NAME_STRING, 0x05, "DVAR entry with unknown type 05" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const std::string unknown = rawEntry(cases[i].state, cases[i].flags, cases[i].type,
                                             "\xFE\xFE"
                                             "d");
        const std::string known = namespaceEntry();
        const UByteArray image = imageWith(dvarStore(known + unknown + known, 0x200));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(messageCount(parser, "DVAR") == 1);
        CHECK(messageCount(parser, cases[i].message) == 1);
        CHECK(messageLevel(parser, cases[i].message) == MessageLevels::Warning);
        const UModelIndex store = firstItem(model, Types::DellDvarStore);
        REQUIRE(model.rowCount(store) == 2);
        CHECK(model.type(model.index(1, 0, store)) == Types::Padding);
        CHECK(model.fullSize(model.index(1, 0, store)) == 0x200 - sizeof(DVAR_STORE_HEADER) - known.size());
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("A DVAR entry that runs past the end of its store has a message, and the entries before it are kept")
{
    const std::string known = namespaceEntry();
    const std::string variable =
        rawEntry(DVAR_ENTRY_STATE_STORED, DVAR_ENTRY_FLAG_NAME_STRING, DVAR_ENTRY_TYPE_DATA_SIZE_16,
                 "\xFB"
                 "Boot"
                 "\xF7\xFF"
                 "datadata");
    const UINT32 fullSize = (UINT32)(sizeof(DVAR_STORE_HEADER) + known.size() + variable.size());
    for (UINT32 cut = 0; cut < variable.size(); cut++) {
        CAPTURE(cut);
        const std::string store = dvarStore(known + variable, fullSize - cut).substr(0, fullSize - cut);
        const UByteArray image = imageWith(store);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        const UModelIndex index = firstItem(model, Types::DellDvarStore);
        REQUIRE(index.isValid());
        CHECK(model.fullSize(index) == store.size());
        REQUIRE(model.rowCount(index) == 2);
        const std::string text = str(usprintf("DVAR entry at offset %Xh doesn't fit in its store",
                                              (UINT32)(sizeof(DVAR_STORE_HEADER) + known.size())));
        CHECK(messageCount(parser, text) == (size_t)(cut > 0));
        CHECK(messageCount(parser, "DVAR") == (size_t)(cut > 0));
        if (cut > 0)
            CHECK(messageLevel(parser, text) == MessageLevels::Error);
        const UINT8 lastType = cut > 0 ? Types::Padding : Types::DellDvarEntry;
        CHECK(model.type(model.index(1, 0, index)) == lastType);
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("The info of a DVAR store tells its state")
{
    const struct {
        UINT8 state;
        const char* line;
    } cases[] = {
        { DVAR_STORE_STATE_ERASED, "State: 80h (erased)" },
        { DVAR_STORE_STATE_ACTIVATING, "State: 81h (becoming active)" },
        { DVAR_STORE_STATE_ACTIVE, "State: 83h (active)" },
        { DVAR_STORE_STATE_DEACTIVATING, "State: 87h (becoming inactive)" },
        { DVAR_STORE_STATE_INACTIVE, "State: 8Fh (inactive)" },
        { 0x01, "State: 01h (unknown)" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string store = dvarStore(namespaceEntry(), 0x200);
        store[offsetof(DVAR_STORE_HEADER, StateC)] = (char)~cases[i].state;
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(imageWith(store)) == U_SUCCESS);
        CHECK(str(model.info(firstItem(model, Types::DellDvarStore))).find(cases[i].line) != std::string::npos);
    }
}

TEST_CASE("The info of a DVAR entry names its attributes")
{
    const struct {
        UINT8 attributes;
        const char* lines;
    } cases[] = {
        { 0x07, "\nAttributes: 07h (NonVolatile, BootService, Runtime)\n" },
        { 0x23, "\nAttributes: 23h\n  NonVolatile\n  BootService\n  TimeBasedAuthWrite\n" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string entry = dvarEntry(DVAR_ENTRY_FLAG_NAME_ID, 0, 2, "", "\x23", "ab");
        entry[offsetof(DVAR_ENTRY_HEADER, AttributesC)] = (char)~cases[i].attributes;
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(imageWith(dvarStore(namespaceEntry() + entry, 0x200))) == U_SUCCESS);
        const UModelIndex store = firstItem(model, Types::DellDvarStore);
        CHECK(str(model.info(model.index(1, 0, store))).find(cases[i].lines) != std::string::npos);
    }
}

TEST_CASE("Some name IDs of DVAR entries have a name, which depends on the GUID of the namespace")
{
    static const std::string SYSTEM("\xE0\xCE\x7A\x41\xA9\x6F\x82\x4A\x99\xD7\xF9\xB1\xDD\x27\x1E\x48", 16);
    static const std::string DATES("\xF7\xC6\x46\x97\xD6\x68\xE7\x49\xB1\x01\xD0\x28\x4F\x2D\xC8\xB5", 16);
    const struct {
        std::string guid;
        UINT16 nameId;
        const char* text;
    } cases[] = {
        { SYSTEM, 0x79, "79 (LCD brightness)" },
        { SYSTEM, 0x445, "445 (AC recovery)" },
        { SYSTEM, 0x446, "446" },
        { SYSTEM, 0xE30, "E30 (product name)" },
        { SYSTEM, 0xC6AC, "C6AC (start the data wipe)" },
        { SYSTEM, 0xFFFE, "FFFE" },
        { DATES, 0x2502, "2502 (manufacturing date)" },
        { DATES, 0x2503, "2503 (date of the first power-on)" },
        { DATES, 0xE30, "E30" },
        { SYSTEM, 0x2502, "2502" },
        { std::string(16, 'N'), 0xE30, "E30" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string nameId(2, '\0');
        put(nameId, 0, 0xFFFF - cases[i].nameId, 2);
        const std::string rest = nameId + "\xFE" + "d";
        const std::string named = rawEntry(DVAR_ENTRY_STATE_STORED, DVAR_ENTRY_FLAG_NAME_ID,
                                           DVAR_ENTRY_TYPE_NAME_ID_16_DATA_SIZE_8, rest);
        const std::string deleted = rawEntry(DVAR_ENTRY_STATE_DELETED, DVAR_ENTRY_FLAG_NAME_ID,
                                             DVAR_ENTRY_TYPE_NAME_ID_16_DATA_SIZE_8, rest);
        std::string space = namespaceEntry();
        space.replace(sizeof(DVAR_ENTRY_HEADER), cases[i].guid.size(), cases[i].guid);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(imageWith(dvarStore(space + named + deleted, 0x200))) == U_SUCCESS);
        const UModelIndex store = firstItem(model, Types::DellDvarStore);
        REQUIRE(model.rowCount(store) == 4);
        CHECK(str(model.text(model.index(1, 0, store))) == cases[i].text);
        const std::string digits = str(usprintf("%X", cases[i].nameId));
        const std::string line = "Name ID: " + digits + "h" + std::string(cases[i].text).substr(digits.size());
        CHECK(str(model.info(model.index(1, 0, store))).find(line) != std::string::npos);
        CHECK(str(model.text(model.index(2, 0, store))).empty());
    }
}

TEST_CASE("Every known DVAR variable is found by its ID, and its name fits in the info")
{
    EFI_GUID system;
    const std::string guid("\xE0\xCE\x7A\x41\xA9\x6F\x82\x4A\x99\xD7\xF9\xB1\xDD\x27\x1E\x48", 16);
    memcpy(&system, guid.data(), sizeof(system));
    // A table that isn't in the order of the IDs would lose names
    size_t count = 0;
    for (UINT32 nameId = 0; nameId <= 0xFFFF; nameId++) {
        const std::string name = dellDvarName(system, nameId);
        CAPTURE(nameId);
        CHECK(name.size() <= 40);
        if (!name.empty())
            count++;
    }
    CHECK(count == 476);
}

TEST_CASE("The DVAR signature alone is no store")
{
    const std::string known = namespaceEntry();
    std::string store = dvarStore(known, 0x200);
    SUBCASE("A size smaller than the header")
    {
        put(store, 4, 0xFFFFFFFF - 8, 4);
    }
    SUBCASE("A size larger than the rest of the image")
    {
        put(store, 4, 0xFFFFFFFF - 0x10000, 4);
    }
    SUBCASE("A first entry that doesn't fit")
    {
        store = dvarStore(known, 0x1B).substr(0, 0x1B);
    }
    const UByteArray image = imageWith(store);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(countItems(model, Types::DellDvarStore) == 0);
    CHECK(messageCount(parser, "DVAR") + messageCount(parser, "variable") == 0);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("What follows the entries of a DVAR store is free space only when it is blank")
{
    const std::string known = namespaceEntry();
    const UINT32 restOffset = (UINT32)(sizeof(DVAR_STORE_HEADER) + known.size());
    const struct {
        std::string rest;
        UINT8 type;
    } cases[] = {
        { std::string(0x20, '\xFF'), Types::FreeSpace },
        { std::string(0x1F, '\xFF') + "x", Types::Padding },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const UByteArray image = imageWith(dvarStore(known + cases[i].rest, restOffset + 0x20));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        const UModelIndex store = firstItem(model, Types::DellDvarStore);
        REQUIRE(model.rowCount(store) == 2);
        const UModelIndex rest = model.index(1, 0, store);
        CHECK(model.type(rest) == cases[i].type);
        CHECK(model.offset(rest) == restOffset);
        CHECK(model.fullSize(rest) == 0x20);
        CHECK(ParserInvariants(&model).verify(image).empty());
    }

    // A store of the header alone
    const UByteArray image = imageWith(dvarStore(std::string(), sizeof(DVAR_STORE_HEADER)));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(model.rowCount(firstItem(model, Types::DellDvarStore)) == 0);
    CHECK(countItems(model, Types::DellDvarStore) == 1);
}

TEST_SUITE_END();

}
