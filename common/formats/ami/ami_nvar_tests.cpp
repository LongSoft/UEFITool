/* ami_nvar_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Unit tests for AMI's stores of UEFI variables.
 */

#include <cstddef>
#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffsparser.h"
#include "../../parserinvariants.h"
#include "../../records.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "../../utility.h"
#include "../uefi/uefi_file.h"
#include "../uefi/uefi_section.h"
#include "ami_nvar.h"

namespace {

TEST_SUITE_BEGIN("ami_nvar");

static const UINT8 VALID_ASCII = NVRAM_NVAR_ENTRY_VALID | NVRAM_NVAR_ENTRY_ASCII_NAME;
static const UINT8 VALID_DATA = NVRAM_NVAR_ENTRY_VALID | NVRAM_NVAR_ENTRY_DATA_ONLY;

static std::string entryOf(const UINT8 attributes, const std::string & content,
                           const UINT32 next = NVRAM_NVAR_NO_NEXT_ENTRY)
{
    NVAR_ENTRY_HEADER header = { };
    header.Signature = NVRAM_NVAR_ENTRY_SIGNATURE;
    header.Size = (UINT16)(sizeof(header) + content.size());
    header.Next = next;
    header.Attributes = attributes;
    return std::string(reinterpret_cast<const char*>(&header), sizeof(header)) + content;
}

// A variable whose GUID is the one with this index in the store
static std::string variable(const char guidIndex, const std::string & name, const std::string & data,
                            const UINT32 next = NVRAM_NVAR_NO_NEXT_ENTRY)
{
    return entryOf(VALID_ASCII, std::string(1, guidIndex) + name + std::string(1, '\0') + data, next);
}

static std::string guidOf(const char value)
{
    return std::string(16, value);
}

static UByteArray storeFile(const std::string & store, const UByteArray & guid = NVRAM_NVAR_STORE_FILE_GUID)
{
    return toBytes(ffsVolume(std::vector<std::string>(
        1, ffsFileWithGuid(std::string(guid.constData(), 16), EFI_FV_FILETYPE_RAW, store))));
}

static bool contains(const UString & info, const std::string & text)
{
    return str(info).find(text) != std::string::npos;
}

static std::string namesOf(const TreeModel & model, const UModelIndex & parent)
{
    std::string names;
    for (int i = 0; i < model.rowCount(parent); i++) {
        const UModelIndex index = model.index(i, 0, parent);
        names += str(itemSubtypeToUString(model.type(index), model.subtype(index)))
            + ":"
            + str(model.text(index))
            + " ";
    }
    return names;
}

TEST_CASE("The entries of a store have the GUIDs at its end")
{
    const std::string own = guidOf('\x33') + std::string("Own\0data", 8);
    const std::string unicode = std::string("\0L\0a\0n\0g\0\0\0en", 13);
    const std::string entries = variable(1, "Setup", "abcd")
        + entryOf(VALID_ASCII | NVRAM_NVAR_ENTRY_GUID, own)
        + entryOf(NVRAM_NVAR_ENTRY_VALID | NVRAM_NVAR_ENTRY_RUNTIME, unicode)
        + entryOf(NVRAM_NVAR_ENTRY_ASCII_NAME, "deleted");
    const UByteArray image = storeFile(entries + std::string(0x20, '\xFF') + guidOf('\x22') + guidOf('\x11'));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(image).empty());
    CHECK(messageCount(parser, "NVAR") == 0);
    const UModelIndex file = firstItem(model, Types::File);
    REQUIRE(file.isValid());
    CHECK(model.text(file) == UString("NVAR store"));
    CHECK(namesOf(model, file) == "Full:Setup Full:Own Full:Lang Invalid: : : ");

