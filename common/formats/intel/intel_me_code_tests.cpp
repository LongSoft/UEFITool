/* intel_me_code_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the parser of ME 6 to 10 code partitions and of ME 6 and 7 update images.
 */

#include <cstddef>
#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffsparser.h"
#include "../../messages.h"
#include "../../parsercontext.h"
#include "../../parserinvariants.h"
#include "../../records.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "intel_me_code.h"

namespace {

TEST_SUITE_BEGIN("intel_me_code");

// Checks that the two entries of the update partition record their hashes of FTPR and NFTP
static void checkUpdateHashes(const TreeModel & model, const UINT8 lastResult)
{
    const std::vector<UModelIndex> partitions = childrenOf(model, model.index(0, 0));
    REQUIRE(partitions.size() == 3);
    const std::vector<UModelIndex> entries = childrenOf(model, model.index(0, 0, partitions[0]));
    size_t count = 0;
    for (size_t i = 0; i < entries.size(); i++) {
        const std::vector<INTEGRITY_RECORD> found = integrityOf(model, entries[i]);
        // The update partition can have a module of its own
        if (found.empty() || found[0].mechanism != IntegrityMechanisms::MePartitionHash)
            continue;
        count++;
        REQUIRE(found.size() == 1);
        REQUIRE(count <= 2);
        CHECK(str(model.name(entries[i])) == "$UDC");
        const UINT8 result = count == 2 ? lastResult : (UINT8)IntegrityResults::Valid;
        CHECK(found[0].result == result);
        CHECK(found[0].offset == model.base(partitions[count]));
        CHECK(found[0].size == model.fullSize(partitions[count]));
    }
    CHECK(count == 2);
}

TEST_CASE("An ME 6 update image holds the partitions its update partition names, with their hashes checked")
{
    const UByteArray image = toBytes(me6UpdateImage());
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex root = model.index(0, 0);
    CHECK(model.type(root) == Types::Image);
    CHECK(model.subtype(root) == Subtypes::MeUpdateImage);
    CHECK(str(model.info(root)).find("Version: 6.2.50.1062") != std::string::npos);
    const std::vector<UModelIndex> partitions = childrenOf(model, root);
    REQUIRE(partitions.size() == 3);
    const char* names[] = { "UPDP", "FTPR", "NFTP" };
    for (size_t i = 0; i < 3; i++) {
        CHECK(model.type(partitions[i]) == Types::MePartition);
        CHECK(model.subtype(partitions[i]) == Subtypes::CodeFptPartition);
        CHECK(str(model.name(partitions[i])) == names[i]);
        CHECK(model.offset(partitions[i]) == i * 0x1000);
        CHECK(model.fullSize(partitions[i]) == 0x1000);
    }
    CHECK(str(model.info(partitions[1])).find("\nHash: valid\n  Stored hash: ") != std::string::npos);
    checkUpdateHashes(model, IntegrityResults::Valid);
    CHECK(ParserInvariants(&model).verify(image).empty());

    // A partition whose bytes changed says so
    std::string changed = me6UpdateImage();
    changed[0x2F00] = 'x';
    TreeModel changedModel;
    FfsParser changedParser(&changedModel);
    REQUIRE(changedParser.parse(toBytes(changed)) == U_SUCCESS);
    CHECK(str(changedModel.info(childrenOf(changedModel, changedModel.index(0, 0))[2])).find("\nHash: invalid\n")
          != std::string::npos);
    CHECK(hasMessage(changedParser, "NFTP partition hash is invalid"));
    checkUpdateHashes(changedModel, IntegrityResults::Invalid);
}

TEST_CASE("An ME 6 update image holds the glue partition its update partition places")
{
    const UByteArray image = toBytes(me6UpdateImage(true));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const std::vector<UModelIndex> partitions = childrenOf(model, model.index(0, 0));
    REQUIRE(partitions.size() == 4);
    CHECK(model.type(partitions[3]) == Types::MePartition);
    CHECK(model.subtype(partitions[3]) == Subtypes::GlutFptPartition);
    CHECK(str(model.name(partitions[3])) == "GLUT");
    CHECK(model.offset(partitions[3]) == 0x3000);
    CHECK(model.fullSize(partitions[3]) == 0x800);
    CHECK(ParserInvariants(&model).verify(image).empty());

    // A glue partition past the end of the image is no ME update image
    TreeModel cutModel;
    FfsParser cutParser(&cutModel);
    (void)cutParser.parse(toBytes(me6UpdateImage(true).substr(0, 0x3400)));
    CHECK(cutModel.subtype(cutModel.index(0, 0)) == Subtypes::UefiImage);
}

TEST_CASE("The only module of an ME 6 update partition has its first extension right behind its entry")
{
    const std::string entry = meModuleEntry("UPDATE", std::string(0x100, 'u'), 0x400, 0x100, 0, 0x60);
    const std::string plain = me6UpdateImage();
    // The extensions move by the size of the entry, and the offsets of the partitions count from them
    std::string image = plain.substr(0, 0x290) + entry + plain.substr(0x290, 0x1000 - 0x290 - entry.size());
    image += plain.substr(0x1000);
    LE_UINT32 manifestSize = 0;
    memcpy(&manifestSize, plain.data() + offsetof(CPD_MANIFEST_HEADER, Size), sizeof(manifestSize));
    put(image, offsetof(CPD_MANIFEST_HEADER, Size), manifestSize + entry.size() / 4, 4);
    put(image, offsetof(CPD_MANIFEST_HEADER, Reserved1), 1, 4);
    for (size_t i = 0; i < 2; i++) {
        const size_t extension = 0x290 + entry.size() + i * sizeof(ME_UDC_ENTRY);
        put(image, extension + offsetof(ME_UDC_ENTRY, Offset), 0x1000 * (i + 1) - extension, 4);
    }
    image.replace(0x400, 0x100, std::string(0x100, 'u'));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(image)) == U_SUCCESS);
    const std::vector<UModelIndex> partitions = childrenOf(model, model.index(0, 0));
    REQUIRE(partitions.size() == 3);
    const std::vector<std::string> entries = childItems(model, model.index(0, 0, partitions[0]));
    REQUIRE(entries.size() == 4);
    CHECK(entries[0] == "UPDATE 290h 60h");
    CHECK(entries[1] == "$UDC 2F0h 44h");
    CHECK(entries[2] == "$UDC 334h 44h");
    CHECK(entries[3] == "$GLT 378h 10h");
    checkUpdateHashes(model, IntegrityResults::Valid);
    CHECK(parser.getMessages().empty());
    CHECK(ParserInvariants(&model).verify(toBytes(image)).empty());
}

