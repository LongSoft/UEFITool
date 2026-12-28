/* uefi_vss_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the parser of stores of UEFI variables.
 */

#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffsparser.h"
#include "../../parserinvariants.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "../../third-party/zlib/zlib.h"
#include "uefi_vss.h"

namespace {

TEST_SUITE_BEGIN("uefi_vss");

// The header of a store with one of the three signatures of a VSS store, or with the GUID of a VSS2 store
static std::string storeHeader(const std::string & signature)
{
    return signature + std::string(4, '\0') + "\x5A\xFE" + std::string(6, '\0');
}

static std::string storeOf(const std::string & signature, const std::string & variables, const UINT32 size)
{
    std::string store = storeHeader(signature) + variables;
    put(store, signature.size(), size, 4);
    return store;
}

static std::string storeOf(const std::string & signature, const std::string & variables)
{
    return storeOf(signature, variables, (UINT32)storeHeader(signature).size() + (UINT32)variables.size());
}

static std::string vss2Guid()
{
    return std::string(NVRAM_VSS2_STORE_GUID.constData(), 16);
}

static std::string signatureOf(const bool isVss2)
{
    return isVss2 ? vss2Guid() : "$VSS";
}

static UINT8 storeTypeOf(const bool isVss2)
{
    return isVss2 ? Types::Vss2Store : Types::VssStore;
}

// A name as variables hold it, with its zero at the end
static std::string ucs2(const std::string & name)
{
    std::string bytes;
    for (size_t i = 0; i < name.size(); i++)
        bytes += std::string(1, name[i]) + std::string(1, '\0');
    return bytes + std::string(2, '\0');
}

// A variable with the header of the structure given, whose GUID is all N
template <typename HEADER> static std::string variableOf(HEADER header, const std::string & content)
{
    header.StartId = NVRAM_VSS_VARIABLE_START_ID;
    memset(&header.VendorGuid, 'N', sizeof(header.VendorGuid));
    return std::string(reinterpret_cast<const char*>(&header), sizeof(header)) + content;
}

static std::string standardVariable(const std::string & name, const std::string & data, const UINT8 state = 0x3F)
{
    VSS_VARIABLE_HEADER header = { };
    header.State = state;
    header.Attributes = 7;
    header.NameSize = (UINT32)ucs2(name).size();
    header.DataSize = (UINT32)data.size();
    return variableOf(header, ucs2(name) + data);
}

TEST_CASE("VSS2 stores with default settings are found outside NVRAM volumes")
{
    struct Case {
        int first; // The bytes that change in the first store, and where
        const char* bytes;
        int stores;
    };
    const Case cases[] = {
        { -1, "", 2 },
        { 0x14, "\x5B", 1 }, // Not formatted
        { 0x1C, "\xAB", 1 }, // No variable behind the header
        { 0x12, "\x7F", 1 }, // Larger than the image
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        // The variables of both stores aren't aligned. The first store ends with a block its header has the size
        // of, the second one right behind its last variable
        const std::string guid(NVRAM_VSS2_AUTH_VAR_KEY_DATABASE_GUID.constData(), 16);
        const std::string header = guid + std::string("\0\0\0\0\x5A\xFE\0\0", 8);
        const std::string manufacturingHeader = guid + std::string("\0\0\0\0\x5A\xFE\x01\0", 8);
        std::string first = manufacturingHeader
            + std::string("\x31\0\x0E\0", 4)
            + vss2Variable("Setup", "abcde")
            + vss2Variable("PchSetup", "abc")
            + std::string("$EVS\x0E\0\x31\0\0\0\0\0\0\0", 14);
        std::string second = header + std::string(4, '\0') + vss2Variable("Setup", "abcdef");
        put(first, 16, first.size(), 4);
        put(second, 16, second.size(), 4);
        if (cases[i].first >= 0)
            first.replace(cases[i].first, 1, cases[i].bytes);
        TreeModel model;
        FfsParser parser(&model);
        const UByteArray image = toBytes(ffsVolume(std::vector<std::string>())
                                         + std::string(0x21, '\x11')
                                         + first
                                         + second
                                         + std::string(0x40, '\xFF'));
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        CHECK(countItems(model, Types::Vss2Store) == cases[i].stores);
        CHECK(!hasMessage(parser, "VSS2 store"));
        if (i != 0)
            continue;
        CHECK(countItems(model, Types::VssEntry) == 3);
        const UModelIndex store = firstItem(model, Types::Vss2Store);
        REQUIRE(model.rowCount(store) == 2);
        CHECK(str(model.text(model.index(1, 0, store))) == "PchSetup");
        CHECK(model.tailSize(store) == 14);
        CHECK(str(model.info(store)).find("\nTrailer: $EVS\nSKU ID: 31h\nDefault ID: 1") != std::string::npos);
    }
}

TEST_CASE("The block behind the variables of a VSS store with default settings is its tail")
{
    const struct {
        std::string trailerSize; // As the header of the store has it
        std::string trailer;
        bool isTrailer;
    } cases[] = {
        { std::string("\x0E\0", 2), std::string("$EVS\x0E\0\x02\0\0\0\0\0\0\0", 14), true },
        { std::string("\0\0", 2), std::string("$EVS\x0E\0\x02\0\0\0\0\0\0\0", 14),
          false }, // No size in the header
        { std::string("\x0E\0", 2), std::string("$EVS\x0C\0\x02\0\0\0\0\0\0\0", 14), false }, // Another size
        { std::string("\x0E\0", 2), std::string("$EVT\x0E\0\x02\0\0\0\0\0\0\0", 14), false }, // Another tag
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string store = std::string("$VSS\0\0\0\0\x5A\xFE\0\0\x02\0", 14)
            + cases[i].trailerSize
            + vss2Variable("Setup", "abcde")
            + vss2Variable("PchSetup", "abc")
            + cases[i].trailer;
        put(store, 4, store.size(), 4);
        TreeModel model;
        FfsParser parser(&model);
        const UByteArray image =
            toBytes(ffsVolume(std::vector<std::string>()) + store + std::string(0x40, '\xFF'));
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        const UModelIndex vss = firstItem(model, Types::VssStore);
        REQUIRE(vss.isValid());
        CHECK(countItems(model, Types::VssEntry) == 2);
        const int tailSize = cases[i].isTrailer ? 14 : 0;
        CHECK(model.tailSize(vss) == tailSize);
        const int children = cases[i].isTrailer ? 2 : 3;
        CHECK(model.rowCount(vss) == children);
        const std::string info = str(model.info(vss));
        const bool hasLines = info.find("\nTrailer: $EVS\nSKU ID: 2h\nDefault ID: 0") != std::string::npos;
        CHECK(hasLines == cases[i].isTrailer);
    }
}

TEST_CASE("Variables of a VSS2 store are aligned when nothing follows them directly")
{
    // The monotonic counter of the second variable was never written
    const std::string second = vss2Variable("Boot", "abc").replace(8, 8, std::string(8, '\xFF'));
    const std::string guid(NVRAM_VSS2_AUTH_VAR_KEY_DATABASE_GUID.constData(), 16);
    std::string store = guid
        + std::string("\0\0\0\0\x5A\xFE\0\0\0\0\0\0", 12)
        + vss2Variable("Setup", "abcdef")
        + std::string(2, '\xFF')
        + second
        + std::string(0x41, '\xFF');
    put(store, 16, store.size(), 4);
    TreeModel model;
    FfsParser parser(&model);
    const UByteArray image = toBytes(nvramVolume(store));
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(image).empty());
    CHECK(countItems(model, Types::VssEntry) == 2);
    const UModelIndex index = firstItem(model, Types::Vss2Store);
    REQUIRE(model.rowCount(index) == 3);
    CHECK(model.alignmentBytes(model.index(0, 0, index)).size() == 2);
    CHECK(model.alignmentBytes(model.index(1, 0, index)).size() == 3);
    CHECK(model.type(model.index(2, 0, index)) == Types::FreeSpace);
}