    const UModelIndex setup = model.index(0, 0, file);
    CHECK(model.name(setup) == UString("22222222-2222-2222-2222-222222222222"));
    CHECK(model.body(setup) == UByteArray("abcd"));
    CHECK(model.headerSize(setup) == sizeof(NVAR_ENTRY_HEADER) + 1 + 6);
    CHECK(contains(model.info(setup),
                   "\nVariable name: Setup\nVariable GUID: 22222222-2222-2222-2222-222222222222\nGUID index: 1\n"
                   "Attributes: 82h (AsciiName, Valid)"));
    const UModelIndex own2 = model.index(1, 0, file);
    CHECK(model.name(own2) == UString("33333333-3333-3333-3333-333333333333"));
    CHECK(model.body(own2) == UByteArray("data"));
    CHECK_FALSE(contains(model.info(own2), "GUID index"));
    const UModelIndex lang = model.index(2, 0, file);
    CHECK(model.name(lang) == UString("11111111-1111-1111-1111-111111111111"));
    CHECK(model.body(lang) == UByteArray("en"));
    const UModelIndex deleted = model.index(3, 0, file);
    CHECK(model.name(deleted) == UString("Invalid"));
    CHECK(model.body(deleted) == UByteArray("deleted"));
    CHECK_FALSE(contains(model.info(deleted), "GUID"));
    CHECK_FALSE(contains(model.info(deleted), "Variable name"));
    CHECK(model.type(model.index(4, 0, file)) == Types::FreeSpace);
    const UModelIndex guids = model.index(5, 0, file);
    CHECK(model.type(guids) == Types::NvarGuidStore);
    CHECK(model.bodySize(guids) == 2 * sizeof(EFI_GUID));
    CHECK(contains(model.info(guids), "\nGUIDs in store: 2"));

    NVAR_ENTRY_RECORD entryRecord;
    REQUIRE(model.record(setup, entryRecord));
    CHECK(entryRecord.isValid);
    CHECK(entryRecord.next == NVRAM_NVAR_NO_NEXT_ENTRY);
    CHECK(entryRecord.emptyByte == 0xFF);
    REQUIRE(model.record(deleted, entryRecord));
    CHECK_FALSE(entryRecord.isValid);
}

TEST_CASE("An entry without a name has the one of the entry that links to it")
{
    const std::string last = entryOf(VALID_DATA, "new");
    const std::string middle = entryOf(VALID_DATA, "old", 0x0D);
    const std::string first = variable(0, "Boot", "oldest", 0x23);
    const std::string invalid = entryOf(0, "gone", 0x0E);
    REQUIRE(middle.size() == 0x0D);
    REQUIRE(first.size() == 0x16);
    const std::string other = entryOf(VALID_DATA, "lost");
    REQUIRE(invalid.size() == 0x0E);
    // The first entry leads over the last one that nothing links to, to the middle one, and from there to the last
    const std::string store = first + variable(0, "X", "") + middle + last + invalid + other;
    REQUIRE(first.size() + variable(0, "X", "").size() == 0x23);
    const UByteArray image = storeFile(store + std::string(0x10, '\xFF') + guidOf('\x11'));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(image).empty());
    const UModelIndex file = firstItem(model, Types::File);
    CHECK(namesOf(model, file) == "Link:Boot Full:X Link:Boot Data:Boot Invalid: Invalid link: : : ");
    const UModelIndex data = model.index(3, 0, file);
    CHECK(model.name(data) == UString("11111111-1111-1111-1111-111111111111"));
    CHECK(model.body(data) == UByteArray("new"));
    CHECK(contains(model.info(data), "\nVariable name: Boot\nAttributes: "));
    CHECK_FALSE(contains(model.info(data), "GUID"));
    CHECK_FALSE(contains(model.info(data), "Next node"));
    // Counted from the start of the file
    CHECK(contains(model.info(model.index(0, 0, file)), "\nNext node at offset: 3Bh"));
    CHECK(contains(model.info(model.index(4, 0, file)), "\nNext node at offset: "));
    const UModelIndex lost = model.index(5, 0, file);
    CHECK(model.name(lost) == UString("InvalidLink"));

    NVAR_ENTRY_RECORD entryRecord;
    REQUIRE(model.record(model.index(0, 0, file), entryRecord));
    CHECK(entryRecord.next == 0x23);
    REQUIRE(model.record(model.index(4, 0, file), entryRecord));
    CHECK(entryRecord.next == NVRAM_NVAR_NO_NEXT_ENTRY);
    REQUIRE(model.record(lost, entryRecord));
    CHECK_FALSE(entryRecord.isValid);
}

// The extended header with the fields behind its attributes, and its size at its end
static std::string extendedHeader(const UINT8 attributes, const std::string & fields)
{
    const size_t size = sizeof(attributes) + fields.size() + sizeof(UINT16);
    return std::string(1, (char)attributes) + fields + std::string(1, (char)size) + std::string(1, '\0');
}

