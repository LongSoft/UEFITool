/* uefi_pcd_database_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the parser of NSDB stores.
 The tests of the parser of EDK2's databases of platform settings.
 */

#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffs.h"
#include "../../ffsparser.h"
#include "../../parserinvariants.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "uefi_pcd_database.h"

TEST_SUITE_BEGIN("uefi_pcd_database");

// The upper bits of a token's entry, as they stand in a database
static const UINT32 booleanValue = 0x01100000;
static const UINT32 uint16Value = 0x02000000;
static const UINT32 uint32Value = 0x04000000;
static const UINT32 dataToken = 0x10000000;
static const UINT32 vpdToken = 0x42000000;
static const UINT32 variableToken = 0x81000000;
static const UINT32 variableDataToken = 0x90000000;

struct TestToken {
    UINT32 publicNumber; // 0 for none
    UINT32 entry;
    std::string data; // Its value, empty for one that isn't stored
};

static std::string number(const UINT64 value, const size_t size)
{
    std::string bytes(size, '\0');
    put(bytes, 0, value, size);
    return bytes;
}

static const size_t startSize = 0x18; // Signature, version and length

// The offset of the sizes and offsets that all versions have, and the size of the whole header
static size_t tablesOffset(const UINT32 version)
{
    if (version < 6)
        return startSize;
    return version == 6 ? 0x20 : 0x24;
}

static size_t headerSize(const UINT32 version)
{
    if (version < 6)
        return 0x40;
    return version == 6 ? 0x48 : 0x50;
}

// A database with the tables in the order of version 7. Its strings begin with "Boot" in UTF-16, the name of the
// variable of all its variable tokens, which lie at 8 in it. The numbers of its public tokens count from the given
// one, and the differences of other SKUs go behind the rest
static std::string pcdDatabase(const UINT32 version, const UINT32 firstToken,
                               const std::vector<TestToken> & tokens,
                               const std::string & differences = std::string())
{
    std::string map;
    for (size_t i = 0; i < tokens.size(); i++) {
        if (tokens[i].publicNumber != 0)
            map += number(tokens[i].publicNumber, 4) + number(firstToken + i, 2) + number(1, 2);
    }
    const size_t skuSize = version < 6 ? 1 : 8;
    const size_t skuOffset = headerSize(version);
    const size_t mapOffset = skuOffset + 16;
    const size_t localOffset = mapOffset + map.size();
    const size_t guidOffset = localOffset + 4 * tokens.size();
    const size_t stringOffset = guidOffset + 2 * sizeof(EFI_GUID);

    std::string strings("B\0o\0o\0t\0\0\0", 10);
    std::string sizes;
    for (size_t i = 0; i < tokens.size(); i++) {
        if ((tokens[i].entry & 0x0F000000) == 0) {
            strings += tokens[i].data;
            sizes += number(tokens[i].data.size() + 4, 2) + number(tokens[i].data.size(), 2);
        }
    }
    strings += std::string(4, '\0');
    const size_t sizeOffset = stringOffset + strings.size();
    const size_t valueOffset = sizeOffset + sizes.size();

    std::string values;
    std::string locals;
    size_t stringPlace = 10;
    std::vector<size_t> notStored;
    for (size_t i = 0; i < tokens.size(); i++) {
        const TestToken & token = tokens[i];
        const UINT32 kind = token.entry >> 28;
        const size_t place = valueOffset + values.size();
        if (kind == 0 && token.data.empty())
            notStored.push_back(i);
        locals += number(token.entry | place, 4);
        std::string stored = token.data;
        if ((token.entry & 0x0F000000) == 0) {
            stored = number(stringPlace, 4);
            stringPlace += token.data.size();
        }
        if (kind >= 8) {
            const size_t head = version == 4 ? 12 : 20;
            values += number(0, 4) + number(place + head, 4) + number(0, 2) + number(8, 2);
            if (version != 4)
                values += number(3, 4) + std::string(4, '\0');
        }
        values += stored;
    }
    const size_t length = valueOffset + values.size();
    for (size_t i = 0; i < notStored.size(); i++)
        put(locals, 4 * notStored[i], tokens[notStored[i]].entry | (length + 4 * i), 4);

    std::string header = bytesOfHex("3C197D3C2C68144CA68F552DEA4F437E");
    header += number(version, 4) + number(length, 4);
    if (version >= 6)
        header += number(0, 8);
    if (version >= 7)
        header += number(length + differences.size(), 4);
    header += number(4 * notStored.size(), 4) + number(localOffset, 4) + number(mapOffset, 4);
    header += number(guidOffset, 4) + number(stringOffset, 4) + number(sizeOffset, 4) + number(skuOffset, 4);
    header += number(0, 4) + number(tokens.size(), 2) + number(map.size() / 8, 2) + number(2, 2);
    header.resize(headerSize(version), '\0');
    std::string skus = number(1, skuSize) + number(0, skuSize);
    skus.resize(16, '\0');
    const std::string guids = std::string(16, '\x22') + std::string(16, '\x11');
    return header + skus + map + locals + guids + strings + sizes + values + differences;
}

