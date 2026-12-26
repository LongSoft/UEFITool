/* amd_apcb_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The file with the keys that Insyde's firmware verifies updates with.
 */

#include <string>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/parsed_image.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffsparser.h"
#include "../../parserinvariants.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "amd_apcb.h"
#include "amd_psp_directory.h"

namespace {

TEST_SUITE_BEGIN("amd_apcb");

static const UINT32 GROUP_MEMORY = 0x1704;
static const UINT32 GROUP_TOKENS = 0x3000;
static const UINT32 APCB_OFFSET = 0x24000;
static const UINT32 APCB_FILE_SIZE = 0x400;
static const char* const CHECKSUM_MESSAGE = "Checksum of the APCB is invalid";

static std::string entryOf(const UINT32 group, const UINT32 type, const std::string & data, const UINT32 unit = 0,
                           const UINT32 keySize = 0)
{
    std::string bytes(sizeof(AMD_APCB_ENTRY_HEADER), '\0');
    put(bytes, offsetof(AMD_APCB_ENTRY_HEADER, GroupId), group, 2);
    put(bytes, offsetof(AMD_APCB_ENTRY_HEADER, TypeId), type, 2);
    put(bytes, offsetof(AMD_APCB_ENTRY_HEADER, Size), bytes.size() + data.size(), 2);
    put(bytes, offsetof(AMD_APCB_ENTRY_HEADER, UnitSize), unit, 1);
    put(bytes, offsetof(AMD_APCB_ENTRY_HEADER, PriorityMask), 0x20, 1);
    put(bytes, offsetof(AMD_APCB_ENTRY_HEADER, KeySize), keySize, 1);
    put(bytes, offsetof(AMD_APCB_ENTRY_HEADER, BoardMask), 0xFFFF, 2);
    return bytes + data;
}

static std::string groupOf(const std::string & signature, const UINT32 id, const std::string & entries)
{
    std::string bytes(sizeof(AMD_APCB_GROUP_HEADER), '\0');
    bytes.replace(0, signature.size(), signature);
    put(bytes, offsetof(AMD_APCB_GROUP_HEADER, GroupId), id, 2);
    put(bytes, offsetof(AMD_APCB_GROUP_HEADER, HeaderSize), bytes.size(), 2);
    put(bytes, offsetof(AMD_APCB_GROUP_HEADER, Version), 1, 2);
    put(bytes, offsetof(AMD_APCB_GROUP_HEADER, Size), bytes.size() + entries.size(), 4);
    return bytes + entries;
}

static std::string apcbOf(const std::string & groups, const UINT32 headerSize = 0x80,
                          const bool hasChecksum = true)
{
    std::string bytes(headerSize, '\0');
    bytes.replace(0, 4, "APCB");
    put(bytes, offsetof(AMD_APCB_HEADER, HeaderSize), headerSize, 2);
    put(bytes, offsetof(AMD_APCB_HEADER, Version), 0x30, 2);
    put(bytes, offsetof(AMD_APCB_HEADER, Size), bytes.size() + groups.size(), 4);
    put(bytes, offsetof(AMD_APCB_HEADER, UniqueInstance), 0x1234, 4);
    bytes += groups;
    if (hasChecksum)
        putChecksum8(bytes, offsetof(AMD_APCB_HEADER, Checksum));
    return bytes;
}

static std::string twoGroups()
{
    return groupOf("MEMG", GROUP_MEMORY, entryOf(GROUP_MEMORY, 0x30, "data") + entryOf(GROUP_MEMORY, 0x31, ""))
        + groupOf("TOKN", GROUP_TOKENS, entryOf(GROUP_TOKENS, 4, std::string(0x18, 't'), 8));
}

// The image of a BIOS directory whose entry of the type leads to the bytes given
static UByteArray imageOf(const std::string & apcb, const UINT8 type = AMD_BIOS_APCB)
{
    std::string entry(sizeof(AMD_BIOS_DIRECTORY_ENTRY), '\0');
    put(entry, offsetof(AMD_BIOS_DIRECTORY_ENTRY, Type), type, 1);
    put(entry, offsetof(AMD_BIOS_DIRECTORY_ENTRY, Size), APCB_FILE_SIZE, 4);
    put(entry, offsetof(AMD_BIOS_DIRECTORY_ENTRY, AddressMode), 0xFFFC0000 + APCB_OFFSET, 8);
    put(entry, offsetof(AMD_BIOS_DIRECTORY_ENTRY, Destination), 0xFFFFFFFFFFFFFFFFULL, 8);
    std::string bytes(0x40000, '\xFF');
    placeAmdDirectories(bytes, std::vector<std::string>(1, entry));
    bytes.replace(APCB_OFFSET, apcb.size(), apcb);
    return toBytes(bytes);
}

TEST_CASE("An APCB shows its groups and their entries, and what follows it is padding")
{
    const UINT8 types[] = { AMD_BIOS_APCB, AMD_BIOS_APCB_BK };
    for (size_t i = 0; i < sizeof(types) / sizeof(types[0]); i++) {
        CAPTURE(i);
        const std::string bytes = apcbOf(twoGroups());
        const UByteArray image = imageOf(bytes, types[i]);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        const UModelIndex block = firstItem(model, Types::ApcbBlock);
        REQUIRE(block.isValid());
        CHECK(model.type(model.parent(block)) == Types::PspFile);
        CHECK(model.base(block) == APCB_OFFSET);
        CHECK(model.headerSize(block) == 0x80);
        CHECK(model.fullSize(block) == bytes.size());
        CHECK(str(model.info(block)).find("Version: 30h\nUnique instance: 1234h\nChecksum: ")
              != std::string::npos);
        CHECK(str(model.info(block)).find(", valid\nGroup count: 2") != std::string::npos);
        REQUIRE(model.rowCount(block) == 2);
        const UModelIndex memory = model.index(0, 0, block);
        const UModelIndex tokens = model.index(1, 0, block);
        CHECK(model.text(memory) == UString("MEMG"));
        CHECK(str(model.info(memory)).find("Group ID: 1704h\nVersion: 1\nEntry count: 2") != std::string::npos);
        REQUIRE(model.rowCount(memory) == 2);
        CHECK(model.text(model.index(1, 0, memory)) == UString("Type 31h (DIMMs on the SMBus)"));
        CHECK(model.body(model.index(0, 0, memory)) == toBytes("data"));
        REQUIRE(model.rowCount(tokens) == 1);
        const std::string info = str(model.info(model.index(0, 0, tokens)));
        CHECK(info.find("Tokens: 3\n") != std::string::npos);
        CHECK(info.find("Priority mask: 20h (normal)\nBoard mask: FFFFh") != std::string::npos);
        const UModelIndex rest = model.index(1, 0, model.parent(block));
        CHECK(model.type(rest) == Types::Padding);
        CHECK(model.fullSize(rest) == APCB_FILE_SIZE - bytes.size());
        CHECK_FALSE(hasMessage(parser, CHECKSUM_MESSAGE));
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

static std::string tokenOf(const UINT32 id, const UINT32 value)
{
    std::string bytes(8, '\0');
    put(bytes, 0, id, 4);
    put(bytes, 4, value, 4);
    return bytes;
}

// The text and the info of the only entry of a block
static std::string shownOf(const std::string & signature, const UINT32 group, const std::string & entry)
{
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(imageOf(apcbOf(groupOf(signature, group, entry)))) == U_SUCCESS);
    const UModelIndex index = firstItem(model, Types::ApcbEntry);
    REQUIRE(index.isValid());
    return str(model.text(index)) + "\n" + str(model.info(index));
}

TEST_CASE("The info of an APCB entry lists its tokens, with names for the known ones")
{
    const UINT32 KNOWN = 0x014FBF20;
    const UINT32 UNKNOWN = 0x014FBF21;
    const struct {
        UINT32 type;
        const char* text;
        UINT32 value;
        const char* shown;
    } cases[] = {
        { 0, "Type 0h (yes or no)\n", 1, "Yes" },
        { 0, "Type 0h (yes or no)\n", 0, "No" },
        { 0, "Type 0h (yes or no)\n", 2, "2h" },
        { 1, "Type 1h (1-byte values)\n", 0x12, "12h" },
        { 2, "Type 2h (2-byte values)\n", 0x1234, "1234h" },
        { 4, "Type 4h (4-byte values)\n", 0x12345678, "12345678h" },
        { 3, "Type 3h\n", 7, "7h" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const std::string list = tokenOf(KNOWN, cases[i].value) + tokenOf(UNKNOWN, cases[i].value);
        const std::string shown = shownOf("TOKN", GROUP_TOKENS, entryOf(GROUP_TOKENS, cases[i].type, list, 8, 4));
        CHECK(shown.find(cases[i].text) == 0);
        const std::string value = cases[i].shown;
        CHECK(shown.find("\nTokens: 2\n  MemLrdimmCapable: " + value + "\n  014FBF21h: " + value + "\n")
              != std::string::npos);
    }
}

TEST_CASE("Entries of an APCB that are no list of tokens with their numbers in front show no tokens")
{
    const std::string list = tokenOf(0x014FBF20, 1);
    const std::string otherGroup = shownOf("MEMG", GROUP_MEMORY, entryOf(GROUP_MEMORY, 4, list, 8, 4));
    CHECK(otherGroup.find("Tokens: 1\nSize of a token") != std::string::npos);
    const std::string shortKey = shownOf("TOKN", GROUP_TOKENS, entryOf(GROUP_TOKENS, 4, list, 8, 2));
    CHECK(shortKey.find("Tokens: 1\nSize of a token") != std::string::npos);
    const std::string largeUnit = shownOf("TOKN", GROUP_TOKENS, entryOf(GROUP_TOKENS, 4, list + list, 0x10, 4));
    CHECK(largeUnit.find("Tokens: 1\nSize of a token") != std::string::npos);
    std::string valueFirst = entryOf(GROUP_TOKENS, 4, list, 8, 4);
    put(valueFirst, offsetof(AMD_APCB_ENTRY_HEADER, KeyPosition), 4, 1);
    const std::string laterKey = shownOf("TOKN", GROUP_TOKENS, valueFirst);
    CHECK(laterKey.find("Tokens: 1\nSize of a token") != std::string::npos);
}

TEST_CASE("An APCB entry has the name of its type in its group, and one without a name shows the number")
{
    CHECK(shownOf("PSPG", 0x1701, entryOf(0x1701, 0x60, "d")).find("Type 60h (How the board ID is read)\n") == 0);
    CHECK(shownOf("FCHG", 0x1706, entryOf(0x1706, 0x2005, "d")).find("Type 2005h (eSPI setup of the Super I/O)\n")
          == 0);
    CHECK(shownOf("MEMG", GROUP_MEMORY, entryOf(GROUP_MEMORY, 0x60, "d")).find("Type 60h\n") == 0);
}

TEST_CASE("A wrong checksum of an APCB is an error, and one that was never filled in isn't")
{
    std::string changed = apcbOf(twoGroups());
    changed[changed.size() - 1] = 'u';
    const std::string images[] = { changed, apcbOf(twoGroups(), 0x20, false) };
    for (int i = 0; i < 2; i++) {
        CAPTURE(i);
        const UByteArray image = imageOf(images[i]);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        const UModelIndex block = firstItem(model, Types::ApcbBlock);
        REQUIRE(block.isValid());
        CHECK(hasMessage(parser, CHECKSUM_MESSAGE) == (i == 0));
        const bool isUnused = str(model.info(block)).find("Checksum: 00h, not used") != std::string::npos;
        CHECK(isUnused == (i == 1));
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("A block whose groups and entries don't fill it exactly isn't taken for an APCB")
{
    const std::string entry = entryOf(GROUP_MEMORY, 0x30, "data");
    std::string noSignature = apcbOf(twoGroups());
    noSignature[3] = 'C';
    std::string tooLarge = apcbOf(twoGroups());
    put(tooLarge, offsetof(AMD_APCB_HEADER, Size), APCB_FILE_SIZE + 1, 4);
    std::string smallHeader = apcbOf(twoGroups());
    put(smallHeader, offsetof(AMD_APCB_HEADER, HeaderSize), 0x10, 2);
    std::string cutGroup = groupOf("MEMG", GROUP_MEMORY, entry);
    put(cutGroup, offsetof(AMD_APCB_GROUP_HEADER, Size), cutGroup.size() + 1, 4);
    std::string emptyEntry = entry;
    put(emptyEntry, offsetof(AMD_APCB_ENTRY_HEADER, Size), 0, 2);
    const std::string blocks[] = { noSignature,
                                   tooLarge,
                                   smallHeader,
                                   apcbOf(""),
                                   apcbOf(cutGroup),
                                   apcbOf(groupOf("MEMG", GROUP_MEMORY, emptyEntry)),
                                   apcbOf(groupOf("MEMG", GROUP_MEMORY, entry + "rest")),
                                   apcbOf(groupOf("MEMG", GROUP_TOKENS, entry)) };
    for (size_t i = 0; i < sizeof(blocks) / sizeof(blocks[0]); i++) {
        CAPTURE(i);
        const UByteArray image = imageOf(blocks[i]);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(countItems(model, Types::ApcbBlock) == 0);
        CHECK(countItems(model, Types::PspFile) == 1);
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_SUITE_END();

}