TEST_CASE("The extended header is the tail of an entry")
{
    const std::string timestamp("\x08\x07\x06\x05\x04\x03\x02\x01", 8);
    const std::string hash(NVRAM_NVAR_EXT_HASH_SIZE, '\xAB');
    const UINT8 time = NVRAM_NVAR_ENTRY_EXT_TIME_BASED;
    const UINT8 sum = NVRAM_NVAR_ENTRY_EXT_CHECKSUM;
    const struct {
        std::string header;
        UINT32 size;
        bool hasTime;
        bool hasHash;
        bool hasChecksum;
    } cases[] = {
        { extendedHeader(0, ""), 3, false, false, false },
        { extendedHeader(time, timestamp + hash), 43, true, true, false },
        { extendedHeader(time, timestamp + hash.substr(1)), 42, true, false, false },
        { extendedHeader(time, timestamp), 11, true, false, false },
        { extendedHeader(time, timestamp.substr(1)), 10, false, false, false },
        { extendedHeader(0, timestamp + hash), 43, false, false, false },
        { extendedHeader(sum, "x"), 4, false, false, true },
        { extendedHeader(sum, ""), 3, false, false, false },
        // These sizes aren't ones, so there is no extended header
        { std::string("\x02\0", 2), 0, false, false, false },
        { std::string("\x40\0", 2), 0, false, false, false },
        { std::string("\x07\0", 2), 0, false, false, false }, // Larger than the data, not than the entry
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        for (int isData = 0; isData < 2; isData++) {
            CAPTURE(i);
            CAPTURE(isData);
            const std::string content = isData ? "abcd" : std::string("\0Setup\0abcd", 11);
            const UINT8 attributes = isData ? VALID_DATA : VALID_ASCII;
            const std::string entry = entryOf(attributes | NVRAM_NVAR_ENTRY_EXT_HEADER, content + cases[i].header);
            TreeModel model;
            FfsParser parser(&model);
            REQUIRE(parser.parse(storeFile(entry + std::string(0x20, '\xFF'))) == U_SUCCESS);
            const UModelIndex index = firstItem(model, Types::NvarEntry);
            REQUIRE(index.isValid());
            CHECK(model.tailSize(index) == cases[i].size);
            std::string data = "abcd";
            if (cases[i].size == 0)
                data += cases[i].header;
            CHECK(model.body(index) == toBytes(data));
            const UString info = model.info(index);
            CHECK(contains(info, "\nExtended header size: ") == (cases[i].size != 0));
            CHECK(contains(info, "\nExtended attributes: ") == (cases[i].size != 0));
            CHECK(contains(info, "\nTimestamp: ") == cases[i].hasTime);
            CHECK(contains(info, "\nTimestamp: 102030405060708h") == cases[i].hasTime);
            // An entry with nothing but data has no hash
            CHECK(contains(info, "\nHash: abab") == (cases[i].hasHash && !isData));
            CHECK(contains(info, "\nChecksum: ") == cases[i].hasChecksum);
            CHECK(contains(info, "\nChecksum: 78h, ") == cases[i].hasChecksum);
        }
    }
}

TEST_CASE("Only an attribute tells that an entry has an extended header")
{
    const std::string data = "abcd" + extendedHeader(0, "");
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(storeFile(variable(0, "Setup", data) + std::string(0x20, '\xFF'))) == U_SUCCESS);
    const UModelIndex index = firstItem(model, Types::NvarEntry);
    REQUIRE(index.isValid());
    CHECK(model.body(index) == toBytes(data));
    CHECK(model.tailSize(index) == 0);
}