static const UINT8 peiFile = EFI_FV_FILETYPE_PEIM;
static const UINT8 dxeFile = EFI_FV_FILETYPE_DRIVER;

static std::string databaseFile(const UINT8 guidByte, const UINT8 fileType, const std::string & database)
{
    return ffsFile(guidByte, fileType, ffsSection(EFI_SECTION_RAW, database));
}

static UByteArray imageOf(const std::string & file, const std::string & file2 = std::string())
{
    std::vector<std::string> files(1, file);
    if (!file2.empty())
        files.push_back(file2);
    return toBytes(ffsVolume(files));
}

static std::vector<TestToken> oneOfEachKind()
{
    const std::vector<TestToken> tokens = {
        { 0x10001, booleanValue, number(1, 1) },
        { 0, uint16Value, number(0xAAAA, 2) },
        { 0x10002, uint16Value, number(0x1234, 2) },
        { 0x10003, dataToken, std::string("Lab\0", 4) },
        { 0x10004, dataToken, std::string("L\0a\0b\0\0\0", 8) },
        { 0x10005, dataToken, std::string("\x01\x02\xFE", 3) },
        { 0x10006, vpdToken, number(0x345678, 4) },
        { 0x10007, variableToken, number(5, 1) },
        { 0x10008, variableDataToken, std::string("\x0A\x0B", 2) },
        { 0x10009, uint32Value, std::string() },
    };
    return tokens;
}

static std::string infoOf(const TreeModel & model, const UModelIndex & database, const int row)
{
    return str(model.info(model.index(row, 0, database)));
}

static bool holds(const std::string & text, const std::string & part)
{
    return text.find(part) != std::string::npos;
}