TEST_CASE("Two zeros between the header of a VSS2 store and its first variable belong to the header")
{
    const std::string variables = standardVariable("First", "abcd") + standardVariable("Second", "efgh");
    for (int i = 0; i < 2; i++) {
        const bool isVss2 = i == 1;
        CAPTURE(isVss2);
        const UByteArray image =
            toBytes(nvramVolume(storeOf(signatureOf(isVss2), std::string(2, '\0') + variables)));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        const UModelIndex store = firstItem(model, storeTypeOf(isVss2));
        REQUIRE(store.isValid());
        // The variables of VSS stores are never aligned
        const int expectedCount = isVss2 ? 2 : 0;
        const UINT32 expectedHeaderSize = isVss2 ? 0x1E : 0x10;
        CHECK(countItems(model, Types::VssEntry) == expectedCount);
        CHECK(model.headerSize(store) == expectedHeaderSize);
    }
    // Other bytes there aren't for alignment
    const UByteArray image = toBytes(nvramVolume(storeOf(vss2Guid(), "\x01" + std::string(1, '\0') + variables)));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(countItems(model, Types::VssEntry) == 0);
    CHECK(model.headerSize(firstItem(model, Types::Vss2Store)) == 0x1C);
}

TEST_CASE("The three VSS signatures name their stores")
{
    const char* const signatures[] = { "$VSS", "$SVS", "$NSS" };
    const char* const names[] = { "VSS store", "Apple SVS store", "Apple NSS store" };
    for (size_t i = 0; i < 3; i++) {
        for (int isInVolume = 0; isInVolume < 2; isInVolume++) {
            CAPTURE(i);
            CAPTURE(isInVolume);
            const std::string store = storeOf(signatures[i], standardVariable("Setup", "abc"));
            std::string area = ffsVolume(std::vector<std::string>()) + store + "end";
            if (isInVolume)
                area = nvramVolume(store);
            const UByteArray image = toBytes(area);
            TreeModel model;
            FfsParser parser(&model);
            REQUIRE(parser.parse(image) == U_SUCCESS);
            CHECK(messageCount(parser, "store") == 0);
            const UModelIndex index = firstItem(model, Types::VssStore);
            REQUIRE(index.isValid());
            CHECK(str(model.name(index)) == names[i]);
            CHECK(str(model.info(index)).find("\nFormat: 5Ah\nState: FEh\nReserved: 00h\nReserved1: 0000h")
                  != std::string::npos);
            CHECK(model.fullSize(index) == store.size());
            REQUIRE(model.rowCount(index) == 1);
            const UModelIndex entry = model.index(0, 0, index);
            CHECK(model.subtype(entry) == Subtypes::StandardVssEntry);
            CHECK(str(model.name(entry)) == "4E4E4E4E-4E4E-4E4E-4E4E-4E4E4E4E4E4E");
            CHECK(str(model.text(entry)) == "Setup");
            CHECK(model.headerSize(entry) == sizeof(VSS_VARIABLE_HEADER) + 12);
            CHECK(model.bodySize(entry) == 3);
            CHECK(ParserInvariants(&model).verify(image).empty());
        }
    }
}