TEST_CASE("The checksum makes the sum of an entry zero")
{
    std::string entry = entryOf(VALID_ASCII | NVRAM_NVAR_ENTRY_EXT_HEADER,
                                std::string("\x05Setup\0abcd", 11)
                                    + extendedHeader(NVRAM_NVAR_ENTRY_EXT_CHECKSUM, std::string(1, '\0')));
    // The size, the attributes and the data count, the rest of the header and the name don't
    const size_t attributesOffset = sizeof(NVAR_ENTRY_HEADER) - 1;
    const size_t dataOffset = sizeof(NVAR_ENTRY_HEADER) + 7;
    const size_t checksumOffset = entry.size() - 3;
    UINT8 sum = (UINT8)(entry[4] + entry[5] + entry[attributesOffset]);
    for (size_t i = dataOffset; i < entry.size(); i++)
        sum = (UINT8)(sum + entry[i]);
    const UINT8 checksum = (UINT8)(0x100 - sum);
    entry[checksumOffset] = (char)checksum;
    // Nothing reads the extended header of the last one, which is deleted
    for (int i = 0; i < 3; i++) {
        CAPTURE(i);
        const bool isDamaged = i == 1;
        if (isDamaged)
            entry[dataOffset] = (char)(entry[dataOffset] + 1);
        if (i == 2)
            entry[attributesOffset] = (char)(entry[attributesOffset] & ~NVRAM_NVAR_ENTRY_VALID);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(storeFile(entry + std::string(0x20, '\xFF'))) == U_SUCCESS);
        std::string expected = str(usprintf("\nChecksum: %02Xh, ", checksum));
        if (isDamaged)
            expected += str(usprintf("invalid, should be %02Xh", (UINT8)(checksum - 1)));
        else
            expected += "valid";
        const UModelIndex index = firstItem(model, Types::NvarEntry);
        CHECK(contains(model.info(index), expected) == (i != 2));
        CHECK(contains(model.info(index), "\nChecksum: ") == (i != 2));
        const std::string text = "NVAR entry checksum is invalid";
        CHECK(countMessages(parser, text, index) == (size_t)isDamaged);
        if (isDamaged)
            CHECK(messageLevel(parser, text) == MessageLevels::Error);
    }
}

TEST_CASE("The link of an invalid entry doesn't give its name to another one")
{
    const std::string data = entryOf(VALID_DATA, "data");
    const std::string named = variable(0, "Boot", "old", 0x21);
    const std::string invalid = entryOf(0, "gone", 0x0E);
    REQUIRE(named.size() + invalid.size() == 0x21);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(storeFile(named + invalid + data + std::string(0x20, '\xFF'))) == U_SUCCESS);
    const UModelIndex file = firstItem(model, Types::File);
    CHECK(namesOf(model, file) == "Link:Boot Invalid: Invalid link: : : ");
}

// The entry as it is when the power fails before the signature is written, or with another signature
static std::string withSignature(std::string entry, const UINT32 signature = NVRAM_NVAR_ERASED_SIGNATURE)
{
    put(entry, offsetof(NVAR_ENTRY_HEADER, Signature), signature, 4);
    return entry;
}

TEST_CASE("Entries without a signature are stepped over when one with a signature follows")
{
    const std::string first = variable(0, "First", "abcd");
    const std::string cut = withSignature(variable(5, "Cut", "efgh"));
    const std::string shortest = withSignature(entryOf(VALID_DATA, "x"));
    const std::string damaged = withSignature(variable(6, "Damaged", "ijkl"), 0x4241564E);
    const std::string entries = first + cut + shortest + damaged + variable(0, "Last", "mnop") + cut;
    const UByteArray image = storeFile(entries + std::string(0x20, '\xFF') + guidOf('\x11'));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(image).empty());
    CHECK(messageCount(parser, "NVAR") == 0);
    const UModelIndex file = firstItem(model, Types::File);
    // Behind the last entry with a signature, nothing tells a cut one from other data
    CHECK(namesOf(model, file) == "Full:First Invalid: Invalid: Invalid: Full:Last Non-empty: : ");
    CHECK(model.type(model.index(5, 0, file)) == Types::Padding);
    CHECK(model.type(model.index(6, 0, file)) == Types::NvarGuidStore);
    CHECK(model.bodySize(model.index(6, 0, file)) == sizeof(EFI_GUID));

    const UModelIndex cutEntry = model.index(1, 0, file);
    CHECK(model.name(cutEntry) == UString("Invalid"));
    CHECK(model.headerSize(cutEntry) == sizeof(NVAR_ENTRY_HEADER));
    CHECK(contains(model.info(cutEntry),
                   "\nSignature: FFFFFFFFh, never finished\nAttributes: 82h (AsciiName, Valid)"));
    CHECK_FALSE(contains(model.info(cutEntry), "Variable"));
    CHECK(contains(model.info(model.index(3, 0, file)), "\nSignature: 4241564Eh, should be 5241564Eh\n"));
    CHECK_FALSE(contains(model.info(model.index(4, 0, file)), "Signature"));
    NVAR_ENTRY_RECORD entryRecord;
    REQUIRE(model.record(cutEntry, entryRecord));
    CHECK_FALSE(entryRecord.isValid);
    CHECK(entryRecord.next == NVRAM_NVAR_NO_NEXT_ENTRY);
}