TEST_CASE("A PCD database shows its public tokens with their values")
{
    const UINT32 versions[] = { 4, 5, 6, 7 };
    for (size_t i = 0; i < 4; i++) {
        CAPTURE(versions[i]);
        const std::string bytes = pcdDatabase(versions[i], 1, oneOfEachKind());
        const UByteArray image = imageOf(databaseFile(0x31, peiFile, bytes));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        const UModelIndex database = firstItem(model, Types::PcdDatabase);
        REQUIRE(database.isValid());
        CHECK(str(model.name(database)) == "PCD database");
        CHECK(str(model.text(database)).empty());
        CHECK_FALSE(model.fixed(database));
        CHECK_FALSE(model.fixed(firstItem(model, Types::File)));
        // The map of public tokens is the body, everything around it belongs to the header and the tail
        CHECK(model.headerSize(database) == headerSize(versions[i]) + 16);
        CHECK(model.bodySize(database) == 9 * 8);
        CHECK(model.headerSize(database) + model.bodySize(database) + model.tailSize(database) == bytes.size());
        const std::string info = str(model.info(database));
        CHECK(holds(info, "\nVersion: " + std::to_string(versions[i]) + "\n"));
        CHECK(holds(info, "\nSKUs: 1\n"));
        CHECK(holds(info, "\nTokens: 10\n"));
        CHECK(holds(info, "\nPublic tokens: 9\n"));
        CHECK(holds(info, "\nValues not stored: 4h (4)"));
        CHECK(holds(info, "\nFirst token: 1"));

        REQUIRE(model.rowCount(database) == 9);
        const UModelIndex boolean = model.index(0, 0, database);
        CHECK(model.type(boolean) == Types::PcdToken);
        CHECK(model.subtype(boolean) == Subtypes::ValuePcdToken);
        CHECK(str(model.name(boolean)) == "11111111-1111-1111-1111-111111111111");
        CHECK(str(model.text(boolean)) == "10001h");
        CHECK(model.headerSize(boolean) == 8);
        CHECK(holds(infoOf(model, database, 0), "\nToken space: 11111111-1111-1111-1111-111111111111\n"));
        CHECK(holds(infoOf(model, database, 0), "\nToken number: 10001h\n"));
        CHECK(holds(infoOf(model, database, 0), "\nLocal token: 1\nData type: BOOLEAN\nValue: 1h"));
        CHECK(holds(infoOf(model, database, 1), "\nLocal token: 3\nData type: UINT16\nValue: 1234h"));

        CHECK(model.subtype(model.index(2, 0, database)) == Subtypes::DataPcdToken);
        CHECK(holds(infoOf(model, database, 2), "\nMax size: 8h (8)\nData size: 4h (4)\nText: Lab"));
        CHECK(holds(infoOf(model, database, 3), "\nMax size: Ch (12)\nData size: 8h (8)\nText: Lab"));
        CHECK(holds(infoOf(model, database, 4), "\nMax size: 7h (7)\nData size: 3h (3)\nData: 0102FE"));

        CHECK(model.subtype(model.index(5, 0, database)) == Subtypes::VpdPcdToken);
        CHECK(holds(infoOf(model, database, 5), "\nData type: UINT16\nVPD offset: 345678h"));

        CHECK(model.subtype(model.index(6, 0, database)) == Subtypes::VariablePcdToken);
        const std::string variable = infoOf(model, database, 6);
        CHECK(holds(variable, "\nVariable name: Boot\nVariable GUID: 22222222-2222-2222-2222-222222222222\n"));
        CHECK(holds(variable, "\nVariable offset: 8h\n"));
        CHECK(holds(variable, "\nAttributes: ") == (versions[i] != 4));
        CHECK(holds(variable, "\nDefault value: 5h"));
        CHECK(holds(infoOf(model, database, 7), "\nDefault data: 0A0B"));

        CHECK(model.subtype(model.index(8, 0, database)) == Subtypes::ValuePcdToken);
        CHECK(holds(infoOf(model, database, 8), "\nData type: UINT32\nValue: 0h (not stored)"));
        CHECK_FALSE(hasMessage(parser, "PCD"));
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("A public token that EDK2 names shows the name, when its data type is the one EDK2 declares")
{
    const std::vector<TestToken> tokens = {
        { 0x30006, 0x08000000, number(0xFF000000, 8) }, // PcdVpdBaseAddress64, a UINT64
        { 0x30004, uint16Value, number(1, 2) },         // PcdSetNvStoreDefaultId, a UINT16
        { 0x30005, dataToken, std::string("\x01", 1) }, // PcdNvStoreDefaultValueBuffer, any data
        { 0x1006B, booleanValue, number(1, 1) },        // A number without a name
        { 0x30006, uint32Value, number(1, 4) },         // Declared with another type
    };
    const char* names[] = { "PcdVpdBaseAddress64", "PcdSetNvStoreDefaultId", "PcdNvStoreDefaultValueBuffer", "",
                            "" };
    std::string database = pcdDatabase(7, 1, tokens);
    // The token space is the second GUID of the table, with 16 times the same byte
    const size_t space = database.find(std::string(16, '\x11'));
    REQUIRE(space != std::string::npos);
    const std::string otherSpace = database;
    database.replace(space, 16, bytesOfHex("49F0AFA1EBFD2A44B32013AB4CB72BBC"));
    for (int i = 0; i < 2; i++) {
        CAPTURE(i);
        TreeModel model;
        FfsParser parser(&model);
        const std::string & tested = i == 0 ? database : otherSpace;
        REQUIRE(parser.parse(imageOf(databaseFile(0x31, peiFile, tested))) == U_SUCCESS);
        const UModelIndex item = firstItem(model, Types::PcdDatabase);
        REQUIRE(model.rowCount(item) == 5);
        for (int row = 0; row < 5; row++) {
            CAPTURE(row);
            const std::string name = str(model.name(model.index(row, 0, item)));
            const bool isNamed = i == 0 && names[row][0] != '\0';
            CHECK(holds(infoOf(model, item, row), "\nToken name: ") == isNamed);
            if (isNamed) {
                CHECK(name == names[row]);
                CHECK(holds(infoOf(model, item, row), std::string("\nToken name: ") + names[row] + "\n"));
            }
            else {
                CHECK(name.size() == 36); // The GUID of the token space
            }
        }
    }
}

static std::vector<TestToken> someValues(const size_t count, const size_t publicFrom)
{
    std::vector<TestToken> tokens;
    for (size_t i = 0; i < count; i++) {
        const UINT32 publicNumber = i < publicFrom ? 0 : 0x500 + (UINT32)i;
        const TestToken token = { publicNumber, uint16Value, number(0x100 + i, 2) };
        tokens.push_back(token);
    }
    return tokens;
}

TEST_CASE("The tokens of the DXE database count on from those of the PEI database")
{
    const std::string dxe = databaseFile(0x32, dxeFile, pcdDatabase(7, 4, someValues(6, 4)));
    // Either one can come first in the image, and the one of PEI can be without public tokens
    for (int i = 0; i < 4; i++) {
        CAPTURE(i);
        const size_t publicFrom = i < 2 ? 0 : 3;
        const std::string pei = databaseFile(0x31, peiFile, pcdDatabase(7, 1, someValues(3, publicFrom)));
        const bool isPeiFirst = i % 2 == 0;
        const UByteArray image = isPeiFirst ? imageOf(pei, dxe) : imageOf(dxe, pei);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        const UModelIndex file = model.index((int)isPeiFirst, 0, firstItem(model, Types::Volume));
        const UModelIndex database = firstItem(model, Types::PcdDatabase, file);
        REQUIRE(model.rowCount(database) == 2);
        CHECK(holds(str(model.info(database)), "\nFirst token: 4"));
        CHECK(holds(infoOf(model, database, 0), "\nLocal token: 8\nData type: UINT16\nValue: 104h"));
        CHECK(holds(infoOf(model, database, 1), "\nLocal token: 9\nData type: UINT16\nValue: 105h"));
        CHECK_FALSE(hasMessage(parser, "PCD"));
    }
}

TEST_CASE("A copy of the PEI database in a raw file is known by the GUID of the file")
{
    const std::string section = ffsSection(EFI_SECTION_RAW, pcdDatabase(7, 1, someValues(5, 3)));
    const struct {
        std::string guid;
        const char* firstToken;
    } cases[] = {
        { bytesOfHex("4FDA3A9B56AE244C8DEAF03B7558AE50"), "1" },
        { std::string(16, '\x31'), "not known, no PEI database fits" },
    };
    for (size_t i = 0; i < 2; i++) {
        CAPTURE(i);
        TreeModel model;
        FfsParser parser(&model);
        const UByteArray image = imageOf(ffsFileWithGuid(cases[i].guid, EFI_FV_FILETYPE_FREEFORM, section));
        REQUIRE(parser.parse(image) == U_SUCCESS);
        const std::string info = str(model.info(firstItem(model, Types::PcdDatabase)));
        CHECK(holds(info, std::string("\nFirst token: ") + cases[i].firstToken));
    }
}

TEST_CASE("The tokens of a PEI database always count from 1, also when the first ones aren't public")
{
    const UINT8 fileTypes[] = { EFI_FV_FILETYPE_PEIM, EFI_FV_FILETYPE_COMBINED_PEIM_DRIVER };
    for (size_t i = 0; i < 2; i++) {
        CAPTURE(i);
        TreeModel model;
        FfsParser parser(&model);
        const std::string database = pcdDatabase(7, 1, someValues(5, 2));
        REQUIRE(parser.parse(imageOf(databaseFile(0x31, fileTypes[i], database))) == U_SUCCESS);
        const UModelIndex item = firstItem(model, Types::PcdDatabase);
        REQUIRE(model.rowCount(item) == 3);
        CHECK(holds(str(model.info(item)), "\nFirst token: 1"));
        CHECK(holds(infoOf(model, item, 0), "\nLocal token: 3\nData type: UINT16\nValue: 102h"));
    }
}

TEST_CASE("The number of SKUs has 8 bits before version 6 of the PCD database, and 64 since")
{
    for (UINT32 version = 5; version <= 6; version++) {
        CAPTURE(version);
        std::string database = pcdDatabase(version, 1, someValues(1, 0));
        put(database, headerSize(version), 0x112, 2);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(imageOf(databaseFile(0x31, peiFile, database))) == U_SUCCESS);
        const std::string expected = version == 5 ? "\nSKUs: 18\n" : "\nSKUs: 274\n";
        CHECK(holds(str(model.info(firstItem(model, Types::PcdDatabase))), expected));
    }
}

TEST_CASE("A DXE database whose numbers only fit from 1 on needs no PEI database")
{
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(imageOf(databaseFile(0x32, dxeFile, pcdDatabase(7, 1, someValues(3, 0))))) == U_SUCCESS);
    const UModelIndex database = firstItem(model, Types::PcdDatabase);
    REQUIRE(model.rowCount(database) == 3);
    CHECK(holds(str(model.info(database)), "\nFirst token: 1"));
    CHECK(holds(infoOf(model, database, 2), "\nValue: 102h"));
}