TEST_CASE("Each kind of variable has a header of its own")
{
    // The sizes of an authenticated variable are its counter, which can be zero or was never written
    VSS_AUTH_VARIABLE_HEADER auth = { };
    auth.State = 0x3F;
    auth.Attributes = NVRAM_VSS_VARIABLE_TIME_BASED_AUTHENTICATED_WRITE_ACCESS;
    auth.MonotonicCounter = 0x1200000034ULL;
    auth.Timestamp.Year = 2020;
    auth.Timestamp.Month = 3;
    auth.PubKeyIndex = 5;
    auth.NameSize = 6;
    auth.DataSize = 4;
    VSS_AUTH_VARIABLE_HEADER zeroCounter = auth;
    zeroCounter.Attributes = 7;
    zeroCounter.MonotonicCounter = 0;
    VSS_AUTH_VARIABLE_HEADER lowCounter = zeroCounter;
    lowCounter.MonotonicCounter = 1;
    VSS_AUTH_VARIABLE_HEADER highCounter = zeroCounter;
    highCounter.MonotonicCounter = 0x100000000ULL;
    VSS_AUTH_VARIABLE_HEADER unwrittenCounter = zeroCounter;
    unwrittenCounter.MonotonicCounter = 0xFFFFFFFFFFFFFFFFULL;
    VSS_APPLE_VARIABLE_HEADER apple = { };
    apple.State = 0x3F;
    apple.Attributes = NVRAM_VSS_VARIABLE_APPLE_DATA_CHECKSUM;
    apple.NameSize = 6;
    apple.DataSize = 4;
    apple.DataCrc32 = (UINT32)crc32(0, reinterpret_cast<const UINT8*>("data"), 4);
    VSS_APPLE_VARIABLE_HEADER wrongApple = apple;
    wrongApple.DataCrc32 = 1;
    VSS_APPLE_VARIABLE_HEADER deletedApple = wrongApple;
    deletedApple.State = 0x3D;
    VSS_INTEL_VARIABLE_HEADER intel = { };
    intel.State = NVRAM_VSS_INTEL_VARIABLE_VALID;
    intel.TotalSize = sizeof(intel) + 10;
    VSS_INTEL_VARIABLE_HEADER invalidIntel = intel;
    invalidIntel.State = NVRAM_VSS_INTEL_VARIABLE_INVALID;
    const std::string content = ucs2("Ab") + "data";
    const std::string wrongChecksum = "\nData checksum: 00000001h, invalid";
    const struct {
        std::string variable;
        UINT8 subtype;
        std::string info;
        bool isInVss2; // Whether VSS2 stores have this kind too
    } cases[] = {
        { variableOf(auth, content), Subtypes::AuthVssEntry,
          "\nMonotonic counter: 1200000034h\nTimestamp: 2020-03-00T00:00:00.0\nPublic key index: 5", true },
        { variableOf(zeroCounter, content), Subtypes::AuthVssEntry, "\nMonotonic counter: 0h\n", true },
        { variableOf(lowCounter, content), Subtypes::AuthVssEntry, "\nMonotonic counter: 1h\n", true },
        { variableOf(highCounter, content), Subtypes::AuthVssEntry, "\nMonotonic counter: 100000000h\n", true },
        { variableOf(unwrittenCounter, content), Subtypes::AuthVssEntry,
          "\nMonotonic counter: FFFFFFFFFFFFFFFFh\n", true },
        { variableOf(apple, content), Subtypes::AppleVssEntry, ", valid", false },
        { variableOf(wrongApple, content), Subtypes::AppleVssEntry, wrongChecksum, false },
        { variableOf(deletedApple, content), Subtypes::InvalidVssEntry, wrongChecksum, false },
        { variableOf(intel, content), Subtypes::IntelVssEntry, "\nState: FCh\n", false },
        { variableOf(invalidIntel, content), Subtypes::InvalidVssEntry, "\nState: F8h\n", false },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        for (int isVss2 = 0; isVss2 <= (int)cases[i].isInVss2; isVss2++) {
            CAPTURE(i);
            CAPTURE(isVss2);
            // Behind another variable, whose kind says nothing about the next one
            const std::string variables = standardVariable("First", "1234") + cases[i].variable;
            const std::string store = storeOf(signatureOf(isVss2 != 0), variables);
            const UByteArray image = toBytes(nvramVolume(store));
            TreeModel model;
            FfsParser parser(&model);
            REQUIRE(parser.parse(image) == U_SUCCESS);
            const UModelIndex index = firstItem(model, storeTypeOf(isVss2 != 0));
            REQUIRE(model.rowCount(index) == 2);
            const UModelIndex entry = model.index(1, 0, index);
            // Only a variable in use needs data that are right
            const bool isDamaged = cases[i].subtype == Subtypes::AppleVssEntry && cases[i].info == wrongChecksum;
            const std::string text = "VSS entry data checksum is invalid";
            CHECK(parser.getMessages().size() == (size_t)isDamaged);
            CHECK(countMessages(parser, text, entry) == (size_t)isDamaged);
            if (isDamaged)
                CHECK(messageLevel(parser, text) == MessageLevels::Error);
            CHECK(model.subtype(entry) == cases[i].subtype);
            CHECK(model.body(entry) == UByteArray("data"));
            const std::string name = cases[i].subtype == Subtypes::InvalidVssEntry ? "" : "Ab";
            CHECK(str(model.text(entry)) == name);
            CHECK(str(model.info(entry)).find(cases[i].info) != std::string::npos);
            // The info names a deleted variable, whose row says "Invalid"
            CHECK(str(model.info(entry))
                      .find("\nVariable name: Ab\nVariable GUID: 4E4E4E4E-4E4E-4E4E-4E4E-4E4E4E4E4E4E\n")
                  != std::string::npos);
            CHECK(ParserInvariants(&model).verify(image).empty());
        }
    }
}