TEST_CASE("Bytes that lead to no entry with a signature end the entries")
{
    const std::string last = variable(0, "Last", "abcd");
    std::string tooSmall = withSignature(entryOf(VALID_DATA, last));
    put(tooSmall, offsetof(NVAR_ENTRY_HEADER, Size), sizeof(NVAR_ENTRY_HEADER), 2);
    std::string tooLarge = withSignature(entryOf(VALID_DATA, "abcd")) + last;
    put(tooLarge, offsetof(NVAR_ENTRY_HEADER, Size), 0x1000, 2);
    // A store of more than 64 KB, in which an entry of FFFFh bytes would lead to the last one
    std::string erasedSize = withSignature(entryOf(VALID_DATA, "")) + std::string(0xFFF5, '\xFF') + last;
    put(erasedSize, offsetof(NVAR_ENTRY_HEADER, Size), 0xFFFF, 2);
    const std::string rests[] = {
        tooSmall,
        tooLarge,
        erasedSize,
        withSignature(entryOf(VALID_DATA, "abcd")) + std::string(0x40, '\xFF') + last,
        withSignature(entryOf(VALID_DATA, "abcd")),
        withSignature(entryOf(VALID_DATA, "abcd")) + "NVA",
    };
    for (size_t i = 0; i < sizeof(rests) / sizeof(rests[0]); i++) {
        CAPTURE(i);
        const UByteArray image = storeFile(variable(0, "Setup", "abcd") + rests[i] + guidOf('\x11'));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        CHECK(messageCount(parser, "NVAR") == 0);
        CHECK(countItems(model, Types::NvarEntry) == 1);
        CHECK(model.type(model.index(1, 0, firstItem(model, Types::File))) == Types::Padding);
    }
}

TEST_CASE("A damaged entry behind one without a signature is an error")
{
    std::string damaged = variable(0, "Boot", "abcd");
    put(damaged, offsetof(NVAR_ENTRY_HEADER, Size), 0x100, 2);
    const std::string front = variable(0, "Setup", "abcd") + withSignature(variable(0, "Cut", "abcd"));
    const UByteArray image = storeFile(front + damaged);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(image).empty());
    CHECK(messageCount(parser,
                       str(usprintf("NVAR entry at offset %Xh can't be parsed: its size 100h is larger",
                                    (UINT32)front.size())))
          == 1);
    CHECK(namesOf(model, firstItem(model, Types::File)) == "Full:Setup Invalid: Non-empty: : ");
}

TEST_CASE("A store begins with an entry that has a signature")
{
    const std::string store =
        withSignature(variable(0, "Cut", "abcd")) + variable(0, "Setup", "abcd") + std::string(0x20, '\xFF');
    const UByteArray guids[] = { UByteArray(16, '\x44'), NVRAM_NVAR_STORE_FILE_GUID,
                                 NVRAM_NVAR_BB_DEFAULTS_FILE_GUID };
    for (size_t i = 0; i < 3; i++) {
        CAPTURE(i);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(storeFile(store, guids[i])) == U_SUCCESS);
        CHECK(countItems(model, Types::NvarEntry) == 0);
    }
    // One in the middle doesn't keep a file of another GUID from being a store
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(storeFile(variable(0, "First", "abcd") + store, guids[0])) == U_SUCCESS);
    CHECK(namesOf(model, firstItem(model, Types::File)) == "Full:First Invalid: Full:Setup : : ");
}

TEST_CASE("A link to an entry without a signature leaves its own data the newest")
{
    const std::string newer = entryOf(VALID_DATA, "newer");
    const UINT32 distance = (UINT32)variable(0, "Boot", "old", 1).size();
    const std::string last = variable(0, "Last", "");
    const std::string line = "\nNext node: can't be used, so this data is the newest";
    for (int isCut = 0; isCut < 2; isCut++) {
        for (int isDeleted = 0; isDeleted < 2; isDeleted++) {
            CAPTURE(isCut);
            CAPTURE(isDeleted);
            std::string link = variable(0, "Boot", "old", distance);
            if (isDeleted)
                link[sizeof(NVAR_ENTRY_HEADER) - 1] &= (char)~NVRAM_NVAR_ENTRY_VALID;
            const std::string target = isCut ? withSignature(newer) : newer;
            // The second cut entry is no target
            const std::string entries = link + target + withSignature(newer) + last;
            TreeModel model;
            FfsParser parser(&model);
            REQUIRE(parser.parse(storeFile(entries + std::string(0x20, '\xFF'))) == U_SUCCESS);
            const UModelIndex index = firstItem(model, Types::NvarEntry);
            CHECK(contains(model.info(index), "\nNext node at offset: "));
            CHECK(contains(model.info(index), line) == (isCut && !isDeleted));
        }
    }
}