TEST_CASE("The values of a DXE database aren't guessed when the number of its first token isn't known")
{
    const std::string dxe = databaseFile(0x32, dxeFile, pcdDatabase(7, 4, someValues(6, 4)));
    std::string expected;
    UByteArray image;
    SUBCASE("No PEI database")
    {
        image = imageOf(dxe);
        expected = "\nFirst token: not known, no PEI database fits";
    }
    SUBCASE("The numbers are below those behind the PEI database")
    {
        image = imageOf(dxe, databaseFile(0x31, peiFile, pcdDatabase(7, 1, someValues(9, 9))));
        expected = "\nFirst token: not known, no PEI database fits";
    }
    SUBCASE("Two PEI databases fit")
    {
        std::vector<std::string> files(1, dxe);
        files.push_back(databaseFile(0x31, peiFile, pcdDatabase(7, 1, someValues(3, 0))));
        files.push_back(databaseFile(0x33, peiFile, pcdDatabase(7, 1, someValues(5, 0))));
        image = toBytes(ffsVolume(files));
        expected = "\nFirst token: not known, several PEI databases fit";
    }
    CAPTURE(expected);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex database = firstItem(model, Types::PcdDatabase);
    CHECK(holds(str(model.info(database)), expected));
    REQUIRE(model.rowCount(database) == 2);
    const UModelIndex token = model.index(0, 0, database);
    CHECK(model.subtype(token) == Subtypes::UnknownPcdToken);
    CHECK(str(model.text(token)) == "504h");
    CHECK(holds(infoOf(model, database, 0), "\nLocal token: 8"));
    CHECK_FALSE(holds(infoOf(model, database, 0), "Value"));
    CHECK_FALSE(hasMessage(parser, "PCD"));
}