TEST_CASE("Only variables that were written and not deleted are valid")
{
    const struct {
        UINT8 state;
        bool isValid;
    } cases[] = {
        { 0x3F, true }, { 0x7F, true }, { 0x3E, false }, { 0x3C, false }, { 0xFF, false }, { 0xFD, false },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        for (int isVss2 = 0; isVss2 < 2; isVss2++) {
            CAPTURE(i);
            CAPTURE(isVss2);
            const std::string store =
                storeOf(signatureOf(isVss2 != 0), standardVariable("Setup", "abcd", cases[i].state));
            TreeModel model;
            FfsParser parser(&model);
            REQUIRE(parser.parse(toBytes(nvramVolume(store))) == U_SUCCESS);
            const UModelIndex entry = firstItem(model, Types::VssEntry);
            REQUIRE(entry.isValid());
            CHECK((model.subtype(entry) != Subtypes::InvalidVssEntry) == cases[i].isValid);
            CHECK((str(model.name(entry)) == "Invalid") != cases[i].isValid);
            const std::string name = cases[i].isValid ? "Setup" : "";
            CHECK(str(model.text(entry)) == name);
        }
    }
}

TEST_CASE("A VSS2 store has no Apple variables")
{
    std::string variable = standardVariable("Setup", "abcd");
    put(variable, offsetof(VSS_VARIABLE_HEADER, Attributes), NVRAM_VSS_VARIABLE_APPLE_DATA_CHECKSUM, 4);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(nvramVolume(storeOf(vss2Guid(), variable)))) == U_SUCCESS);
    const UModelIndex entry = firstItem(model, Types::VssEntry);
    REQUIRE(entry.isValid());
    CHECK(model.subtype(entry) == Subtypes::StandardVssEntry);
    CHECK(model.body(entry) == UByteArray("abcd"));
}