TEST_CASE("A damaged entry ends the store, and the ones in front of it stay")
{
    const std::string good = variable(9, "Setup", "abcd"); // Its GUID doesn't fit behind the damage
    std::string tooSmall = variable(0, "Boot", "abcd");
    put(tooSmall, 4, sizeof(NVAR_ENTRY_HEADER), 2);
    std::string tooLarge = variable(0, "Boot", "abcd");
    put(tooLarge, 4, 0x100, 2);
    const std::string rest(0x20, 'x');
    const struct {
        std::string damaged;
        const char* reason;
    } cases[] = {
        { tooSmall, "its size Ah is too small" },
        { tooLarge, "its size 100h is larger than the rest of the store" },
        { entryOf(VALID_ASCII, "name without an end"), "its name has no end" },
        { entryOf(NVRAM_NVAR_ENTRY_VALID, std::string("\0N\0a\0m\0e\0", 10)), "its name has no end" },
        { entryOf(VALID_ASCII | NVRAM_NVAR_ENTRY_GUID, std::string(15, '\0')), "its name has no end" },
        { "NVAR", "its header doesn't fit in the store" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const bool isCut = cases[i].damaged.size() < sizeof(NVAR_ENTRY_HEADER);
        std::string store = good + cases[i].damaged;
        if (!isCut)
            store += rest;
        const UByteArray image = storeFile(store);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        const std::string message =
            str(usprintf("NVAR entry at offset %Xh can't be parsed: ", (UINT32)good.size()));
        CHECK(messageCount(parser, message + cases[i].reason) == 1);
        CHECK(messageLevel(parser, message) == MessageLevels::Error);
        CHECK(messageCount(parser, "GUID store") == 0);
        const UModelIndex file = firstItem(model, Types::File);
        CHECK(model.text(model.index(0, 0, file)) == UString("Setup"));
        CHECK(model.type(model.index(1, 0, file)) == Types::Padding);

        // A raw file of another GUID isn't a store then
        TreeModel otherModel;
        FfsParser otherParser(&otherModel);
        const UByteArray otherGuid(16, '\x44');
        REQUIRE(otherParser.parse(storeFile(store, otherGuid)) == U_SUCCESS);
        CHECK(countItems(otherModel, Types::NvarEntry) == 0);
        CHECK(messageCount(otherParser, "NVAR") == 0);
    }
}

TEST_CASE("A store whose first entry is damaged stays whole")
{
    const UByteArray image = storeFile(entryOf(VALID_ASCII, "name without an end"));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(messageCount(parser, "NVAR entry at offset 0h can't be parsed: its name has no end") == 1);
    CHECK(model.rowCount(firstItem(model, Types::File)) == 0);
}

TEST_CASE("GUIDs that don't fit behind the entries are no GUID store")
{
    const std::string entries = variable(1, "Setup", "abcd");
    const struct {
        std::string rest;
        int guidStores;
        size_t messages;
    } cases[] = {
        { guidOf('\x22') + guidOf('\x11'), 1, 0 },
        { guidOf('\x22') + guidOf('\x11').substr(1), 0, 1 },
        { std::string(12, '\xFF') + guidOf('\x11'), 0, 1 },
        { "", 0, 0 }, // Nothing is left for one
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const UByteArray image = storeFile(entries + cases[i].rest);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        CHECK(countItems(model, Types::NvarEntry) == 1);
        CHECK(countItems(model, Types::NvarGuidStore) == cases[i].guidStores);
        CHECK(messageCount(parser, "GUID store with 2 GUIDs doesn't fit into the rest of the NVAR store, ignored")
              == cases[i].messages);
    }
}

TEST_CASE("GUIDs of deleted entries stay in the GUID store")
{
    const std::string entries = variable(0, "Setup", "abcd");
    const std::string used = guidOf('\x11');
    const std::string unused = guidOf('\x33') + guidOf('\x22');
    const std::string blankStart = std::string(1, '\xFF') + unused.substr(1);
    const std::string noGuid = std::string(4, '\xFF') + unused.substr(4);
    std::string most;
    while (most.size() < 255 * sizeof(EFI_GUID))
        most += guidOf('\x22');
    const std::string blank(0x40, '\xFF');
    const struct {
        std::string rest;
        UINT32 guids;
        UINT8 typeInFront;
    } cases[] = {
        { blank + used, 1, Types::FreeSpace },
        { blank + unused + used, 3, Types::FreeSpace },
        { blank + blankStart + used, 3, Types::FreeSpace },
        { blank + noGuid + used, 1, Types::Padding }, // Nor a GUID that starts with four blank bytes
        { blank + most + used, 256, Types::FreeSpace },
        { blank + guidOf('\x22') + most + used, 1, Types::Padding },   // The index of a GUID has one byte
        { unused + used, 1, Types::Padding },                          // No free space tells where they start
        { std::string(4, '\xFF') + unused + used, 1, Types::Padding }, // Can be an entry without its signature
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const UByteArray image = storeFile(entries + cases[i].rest);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        const UModelIndex guids = firstItem(model, Types::NvarGuidStore);
        REQUIRE(guids.isValid());
        CHECK((UINT32)model.bodySize(guids) == cases[i].guids * sizeof(EFI_GUID));
        CHECK(contains(model.info(guids), str(usprintf("\nGUIDs in store: %u", cases[i].guids))));
        CHECK(model.type(model.index(1, 0, firstItem(model, Types::File))) == cases[i].typeInFront);
    }
}

TEST_CASE("The data of an entry can be a store")
{
    const std::string inner = variable(0, "Inner", "abcd");
    std::string deep = inner;
    for (int i = 0; i < 40; i++)
        deep = variable(0, "Outer", deep);
    const std::string linked = variable(0, "Outer", "old", 0x14) + entryOf(VALID_DATA, inner);
    const struct {
        std::string store;
        int entries;
    } cases[] = {
        { variable(0, "Outer", inner + inner), 3 },
        { variable(0, "Outer", inner, 0x100), 1 }, // A link is an old value
        { entryOf(0, inner), 1 },
        { linked, 3 },
        { deep, 17 }, // 16 levels below the first
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const UByteArray image = storeFile(cases[i].store + std::string(0x20, '\xFF'));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        CHECK(countItems(model, Types::NvarEntry) == cases[i].entries);
    }
}

TEST_CASE("Data that isn't a store is only a problem in a file that should be one")
{
    const UByteArray otherGuid(16, '\x44');
    const UByteArray image = storeFile("no store at all, but text", NVRAM_NVAR_BB_DEFAULTS_FILE_GUID);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(messageLevel(parser, "File can't be parsed as NVAR variable store") == MessageLevels::Error);
    CHECK(model.rowCount(firstItem(model, Types::File)) == 0);

    const std::string stores[] = { "no store at all, but text", std::string(0x40, '\xFF') };
    for (size_t i = 0; i < 2; i++) {
        CAPTURE(i);
        TreeModel otherModel;
        FfsParser otherParser(&otherModel);
        REQUIRE(otherParser.parse(storeFile(stores[i], otherGuid)) == U_SUCCESS);
        CHECK(messageCount(otherParser, "NVAR") == 0);
        CHECK_FALSE(otherModel.text(firstItem(otherModel, Types::File)) == UString("NVAR store"));
    }

    TreeModel storeModel;
    FfsParser storeParser(&storeModel);
    REQUIRE(storeParser.parse(storeFile(variable(0, "Setup", "abcd") + std::string(0x20, '\xFF'), otherGuid))
            == U_SUCCESS);
    CHECK(storeModel.text(firstItem(storeModel, Types::File)) == UString("NVAR store"));
}

// A volume with a store, whose file has the state given with the bits set that were written
static std::string storeVolume(const UINT8 state, const size_t volumeSize = 0x1000)
{
    const std::string guid(NVRAM_NVAR_STORE_FILE_GUID.constData(), 16);
    const std::string store = variable(0, "Setup", "abcd") + std::string(0x20, '\xFF');
    std::string file = ffsFileWithGuid(guid, EFI_FV_FILETYPE_RAW, store);
    file[offsetof(EFI_FFS_FILE_HEADER, State)] = (char)~state;
    return ffsVolume(std::vector<std::string>(1, file), volumeSize);
}

// The numbers of the stores that are said to be in use, and of those that aren't
static std::string currentStores(const std::string & bytes)
{
    const UByteArray image = toBytes(bytes);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(image).empty());
    std::vector<UModelIndex> items(1, model.index(0, 0));
    std::string current;
    std::string others;
    char number = '1';
    for (size_t i = 0; i < items.size(); i++) {
        for (int row = 0; row < model.rowCount(items[i]); row++)
            items.push_back(model.index(row, 0, items[i]));
        if (model.type(items[i]) != Types::File || model.text(items[i]) != UString("NVAR store"))
            continue;
        if (contains(model.info(items[i]), "\nCurrent copy: Yes"))
            current += number;
        if (contains(model.info(items[i]), "\nCurrent copy: No"))
            others += number;
        number++;
    }
    return current + "/" + others;
}