// What a SKU changes: an offset in the database and its new byte, for each change
static std::string skuDifferences(const UINT64 sku, const std::vector<std::pair<UINT32, UINT8>> & changes)
{
    std::string entry = number(sku, 8) + number(0, 8) + number(20 + 4 * changes.size(), 4);
    for (size_t i = 0; i < changes.size(); i++)
        entry += number(changes[i].first, 3) + number(changes[i].second, 1);
    entry.resize((entry.size() + 7) & ~(size_t)7, '\0');
    return entry;
}

TEST_CASE("A PCD database shows how many SKUs have differences, and for how many a VPD offset is another one")
{
    const std::vector<TestToken> tokens = {
        { 0x601, vpdToken, number(0x1000, 4) },
        { 0x602, vpdToken, number(0x2000, 4) },
        { 0x603, vpdToken, number(0x3000, 4) },
    };
    // The length has to be a multiple of 8, as the entries of the SKUs start at such offsets
    std::string plain = pcdDatabase(7, 1, tokens);
    REQUIRE(plain.size() % 4 == 2);
    std::vector<TestToken> aligned = tokens;
    const size_t fillerSize = plain.size() % 8 == 2 ? 2 : 6;
    const TestToken filler = { 0, uint16Value, std::string(fillerSize, '\0') };
    aligned.push_back(filler);
    plain = pcdDatabase(7, 1, aligned);
    REQUIRE(plain.size() % 8 == 0);
    const UINT32 first = (UINT32)plain.find(number(0x1000, 4) + number(0x2000, 4));
    REQUIRE(first < plain.size());

    // The changes don't have to be in the order of their places
    std::string differences = skuDifferences(2, { { first + 4, 0x10 }, { first + 1, 0x11 }, { first, 0x10 } });
    differences += skuDifferences(5, std::vector<std::pair<UINT32, UINT8>>());
    differences += skuDifferences(3, { { first + 3, 0x01 } });
    std::string database = pcdDatabase(7, 1, aligned, differences);

    TreeModel model;
    FfsParser parser(&model);
    SUBCASE("The entries end with the database")
    {
        REQUIRE(parser.parse(imageOf(databaseFile(0x31, peiFile, database))) == U_SUCCESS);
        const UModelIndex item = firstItem(model, Types::PcdDatabase);
        CHECK(holds(str(model.info(item)), "\nOther SKUs: 3, 2 with differences"));
        CHECK(holds(infoOf(model, item, 0), "\nVPD offset: 1000h\nSKUs with another offset: 2"));
        CHECK(holds(infoOf(model, item, 1), "\nVPD offset: 2000h\nSKUs with another offset: 1"));
        CHECK_FALSE(holds(infoOf(model, item, 2), "SKUs with another offset"));
        CHECK_FALSE(hasMessage(parser, "PCD"));
    }
    SUBCASE("An entry is longer than the database")
    {
        put(database, plain.size() + 32 + 16, 0x1000, 4);
        REQUIRE(parser.parse(imageOf(databaseFile(0x31, peiFile, database))) == U_SUCCESS);
        CHECK(messageLevel(parser, "SKU differences of the PCD database at") == MessageLevels::Error);
        CHECK(model.rowCount(firstItem(model, Types::PcdDatabase)) == 3);
    }
    SUBCASE("An entry is shorter than its header")
    {
        put(database, plain.size() + 32 + 16, 8, 4);
        REQUIRE(parser.parse(imageOf(databaseFile(0x31, peiFile, database))) == U_SUCCESS);
        CHECK(messageLevel(parser, "SKU differences of the PCD database at") == MessageLevels::Error);
    }
}