TEST_CASE("The state of an Intel variable says nothing in a VSS2 store")
{
    const std::string variable = standardVariable("Setup", "abcd", NVRAM_VSS_INTEL_VARIABLE_VALID);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(nvramVolume(storeOf(vss2Guid(), variable)))) == U_SUCCESS);
    const UModelIndex entry = firstItem(model, Types::VssEntry);
    REQUIRE(entry.isValid());
    CHECK(model.subtype(entry) == Subtypes::InvalidVssEntry);
    CHECK(model.bodySize(entry) == 4);
}

TEST_CASE("The name of an Intel variable ends with the variable when it has no zero at its end")
{
    VSS_INTEL_VARIABLE_HEADER header = { };
    header.State = NVRAM_VSS_INTEL_VARIABLE_VALID;
    const std::string contents[] = { std::string("A\0b\0", 4), std::string("A\0b\0c", 5), std::string() };
    for (size_t i = 0; i < sizeof(contents) / sizeof(contents[0]); i++) {
        CAPTURE(i);
        header.TotalSize = (UINT32)(sizeof(header) + contents[i].size());
        const std::string variables = variableOf(header, contents[i]) + standardVariable("Next", "abcd");
        const UByteArray image = toBytes(nvramVolume(storeOf("$VSS", variables)));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        const UModelIndex store = firstItem(model, Types::VssStore);
        REQUIRE(model.rowCount(store) == 2);
        CHECK(model.fullSize(model.index(0, 0, store)) == header.TotalSize);
        CHECK(str(model.text(model.index(1, 0, store))) == "Next");
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("The name of an Intel variable is as long as its letters are in the store, whatever letters they are")
{
    VSS_INTEL_VARIABLE_HEADER header = { };
    header.State = NVRAM_VSS_INTEL_VARIABLE_VALID;
    // One letter takes one byte in UTF-8, one two and one three
    const std::string name("S\0\xE9\0\xAC\x20\0\0", 8);
    header.TotalSize = (UINT32)(sizeof(header) + name.size() + 8);
    const UByteArray image = toBytes(nvramVolume(storeOf("$VSS", variableOf(header, name + "contents"))));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex variable = model.index(0, 0, firstItem(model, Types::VssStore));
    REQUIRE(variable.isValid());
    CHECK(str(model.text(variable)) == "S\xC3\xA9\xE2\x82\xAC");
    CHECK(model.headerSize(variable) == sizeof(header) + name.size());
    CHECK(model.body(variable) == toBytes("contents"));
}

TEST_CASE("A variable that runs past the end of its store has a message, and those before it are kept")
{
    VSS_AUTH_VARIABLE_HEADER auth = { };
    auth.State = 0x3F;
    auth.NameSize = 6;
    auth.DataSize = 4;
    VSS_APPLE_VARIABLE_HEADER apple = { };
    apple.State = 0x3F;
    apple.Attributes = NVRAM_VSS_VARIABLE_APPLE_DATA_CHECKSUM;
    apple.NameSize = 6;
    apple.DataSize = 4;
    VSS_INTEL_VARIABLE_HEADER intel = { };
    intel.State = NVRAM_VSS_INTEL_VARIABLE_VALID;
    intel.TotalSize = sizeof(intel) + 10;
    const std::string content = ucs2("Ab") + "data";
    const std::string damaged[] = { standardVariable("Ab", "data"), variableOf(auth, content),
                                    variableOf(apple, content), variableOf(intel, content) };
    const std::string known = standardVariable("First", "1234");
    for (size_t i = 0; i < sizeof(damaged) / sizeof(damaged[0]); i++) {
        for (size_t size = 2; size <= damaged[i].size(); size++) {
            CAPTURE(i);
            CAPTURE(size);
            const bool isCut = size < damaged[i].size();
            const std::string store = storeOf("$VSS", known + damaged[i].substr(0, size));
            const UByteArray image = toBytes(nvramVolume(store));
            TreeModel model;
            FfsParser parser(&model);
            REQUIRE(parser.parse(image) == U_SUCCESS);
            const UModelIndex index = firstItem(model, Types::VssStore);
            REQUIRE(model.rowCount(index) == 2);
            CHECK(model.fullSize(index) == store.size());
            CHECK(countItems(model, Types::VssEntry) == 1 + !isCut);
            CHECK((model.type(model.index(1, 0, index)) == Types::Padding) == isCut);
            const std::string text =
                str(usprintf("VSS entry at offset %Xh doesn't fit in its store", (UINT32)(16 + known.size())));
            CHECK(messageCount(parser, text) == (size_t)isCut);
            if (isCut)
                CHECK(messageLevel(parser, text) == MessageLevels::Error);
            CHECK(ParserInvariants(&model).verify(image).empty());
        }
    }
}

TEST_CASE("A variable whose sizes are no sizes doesn't fit in its store")
{
    VSS_VARIABLE_HEADER overflow = { };
    overflow.State = 0x3F;
    overflow.NameSize = 0xFFFFFFFE; // The sum of both is 2 in 32 bits
    overflow.DataSize = 4;
    VSS_INTEL_VARIABLE_HEADER tooSmall = { };
    tooSmall.State = NVRAM_VSS_INTEL_VARIABLE_VALID;
    tooSmall.TotalSize = sizeof(tooSmall) - 1;
    const std::string variables[] = { variableOf(overflow, "data"), variableOf(tooSmall, "data") };
    for (size_t i = 0; i < 2; i++) {
        CAPTURE(i);
        const UByteArray image = toBytes(nvramVolume(storeOf("$VSS", variables[i] + std::string(0x40, '\xFF'))));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(countItems(model, Types::VssStore) == 1);
        CHECK(countItems(model, Types::VssEntry) == 0);
        CHECK(messageCount(parser, "VSS entry at offset 10h doesn't fit in its store") == 1);
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("A store that isn't formatted is none")
{
    const std::string signatures[] = { "$VSS", vss2Guid() };
    for (size_t i = 0; i < 2; i++) {
        CAPTURE(i);
        std::string store = storeOf(signatures[i], standardVariable("Setup", "abcd"));
        store[signatures[i].size() + 4] = '\xFF';
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(nvramVolume(store))) == U_SUCCESS);
        CHECK(countItems(model, Types::VssEntry) == 0);
        CHECK(parser.getMessages().empty());
    }
}

TEST_CASE("The fields of a small store's header aren't taken for its trailer")
{
    // The trailer would start at the reserved fields, and have their last one for its size
    std::string store = storeOf("$VSS", std::string(8, '\0'));
    store.replace(10, 6, std::string("$EVS\x0E\0", 6));
    const UByteArray image = toBytes(nvramVolume(store));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex index = firstItem(model, Types::VssStore);
    REQUIRE(index.isValid());
    CHECK(model.headerSize(index) == sizeof(VSS_VARIABLE_STORE_HEADER));
    CHECK(model.tailSize(index) == 0);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("A store whose size can't be its own is none, and has a message in an NVRAM volume")
{
    const struct {
        UINT32 size;
        const char* reason; // NULL for a store
    } cases[] = {
        { 0x10, "its size 10h is too small" },
        { 0, "its size 0h is too small" },
        { 0x1F00, NULL },
        { 0x1F01, "its size 1F01h is larger than the rest of the volume" },
        { 0xFFFFFFFE, "its size FFFFFFFEh is larger than the rest of the volume" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        // The volume of the test has 1F00h bytes for the store and what follows it
        const std::string store = storeOf("$VSS", standardVariable("Setup", "abcd"), cases[i].size);
        const UByteArray image = toBytes(nvramVolume(store));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(countItems(model, Types::VssStore) == (int)(cases[i].reason == NULL));
        const std::string text = "VSS store candidate at offset 100h can't be parsed: ";
        CHECK(messageCount(parser, "VSS store") == (size_t)(cases[i].reason != NULL));
        if (cases[i].reason != NULL) {
            CHECK(messageCount(parser, text + cases[i].reason) == 1);
            CHECK(messageLevel(parser, text) == MessageLevels::Error);
        }
        CHECK(ParserInvariants(&model).verify(image).empty());

        // Outside of one it is none without a message
        TreeModel outsideModel;
        FfsParser outsideParser(&outsideModel);
        REQUIRE(outsideParser.parse(toBytes(ffsVolume(std::vector<std::string>()) + store)) == U_SUCCESS);
        CHECK(countItems(outsideModel, Types::VssStore) == 0);
        CHECK(messageCount(outsideParser, "VSS store") == 0);
    }
}

TEST_CASE("A store whose size was never written ends with the blank bytes behind its variables")
{
    const std::string variable = standardVariable("Setup", "abcd");
    const std::string signatures[] = { "$VSS", vss2Guid() };
    for (size_t i = 0; i < 2; i++) {
        CAPTURE(i);
        const std::string first = storeOf(signatures[i], variable + std::string(0x20, '\xFF'), 0xFFFFFFFF);
        const std::string second = storeOf("$VSS", variable + variable);
        const UByteArray image = toBytes(nvramVolume(first + second));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(parser.getMessages().empty());
        const UModelIndex index = firstItem(model, storeTypeOf(i == 1));
        REQUIRE(index.isValid());
        CHECK(model.fullSize(index) == first.size());
        REQUIRE(model.rowCount(index) == 2);
        CHECK(str(model.text(model.index(0, 0, index))) == "Setup");
        CHECK(model.type(model.index(1, 0, index)) == Types::FreeSpace);
        CHECK(countItems(model, Types::VssEntry) == 3);
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("A store whose size was never written is none without variables that fit")
{
    const std::string variable = standardVariable("Setup", "abcd");
    std::string longVariable = variable;
    put(longVariable, offsetof(VSS_VARIABLE_HEADER, DataSize), 0x10000, 4);
    const struct {
        std::string content;
        const char* reason; // NULL for an unused store, which has no message
    } cases[] = {
        { std::string(0x20, '\xFF'), NULL },
        { "other data", "its size was never written" },
        { variable + longVariable,
          "its size was never written, and its entry at offset 40h doesn't fit in the volume" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const UByteArray image = toBytes(nvramVolume(storeOf("$VSS", cases[i].content, 0xFFFFFFFF)));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(countItems(model, Types::VssStore) == 0);
        const std::string text = "VSS store candidate at offset 100h can't be parsed: ";
        CHECK(messageCount(parser, "VSS store") == (size_t)(cases[i].reason != NULL));
        if (cases[i].reason != NULL)
            CHECK(messageCount(parser, text + cases[i].reason) == 1);
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("Blank bytes behind the variables are free space, and others a padding")
{
    // A variable of an odd size, because VSS stores have no alignment
    const std::string variable = standardVariable("Setup", "abc");
    const std::string rests[] = { std::string(0x20, '\xFF'), std::string(0x1F, '\xFF') + "x", "\xAA" };
    for (size_t i = 0; i < sizeof(rests) / sizeof(rests[0]); i++) {
        CAPTURE(i);
        const UByteArray image = toBytes(nvramVolume(storeOf("$VSS", variable + rests[i])));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(parser.getMessages().empty());
        const UModelIndex index = firstItem(model, Types::VssStore);
        REQUIRE(model.rowCount(index) == 2);
        const UModelIndex rest = model.index(1, 0, index);
        const UINT8 type = i == 0 ? Types::FreeSpace : Types::Padding;
        CHECK(model.type(rest) == type);
        CHECK(model.fullSize(rest) == rests[i].size());
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_SUITE_END();

}