TEST_CASE("The states of two stores tell which one the firmware uses")
{
    const struct {
        UINT8 first;
        UINT8 second;
        const char* expected;
    } cases[] = {
        { 0x07, 0x07, "1/2" },                                               // Both as they were built
        { 0x07, 0x0F, "1/2" },                                               // Marked for an update
        { 0x0F, 0x07, "2/1" }, { 0x0F, 0x0F, "1/2" }, { 0x0F, 0x1F, "1/2" }, // Deleted
        { 0x1F, 0x0F, "2/1" }, { 0x1F, 0x07, "2/1" }, { 0x1F, 0x1F, "1/2" },
        { 0x07, 0x03, "1/2" },                        // The data were never finished
        { 0x03, 0x1F, "2/1" }, { 0x27, 0x07, "2/1" }, // The header is invalid
        { 0x07, 0x27, "1/2" }, { 0x47, 0x1F, "2/1" }, // Bits that are never written
        { 0x03, 0x03, "/" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        CHECK(currentStores(storeVolume(cases[i].first) + storeVolume(cases[i].second)) == cases[i].expected);
    }

    // In flash that erases to 00h, the bits of the state aren't inverted
    std::string first = storeVolume((UINT8)~0x0F);
    std::string second = storeVolume((UINT8)~0x07);
    stateErasePolarity0(first);
    stateErasePolarity0(second);
    CHECK(currentStores(first + second) == "2/1");
}

// An Intel image with a volume in the BIOS region, and another one in a second region, which begins at the block
// given
static std::string intelImageWithVolumes(const std::string & first, const std::string & second,
                                         const UINT16 secondBlock)
{
    std::vector<std::vector<UINT16>> regions;
    regions.push_back(region(Subtypes::BiosRegion, 1, 1));
    regions.push_back(region(Subtypes::Bios2Region, secondBlock, secondBlock));
    return padTo(intelDescriptor(regions) + first, 0x1000 * (size_t)secondBlock, '\xFF') + second;
}

TEST_CASE("Only two stores in volumes that belong together are copies of each other")
{
    const std::string first = storeVolume(0x0F);
    const std::string second = storeVolume(0x07);
    CHECK(currentStores(first) == "/");
    CHECK(currentStores(first + second + second) == "/");
    CHECK(currentStores(first + storeVolume(0x07, 0x2000)) == "/");
    // The gap between the volumes doesn't matter
    CHECK(currentStores(first + ffsVolume(std::vector<std::string>(), 0x800) + second) == "2/1");

    // In two regions without a gap between them, and with one
    CHECK(currentStores(intelImageWithVolumes(first, second, 2)) == "2/1");
    CHECK(currentStores(intelImageWithVolumes(first, second, 3)) == "/");

    // Each in a volume of its own, as in an image that holds two whole ones
    const std::string inner[] = { first, second };
    std::vector<std::string> outer;
    for (size_t i = 0; i < 2; i++)
        outer.push_back(ffsFile((UINT8)(0x50 + i), EFI_FV_FILETYPE_FIRMWARE_VOLUME_IMAGE,
                                ffsSection(EFI_SECTION_FIRMWARE_VOLUME_IMAGE, inner[i])));
    CHECK(currentStores(ffsVolume(outer)) == "/");

    // A store in compressed data isn't one that the firmware writes to
    const std::string packed = ffsFile(0x52, EFI_FV_FILETYPE_FIRMWARE_VOLUME_IMAGE,
                                       zlibSection(ffsSection(EFI_SECTION_FIRMWARE_VOLUME_IMAGE, second)));
    CHECK(currentStores(first + second + ffsVolume(std::vector<std::string>(1, packed))) == "2/1");
    CHECK(currentStores(first + ffsVolume(std::vector<std::string>(1, packed))) == "/");
}

TEST_SUITE_END();

}