TEST_CASE("A PCD database whose tables don't fit in it has no tokens")
{
    // The tables in the order of the header, each as a UINT32 offset from 4 on
    const char* names[] = { "Token table",  "Map of public tokens", "GUID table",
                            "String table", "Size table",           "SKU table" };
    for (size_t i = 0; i < 6; i++) {
        CAPTURE(names[i]);
        std::string database = pcdDatabase(7, 1, oneOfEachKind());
        put(database, tablesOffset(7) + 4 + 4 * i, database.size() + 1, 4);
        const UByteArray image = imageOf(databaseFile(0x31, peiFile, database));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        const UModelIndex item = firstItem(model, Types::PcdDatabase);
        REQUIRE(item.isValid());
        CHECK(model.rowCount(item) == 0);
        CHECK(messageLevel(parser, std::string(names[i]) + " of the PCD database doesn't fit in it")
              == MessageLevels::Error);
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("A map of public tokens inside of the header is none")
{
    std::string database = pcdDatabase(7, 1, oneOfEachKind());
    put(database, tablesOffset(7) + 8, 0x10, 4);
    const UByteArray image = imageOf(databaseFile(0x31, peiFile, database));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(model.rowCount(firstItem(model, Types::PcdDatabase)) == 0);
    CHECK(hasMessage(parser, "Map of public tokens of the PCD database doesn't fit in it"));
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("Tokens that lead out of a PCD database are counted in one message")
{
    const std::vector<TestToken> tokens = {
        { 0x701, dataToken, std::string("Lab\0", 4) },
        { 0x702, uint32Value, number(2, 4) },
        { 0x703, variableDataToken, std::string("Lab\0", 4) },
    };
    // The differences of a SKU behind the database belong to none of its tokens
    std::string database = pcdDatabase(7, 1, tokens);
    const UINT32 length = (UINT32)database.size();
    const std::string differences = skuDifferences(2, { { 0x60, 1 }, { 0x61, 1 }, { 0x62, 1 } });
    database = pcdDatabase(7, 1, tokens, differences);
    const size_t map = headerSize(7) + 16;
    const size_t locals = map + 3 * 8;
    const size_t sizes = locals + 3 * 4 + 2 * sizeof(EFI_GUID) + 10 + 8 + 4;
    const size_t values = sizes + 2 * 4;
    const size_t variable = values + 4 + 4;
    REQUIRE(database.substr(sizes, 4) == std::string("\x08\0\x04\0", 4));
    REQUIRE(length == variable + sizeof(PCD_VARIABLE) + sizeof(PCD_VARIABLE_ATTRIBUTES) + 4);
    SUBCASE("The places are behind the database")
    {
        put(database, locals, dataToken | length, 4);
        put(database, locals + 8, variableDataToken | (length + 4), 4);
    }
    SUBCASE("The places are behind all values that aren't stored")
    {
        put(database, tablesOffset(7), 4, 4);
        put(database, locals, uint32Value | (length + 1), 4);
        put(database, locals + 8, uint32Value | (length + 0x100), 4);
    }
    SUBCASE("The places are cut off by its end")
    {
        put(database, locals, uint32Value | (length - 2), 4);
        put(database, locals + 8, vpdToken | (length - 2), 4);
    }
    SUBCASE("The data are behind it")
    {
        put(database, values, length - (sizes - 10 - 8 - 4), 4);
        put(database, variable + sizeof(PCD_VARIABLE) + sizeof(PCD_VARIABLE_ATTRIBUTES), 0x1000, 4);
    }
    SUBCASE("The sizes are behind it")
    {
        put(database, tablesOffset(7) + 20, length, 4);
    }
    SUBCASE("The sizes are larger than the rest of it")
    {
        put(database, sizes + 2, length - (sizes - 8 - 4) + 1, 2);
        put(database, sizes + 4 + 2, 0xFFFF, 2);
    }
    SUBCASE("The name and the GUID of variables aren't in their tables")
    {
        put(database, locals, variableDataToken | variable, 4);
        put(database, variable, length, 4);
        SUBCASE("Name") { }
        SUBCASE("GUID")
        {
            put(database, variable, 0, 4);
            put(database, variable + 8, 2, 2);
        }
    }
    SUBCASE("The default value of a variable")
    {
        put(database, locals, variableDataToken | variable, 4);
        put(database, variable + 4, length, 4);
    }
    SUBCASE("The GUIDs of the token spaces aren't in the table")
    {
        put(database, map + 6, 2, 2);
        put(database, map + 16 + 6, 0xFFFF, 2);
    }
    SUBCASE("The local numbers aren't in the table")
    {
        put(database, map + 4, 0, 2);
        put(database, map + 16 + 4, 4, 2);
    }
    const UByteArray image = imageOf(databaseFile(0x31, peiFile, database));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex item = firstItem(model, Types::PcdDatabase);
    REQUIRE(model.rowCount(item) == 3);
    CHECK(holds(infoOf(model, item, 1), "\nValue: 2h"));
    CHECK(messageLevel(parser, "Tokens that lead out of the PCD database: 2, the first is 701h")
          == MessageLevels::Error);
    CHECK(messageCount(parser, "PCD database") == 1);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("A token that leads out of a PCD database shows nothing of what it leads to")
{
    const std::vector<TestToken> tokens = { { 0x701, variableToken, number(5, 1) } };
    std::string database = pcdDatabase(7, 1, tokens);
    put(database, database.size() - 1 - sizeof(PCD_VARIABLE_ATTRIBUTES) - 8, database.size(), 4);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(imageOf(databaseFile(0x31, peiFile, database))) == U_SUCCESS);
    const UModelIndex item = firstItem(model, Types::PcdDatabase);
    REQUIRE(model.rowCount(item) == 1);
    CHECK(model.subtype(model.index(0, 0, item)) == Subtypes::VariablePcdToken);
    CHECK_FALSE(holds(infoOf(model, item, 0), "Variable"));
    CHECK(hasMessage(parser, "Tokens that lead out of the PCD database: 1, the first is 701h"));
}

TEST_CASE("Tokens of an unknown kind are counted in one message")
{
    std::string database = pcdDatabase(7, 1, someValues(3, 0));
    const size_t locals = headerSize(7) + 16 + 3 * 8;
    UINT32 entry = 0;
    SUBCASE("The kind")
    {
        entry = 0x32000000;
    }
    SUBCASE("The data type")
    {
        entry = 0x03000000;
    }
    SUBCASE("A value without a size")
    {
        entry = 0x00000000;
    }
    SUBCASE("Data with the size of a number")
    {
        entry = 0x12000000;
    }
    SUBCASE("A variable whose default value has no size")
    {
        entry = 0x80000000;
    }
    put(database, locals + 4, entry | 0x60, 4);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(imageOf(databaseFile(0x31, peiFile, database))) == U_SUCCESS);
    const UModelIndex item = firstItem(model, Types::PcdDatabase);
    REQUIRE(model.rowCount(item) == 3);
    CHECK(model.subtype(model.index(1, 0, item)) == Subtypes::UnknownPcdToken);
    CHECK(holds(infoOf(model, item, 1), "\nToken entry: " + str(usprintf("%08Xh", entry | 0x60))));
    CHECK_FALSE(holds(infoOf(model, item, 1), "Data type"));
    CHECK(messageLevel(parser, "Tokens of an unknown kind in the PCD database: 1, the first is 501h")
          == MessageLevels::Warning);
}

TEST_CASE("A PCD database without public tokens has only its own item")
{
    const std::string bytes = pcdDatabase(6, 1, someValues(3, 3));
    const UByteArray image = imageOf(databaseFile(0x31, peiFile, bytes));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex item = firstItem(model, Types::PcdDatabase);
    REQUIRE(item.isValid());
    CHECK(model.rowCount(item) == 0);
    CHECK(model.headerSize(item) == headerSize(6));
    CHECK(model.tailSize(item) == 0);
    CHECK(holds(str(model.info(item)), "\nPublic tokens: 0"));
    CHECK_FALSE(holds(str(model.info(item)), "First token"));
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("Other data with the GUID of a PCD database isn't one")
{
    std::string database = pcdDatabase(7, 1, oneOfEachKind());
    SUBCASE("A version that isn't known")
    {
        put(database, 0x10, 8, 4);
    }
    SUBCASE("A version before the known ones")
    {
        put(database, 0x10, 3, 4);
    }
    SUBCASE("Longer than the data")
    {
        put(database, startSize + 8, database.size() + 1, 4);
    }
    SUBCASE("The length is shorter than the header")
    {
        put(database, 0x14, headerSize(7) - 1, 4);
    }
    SUBCASE("All SKUs need less than the default one")
    {
        put(database, 0x14, database.size() + 1, 4);
    }
    SUBCASE("Shorter than the header")
    {
        database.resize(headerSize(7) - 1);
    }
    SUBCASE("More public numbers than tokens")
    {
        // Nine of the ten tokens have one
        put(database, tablesOffset(7) + 0x20, 8, 2);
    }
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(imageOf(databaseFile(0x31, peiFile, database))) == U_SUCCESS);
    CHECK_FALSE(firstItem(model, Types::PcdDatabase).isValid());
    CHECK(messageCount(parser, "PCD") == 0);
}

TEST_CASE("The data of a PCD token are only a text when all of them are")
{
    const std::vector<TestToken> tokens = {
        { 0x801, dataToken, std::string("Lab") },                // Without a zero at the end
        { 0x802, dataToken, std::string("L\0a\0b\0\0", 7) },     // Half a character at the end
        { 0x803, dataToken, std::string("L\0\x34\x12\0\0", 6) }, // Not a letter, but its first byte is
        { 0x804, dataToken, std::string("L\0a\0b\0", 6) },       // UTF-16 without a zero at the end
        { 0x805, dataToken, std::string("L\x07\0", 3) },         // Not printable
        { 0x806, dataToken, std::string("\0\0\0\0", 4) },        // Nothing in front of the zero
        { 0x807, dataToken, std::string("A\0", 2) },
        { 0x808, dataToken, std::string() },
    };
    const char* expected[] = { "Data: 4C6162",
                               "Data: 4C006100620000",
                               "Data: 4C0034120000",
                               "Data: 4C0061006200",
                               "Data: 4C0700",
                               "Data: 00000000",
                               "Text: A",
                               "Data size: 0h (0)" };
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(imageOf(databaseFile(0x31, peiFile, pcdDatabase(7, 1, tokens)))) == U_SUCCESS);
    const UModelIndex item = firstItem(model, Types::PcdDatabase);
    REQUIRE(model.rowCount(item) == 8);
    for (int i = 0; i < 8; i++) {
        CAPTURE(expected[i]);
        const std::string info = infoOf(model, item, i);
        const std::string line = std::string("\n") + expected[i];
        CHECK(info.compare(info.size() - line.size(), line.size(), line) == 0);
    }
}

TEST_CASE("The text of a PCD token is cut when it is long, and binary data too")
{
    const std::vector<TestToken> tokens = {
        { 0x801, dataToken, std::string(100, 'a') + std::string(1, '\0') },
        { 0x802, dataToken, std::string(20, '\x01') },
    };
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(imageOf(databaseFile(0x31, peiFile, pcdDatabase(7, 1, tokens)))) == U_SUCCESS);
    const UModelIndex item = firstItem(model, Types::PcdDatabase);
    REQUIRE(model.rowCount(item) == 2);
    CHECK(holds(infoOf(model, item, 0), "\nText: " + std::string(40, 'a') + "..."));
    CHECK_FALSE(holds(infoOf(model, item, 0), std::string(41, 'a')));
    CHECK(holds(infoOf(model, item, 1), "\nData: 01010101010101010101010101010101..."));
}

TEST_CASE("A PCD database stays with its file outside a volume, which the brute-force search finds")
{
    const std::string file = databaseFile(0x41, dxeFile, pcdDatabase(7, 1, oneOfEachKind()));
    // The data of a padding file is a raw area, in which the normal parse finds no files
    const std::string data = std::string(8, '\x3C') + file + std::string(8, '\x3C');
    const UByteArray image = toBytes(topVolume({ ffsFile(0xFF, EFI_FV_FILETYPE_PAD, data) }));
    TreeModel normalModel, model;
    FfsParser normal(&normalModel), parser(&model);
    REQUIRE(normal.parse(image) == U_SUCCESS);
    parser.setBruteForce(true);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    REQUIRE(countItems(normalModel, Types::PcdDatabase) == 1);
    // The item of the normal parse is marked for removal, and the one in the file follows it
    CHECK(countItems(model, Types::PcdDatabase) == 2);
    CHECK(countItems(model, Types::File) == countItems(normalModel, Types::File) + 1);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_SUITE_END();