TEST_CASE("An ME 7 update image holds its partitions by the code sizes of their manifests")
{
    // FTPR's code ends at 1800h, and NFTP starts at the next 1000h boundary, after FFh bytes. The code size leaves
    // out the manifest in front of the code
    const std::string ftprManifest = meManifest("FTPR", mcpExtension(0x1800 - 0x2C8, 0x2C8));
    const std::string nftpManifest = meManifest("NFTP", mcpExtension(0x1000 - 0x2C8, 0x2C8));
    const UByteArray image =
        toBytes(padTo(padTo(ftprManifest, 0x1800, 'f'), 0x2000, '\xFF') + padTo(nftpManifest, 0x1000, 'n'));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex root = model.index(0, 0);
    CHECK(model.subtype(root) == Subtypes::MeUpdateImage);
    const std::vector<UModelIndex> children = childrenOf(model, root);
    REQUIRE(children.size() == 3);
    CHECK(str(model.name(children[0])) == "FTPR");
    CHECK(model.fullSize(children[0]) == 0x1800);
    CHECK(model.type(children[1]) == Types::Padding);
    CHECK(str(model.name(children[2])) == "NFTP");
    CHECK(model.offset(children[2]) == 0x2000);
    CHECK(model.fullSize(children[2]) == 0x1000);
    CHECK(str(model.info(children[0])).find("Code size: 1538h (5432)") != std::string::npos);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("A manifest whose partitions can't be found is no ME update image")
{
    // An entry leading to bytes without a manifest, and a code partition without a code size
    std::string image = me6UpdateImage();
    image.replace(0x2000 + 0x1C, 4, "$XXX");
    CHECK(rootSubtype(image) == Subtypes::UefiImage);
    CHECK(rootSubtype(padTo(meManifest("FTPR", std::string()), 0x2000, 'f')) == Subtypes::UefiImage);
}

TEST_CASE("A code partition of ME 6 to 10 shows its manifest and modules")
{
    const std::string partition = meCodePartition(false);
    TreeModel model;
    std::vector<std::string> messages;
    const UModelIndex index = parseMeCodePartition(partition, model, messages);
    REQUIRE(index.isValid());
    CHECK(messages.empty());
    CHECK(str(model.info(index)).find("Version: 6.2.50.1062\nModules: 4") != std::string::npos);
    const std::vector<std::string> items = childItems(model, index);
    REQUIRE(items.size() == 8);
    CHECK(items[0] == "Manifest 0h 4D8h");
    CHECK(items[1] == "Padding 4D8h 128h");
    CHECK(items[2] == "Chunk table 600h 50h");
    CHECK(items[3] == "Huffman data 650h 100h");
    CHECK(items[4].find("HOSTCOMM 750h ") == 0);
    CHECK(items[5].find("Padding ") == 0);
    CHECK(items[6] == "TDT 900h 80h");
    CHECK(items[7] == "Padding 980h 680h");
    const std::vector<UModelIndex> children = childrenOf(model, index);

    // The manifest holds an entry for each module, a blank one and the extensions
    CHECK(model.type(children[0]) == Types::MeModule);
    CHECK(model.subtype(children[0]) == Subtypes::ManifestMeModule);
    const std::vector<std::string> entries = childItems(model, children[0]);
    REQUIRE(entries.size() == 7);
    CHECK(entries[0] == "BUP 290h 60h");
    CHECK(entries[3] == "TDT 3B0h 60h");
    CHECK(entries[4] == "Padding 410h 60h");
    CHECK(entries[5] == "$MCP 470h 44h");
    CHECK(entries[6] == "$UPV 4B4h 24h");
    const std::vector<UModelIndex> entryItems = childrenOf(model, children[0]);
    CHECK(model.type(entryItems[0]) == Types::MeManifestEntry);
    CHECK(model.subtype(entryItems[0]) == Subtypes::ModuleMeManifestEntry);
    const std::string entry = str(model.info(entryItems[0]));
    CHECK(entry.find("Compression algorithm: Huffman\nModule offset: 600h\nPacked size: 80h (128)\n"
                     "Code size: 400h (1024)\nMemory size: 1234h (4660)\nMemory address: 20040000h\n"
                     "Entry point: 20041000h\nFlags: 0003C016h\nUnknown: 3h\nImage hash: ")
          != std::string::npos);
    CHECK(model.subtype(entryItems[5]) == Subtypes::ExtensionMeManifestEntry);
    const std::string sizes = str(model.info(entryItems[5]));
    CHECK(sizes.find("Code size: B28h (2856)\nManifest size: 4D8h (1240)\nPartition offset: 1000h\n"
                     "Partition version: 10001h\nCode hash: ")
          != std::string::npos);
    CHECK(sizes.find("\nCode hash: valid\n  Stored hash: ") != std::string::npos);
    CHECK(str(model.info(entryItems[6])).find("LOCL version: 1h\nMDMV version: 10001h") != std::string::npos);

    CHECK(model.subtype(children[2]) == Subtypes::ChunkTableMeModule);
    CHECK(str(model.info(children[2]))
              .find("Chunks: 4\nChunk size: 400h (1024)\nMemory address: 10D00000h\nData offset: 1650h\n"
                    "Data size: 100h (256)\nChipset: PCH A0")
          != std::string::npos);
    CHECK(model.subtype(children[3]) == Subtypes::HuffmanDataMeModule);
    CHECK(str(model.info(children[3])).find("Compression algorithm: Huffman") != std::string::npos);

    // An LZMA module holds its unpacked data, and the hash covers that
    CHECK(model.type(children[4]) == Types::MeModule);
    CHECK(model.subtype(children[4]) == Subtypes::CodeMeModule);
    CHECK(str(model.info(children[4])).find("Compression algorithm: LZMA") != std::string::npos);
    CHECK(str(model.info(children[4])).find("\nImage hash: valid for the uncompressed data\n  Stored hash: ")
          != std::string::npos);
    CHECK(model.rowCount(children[4]) == 0);
    CHECK(model.uncompressedData(children[4]) == toBytes(unpackedCseModule()));
    CHECK(str(model.info(children[6])).find("Compression algorithm: None\nImage hash: valid\n  Stored hash: ")
          != std::string::npos);
}

// Checks that an item holds one hash over the bytes given
static void checkRecordedHash(const TreeModel & model, const UModelIndex & source, const UINT8 mechanism,
                              const UINT8 result, const UINT32 offset, const UINT32 size)
{
    const std::vector<INTEGRITY_RECORD> found = integrityOf(model, source);
    REQUIRE(found.size() == 1);
    CHECK(found[0].mechanism == mechanism);
    CHECK(found[0].algorithm == TCG_HASH_ALGORITHM_ID_SHA256);
    CHECK(found[0].result == result);
    CHECK(found[0].offset == offset);
    CHECK(found[0].size == size);
}

TEST_CASE("A code partition of ME 6 to 10 ends with its last module or the code that its hash covers")
{
    const size_t sizes = 0x470;
    std::string partition = meCodePartition(false);
    REQUIRE(partition.substr(sizes, 4) == "$MCP");
    const UINT32 manifestSize = 0x4D8;
    const struct {
        UINT32 codeSize;
        UINT32 huffmanSize; // Of the data behind the chunk table, which ends at 650h
        UINT32 end;
    } cases[] = { { 0x900 - manifestSize, 0x100, 0x980 },
                  { 0xA00 - manifestSize, 0x100, 0xA00 },
                  { 0x900 - manifestSize, 0x500, 0xB50 } };
    for (size_t i = 0; i < 3; i++) {
        CAPTURE(i);
        put(partition, sizes + offsetof(ME_MCP_EXTENSION, CodeSize), cases[i].codeSize, 4);
        put(partition, 0x600 + offsetof(ME_CHUNK_TABLE_HEADER, DataSize), cases[i].huffmanSize, 4);
        TreeModel model;
        std::vector<std::string> messages;
        const UModelIndex index = parseMeCodePartition(partition, model, messages);
        REQUIRE(index.isValid());
        CHECK(model.fullSize(index) == cases[i].end);
        CHECK(str(model.info(index)).find("\nReserved size: 1000h (4096)") != std::string::npos);
    }

    // Without the chunk table, nothing tells where the Huffman modules end
    partition.replace(0x600, 4, "XXXX");
    TreeModel model;
    std::vector<std::string> messages;
    CHECK(model.fullSize(parseMeCodePartition(partition, model, messages)) == 0x1000);
}

TEST_CASE("The entries of an ME code partition's manifest record what their hashes cover")
{
    // As it is, with a changed byte in the stored module, with LZMA data that doesn't unpack or unpacks to
    // nothing, with both modules erased, and with another hash of the LZMA module in the manifest
    std::string partitions[6];
    for (size_t i = 0; i < 6; i++)
        partitions[i] = meCodePartition(false);
    partitions[1][0x910] = 'x';
    partitions[2].replace(0x750, 0x20, std::string(0x20, 'x'));
    partitions[3].replace(0x750, 0x20, std::string(0x20, '\0'));
    partitions[4].replace(0x750, 0x230, std::string(0x230, '\xFF'));
    partitions[5][0x290 + 2 * 0x60 + offsetof(ME_MODULE_ENTRY, Hash)] ^= 1;
    const UINT8 valid = IntegrityResults::Valid;
    const UINT8 invalid = IntegrityResults::Invalid;
    const UINT8 notVerified = IntegrityResults::NotVerified;
    const UINT8 packed[] = { valid, valid, notVerified, notVerified, notVerified, invalid };
    const UINT8 stored[] = { valid, invalid, valid, valid, notVerified, valid };
    const UINT8 code[] = { valid, invalid, invalid, invalid, invalid, valid };
    for (size_t i = 0; i < 6; i++) {
        CAPTURE(i);
        TreeModel model;
        std::vector<std::string> messages;
        const UModelIndex index = parseMeCodePartition(partitions[i], model, messages);
        REQUIRE(index.isValid());
        const UINT32 base = model.base(index);
        const std::vector<UModelIndex> children = childrenOf(model, index);
        REQUIRE(children.size() == 8);
        const std::vector<UModelIndex> entries = childrenOf(model, children[0]);
        REQUIRE(entries.size() == 7);
        checkRecordedHash(model, entries[2], IntegrityMechanisms::MeModuleHash, packed[i], base + 0x750,
                          model.fullSize(children[4]));
        checkRecordedHash(model, entries[3], IntegrityMechanisms::MeModuleHash, stored[i], base + 0x900, 0x80);
        checkRecordedHash(model, entries[5], IntegrityMechanisms::MePartitionHash, code[i], base + 0x4D8, 0xB28);
        // The chunks of Huffman modules are mixed, so nothing tells which bytes the hash of one covers
        CHECK(integrityOf(model, entries[0]).empty());
        const std::string erased = "\nImage hash: not verified, the module is erased";
        CHECK((str(model.info(children[6])).find(erased) != std::string::npos) == (i == 4));
    }
}

TEST_CASE("The hashes of an ME code partition in decompressed data are verified, but not recorded")
{
    TreeModel model;
    ParserContext context(&model);
    const UByteArray partition = toBytes(meCodePartition(false));
    const UByteArray packed = toBytes(std::string(0x100, 'p'));
    context.reset(packed);
    const UModelIndex section = model.addItem(0, Types::Section, 0, UString("section"), UString(), UString(),
                                              UByteArray(), packed, UByteArray(), Fixed);
    model.setUncompressedData(section, partition);
    model.setCompressed(section, true);
    const UModelIndex unpacked = model.addItem(0, Types::MePartition, 0, UString("unpacked"), UString(), UString(),
                                               UByteArray(), partition, UByteArray(), Movable, section);
    model.setCompressed(unpacked, true);
    parseMeCodePartition(context, partition, unpacked);
    const std::vector<UModelIndex> children = childrenOf(model, unpacked);
    REQUIRE(children.size() == 8);
    CHECK(str(model.info(children[6])).find("\nImage hash: valid") != std::string::npos);
    const std::vector<UModelIndex> entries = childrenOf(model, children[0]);
    for (size_t i = 0; i < entries.size(); i++)
        CHECK(integrityOf(model, entries[i]).empty());
    CHECK(context.messageCount() == 0);
}

TEST_CASE("A code partition of TXE 1 and 2 shows its modules")
{
    // With one module, the blank entry tells how long entries are
    std::string single = meCodePartition(true);
    put(single, 0x20, 1, 4);
    single.replace(0x290 + 0x80, 0x80, std::string(0x80, '\xFF'));
    const std::string partitions[] = { meCodePartition(true), single };
    for (size_t i = 0; i < 2; i++) {
        TreeModel model;
        std::vector<std::string> messages;
        const UModelIndex index = parseMeCodePartition(partitions[i], model, messages);
        REQUIRE(index.isValid());
        CHECK(messages.empty());
        const std::vector<UModelIndex> children = childrenOf(model, index);
        const int childCount = i == 0 ? 6 : 4;
        REQUIRE(children.size() == childCount);
        const std::vector<std::string> entries = childItems(model, children[0]);
        const int entryCount = i == 0 ? 5 : 4;
        REQUIRE(entries.size() == entryCount);
        CHECK(entries[0] == "HOSTCOMM 290h 80h");
        const int paddingEntry = i == 0 ? 2 : 1;
        const char* expectedPadding = i == 0 ? "Padding 390h 80h" : "Padding 310h 100h";
        CHECK(entries[paddingEntry] == expectedPadding);
        const int mcpEntry = i == 0 ? 3 : 2;
        CHECK(entries[mcpEntry] == "$MCP 410h 44h");
        CHECK(str(model.info(children[2])).find("\nImage hash: valid for the uncompressed data\n  Stored hash: ")
              != std::string::npos);
        CHECK(model.rowCount(children[2]) == 0);
        CHECK(model.uncompressedData(children[2]) == toBytes(unpackedCseModule()));
    }
}

TEST_CASE("The name of the one module in a LOCL or WCOD partition of ME 6 to 10 is its Text")
{
    const struct {
        const char* partition;
        const char* module;
        UINT32 modules;
        const char* text;
    } cases[] = {
        { "LOCL", "LOCL_FR", 1, "LOCL_FR" },
        { "WCOD", "WCOD_PUMA", 1, "WCOD_PUMA" },
        { "LOCL", "LOCL_FR", 2, "" },
        { "IGRT", "IGRT_BUP", 1, "" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string partition = meCodePartition(true);
        if (cases[i].modules == 1)
            partition.replace(0x290 + 0x80, 0x80, std::string(0x80, '\xFF'));
        put(partition, 0x20, cases[i].modules, 4);
        partition.replace(0x284, 4, cases[i].partition);
        partition.replace(0x294, 16, (cases[i].module + std::string(16, '\0')).substr(0, 16));
        TreeModel model;
        std::vector<std::string> messages;
        const UModelIndex index = parseMeCodePartition(partition, model, messages);
        REQUIRE(index.isValid());
        CHECK(messages.empty());
        CHECK(str(model.text(index)) == cases[i].text);
        const std::string line = std::string("\nModule name: ") + cases[i].module;
        CHECK((str(model.info(index)).find(line) != std::string::npos) == (i < 2));
    }
}

TEST_CASE("Damaged modules of an ME code partition get a message, erased ones don't")
{
    // A changed byte in the stored module
    std::string changed = meCodePartition(false);
    changed[0x910] = 'x';
    // LZMA data that doesn't unpack
    std::string broken = meCodePartition(false);
    broken.replace(0x750, 0x20, std::string(0x20, 'x'));
    // LZMA data that unpacks to nothing
    std::string empty = meCodePartition(false);
    empty.replace(0x750, 0x20, std::string(0x20, '\0'));
    // A changed byte in the Huffman data, which only the hash of all the code covers
    std::string huffman = meCodePartition(false);
    huffman[0x700] = 'x';
    // A module that ends behind the partition, and one that starts in another module
    std::string outside = meCodePartition(false);
    put(outside, 0x290 + 3 * 0x60 + 0x38, 0xFC0, 4);
    std::string inside = meCodePartition(false);
    put(inside, 0x290 + 3 * 0x60 + 0x38, 0x760, 4);
    const struct {
        std::string partition;
        std::vector<std::string> expected;
    } cases[] = { { changed, { "Module doesn't match its image hash" } },
                  { broken, { "Decompression failed" } },
                  { empty, { "Decompressed data is empty" } },
                  { huffman, { "Code hash of the partition is invalid" } },
                  { outside, { "TDT doesn't fit into its partition, skipped" } },
                  { inside, { "TDT starts in another module, skipped" } } };
    for (size_t i = 0; i < 6; i++) {
        CAPTURE(i);
        TreeModel model;
        std::vector<std::string> messages;
        REQUIRE(parseMeCodePartition(cases[i].partition, model, messages).isValid());
        REQUIRE(messages.size() == cases[i].expected.size());
        for (size_t j = 0; j < messages.size(); j++) {
            bool found = false;
            for (size_t k = 0; k < messages.size(); k++)
                found = found || messages[k].find(cases[i].expected[j]) != std::string::npos;
            CHECK(found);
        }
    }

    // Tools that clean an ME erase whole modules, which makes the code hash invalid as well
    std::string erased = meCodePartition(false);
    erased.replace(0x750, 0x1B0, std::string(0x1B0, '\xFF'));
    TreeModel model;
    std::vector<std::string> messages;
    const UModelIndex index = parseMeCodePartition(erased, model, messages);
    REQUIRE(index.isValid());
    CHECK(messages.empty());
    const std::vector<std::string> items = childItems(model, index);
    REQUIRE(items.size() == 8);
    CHECK(items[4].find("HOSTCOMM 750h ") == 0);
    const UModelIndex manifest = model.index(0, 0, index);
    CHECK(str(model.info(model.index(5, 0, manifest))).find("\nCode hash: invalid\n  Stored hash: ")
          != std::string::npos);
}

TEST_CASE("Huffman modules of an ME code partition without a chunk table stay a padding")
{
    std::string partition = meCodePartition(false);
    partition.replace(0x600, 4, "XXXX");
    TreeModel model;
    std::vector<std::string> messages;
    const UModelIndex index = parseMeCodePartition(partition, model, messages);
    REQUIRE(index.isValid());
    const std::vector<std::string> items = childItems(model, index);
    REQUIRE(items.size() == 6);
    CHECK(items[0] == "Manifest 0h 4D8h");
    CHECK(items[1] == "Padding 4D8h 278h");
    CHECK(items[2].find("HOSTCOMM 750h ") == 0);
}

TEST_SUITE_END();

}
