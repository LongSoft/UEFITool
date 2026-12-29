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
#include <cstring>
#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../crypto/sha2.h"
#include "../../ffsparser.h"
#include "../../messages.h"
#include "../../parsercontext.h"
#include "../../parsercontext.h"
#include "../../parserinvariants.h"
#include "../../rawarea.h"
#include "../../records.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "intel_fpt.h"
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
}

TEST_CASE("A glue partition that ends behind an ME 6 update image is read as far as it goes, with a message")
{
    const UByteArray image = toBytes(me6UpdateImage(true).substr(0, 0x3400));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    REQUIRE(model.subtype(model.index(0, 0)) == Subtypes::MeUpdateImage);
    const std::vector<UModelIndex> partitions = childrenOf(model, model.index(0, 0));
    REQUIRE(partitions.size() == 4);
    CHECK(model.subtype(partitions[3]) == Subtypes::GlutFptPartition);
    CHECK(model.fullSize(partitions[3]) == 0x400);
    CHECK(hasMessage(parser, "Glue partition ends 400h bytes behind the image"));
    CHECK(ParserInvariants(&model).verify(image).empty());

    // One that starts behind it is no ME update image
    TreeModel cutModel;
    FfsParser cutParser(&cutModel);
    (void)cutParser.parse(toBytes(me6UpdateImage(true).substr(0, 0x3000)));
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
              .find("Chunks: 4\nChunk size: 400h (1024)\nMemory address: 10040000h\nData offset: 1650h\n"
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
        // The chunks of Huffman modules are mixed, so the bytes that the hash of one covers are somewhere in all
        // of them
        for (size_t j = 0; j < 2; j++)
            checkRecordedHash(model, entries[j], IntegrityMechanisms::MeModuleHash, valid, base + 0x650, 0x100);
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
                                              UByteArray(), packed, UByteArray());
    model.setUncompressedData(section, partition);
    model.setCompressed(section, true);
    const UModelIndex unpacked = model.addItem(0, Types::MePartition, 0, UString("unpacked"), UString(), UString(),
                                               UByteArray(), partition, UByteArray(), section);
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

// Puts the hash of the code into the partition of meCodePartition, over codeSize bytes behind the manifest
static void sumMeCode(std::string & partition, const UINT32 codeSize = 0)
{
    const size_t extension = partition.find("$MCP");
    ME_MCP_EXTENSION sizes;
    memcpy(&sizes, partition.data() + extension, sizeof(sizes));
    if (codeSize != 0)
        sizes.CodeSize = codeSize;
    const std::string code = partition.substr(sizes.ManifestSize, sizes.CodeSize);
    sha256(code.data(), (unsigned long)code.size(), sizes.CodeHash);
    memcpy(&partition[extension], &sizes, sizeof(sizes));
}

TEST_CASE("An ME module marked as LZMA that isn't LZMA data is an info only if the partition's hash proves it")
{
    // The LZMA module is at 750h, and the three bytes behind its header are zeros in TXE
    const size_t module = 0x750;
    const size_t gap = module + 13;
    const struct {
        bool isTxe;
        size_t changed;
        size_t count;
        bool isSummed;
        UINT32 codeSize;
        bool isInfo;
    } cases[] = {
        { true, module, 0x20, true, 0, true },      { false, module, 0x20, true, 0, true },
        { true, module, 0x20, false, 0, false },    { false, module, 0x20, false, 0, false },
        { true, module, 0x20, true, 0x100, false }, { true, gap, 3, true, 0, false },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string partition = meCodePartition(cases[i].isTxe);
        partition.replace(cases[i].changed, cases[i].count, std::string(cases[i].count, 'x'));
        if (cases[i].isSummed)
            sumMeCode(partition, cases[i].codeSize);
        TreeModel model;
        std::vector<std::string> messages;
        const UModelIndex index = parseMeCodePartition(partition, model, messages);
        REQUIRE(index.isValid());
        REQUIRE(messages.size() == 1);
        const char* expected = "Decompression failed";
        if (cases[i].isInfo)
            expected = "Module is marked as LZMA, but isn't LZMA data, left packed";
        CHECK(messages[0].find(expected) == 0);
        const UModelIndex packed = model.findByBase(model.base(index) + (UINT32)module);
        REQUIRE(model.type(packed) == Types::MeModule);
        CHECK(model.hasEmptyUncompressedData(packed));
        CHECK((str(model.info(packed)).find("Image hash: not verified, ") != std::string::npos)
              == cases[i].isInfo);
        const UModelIndex manifest = model.index(0, 0, index);
        const std::vector<INTEGRITY_RECORD> found =
            integrityOf(model, itemNamed(model, UString("HOSTCOMM"), manifest));
        REQUIRE(found.size() == 1);
        CHECK(found[0].result == IntegrityResults::NotVerified);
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
    // A changed byte in a Huffman module, and one behind the last chunk, which only the hash of all the code
    // covers
    std::string huffman = meCodePartition(false);
    huffman[0x700] = 'x';
    std::string unused = meCodePartition(false);
    unused[0x74F] = 'x';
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
                  { huffman, { "Module doesn't match its image hash" } },
                  { unused, { "Code hash of the partition is invalid" } },
                  { outside, { "TDT doesn't fit into its partition, skipped" } },
                  { inside, { "TDT starts in another module, skipped" } } };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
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

// The item with the Huffman data of a partition
static UModelIndex huffmanData(const TreeModel & model, const UModelIndex & partition)
{
    const std::vector<UModelIndex> items = childrenOf(model, partition);
    for (size_t i = 0; i < items.size(); i++) {
        if (model.subtype(items[i]) == Subtypes::HuffmanDataMeModule)
            return items[i];
    }
    return UModelIndex();
}

TEST_CASE("The Huffman modules of an ME code partition are unpacked below their data")
{
    TreeModel model;
    std::vector<std::string> messages;
    const UModelIndex data = huffmanData(model, parseMeCodePartition(meCodePartition(false), model, messages));
    REQUIRE(data.isValid());
    CHECK(messages.empty());
    CHECK(str(model.info(data)).find("Compression algorithm: Huffman\nModules: 2") != std::string::npos);
    CHECK(model.uncompressedData(data) == toBytes(unpackedMe6Chunk(false) + unpackedMe6Chunk(true)));
    CHECK(model.packing(data) == COMPRESSION_ALGORITHM_HUFFMAN);
    const std::vector<std::string> items = childItems(model, data);
    REQUIRE(items.size() == 2);
    CHECK(items[0] == "BUP 0h 400h");
    CHECK(items[1] == "KERNEL 400h 400h");
    const std::string lines[] = { "Chunks: 1\nImage hash: valid\n  Stored hash: ",
                                  "Chunks: 2, 1 of them empty\nImage hash: valid\n  Stored hash: " };
    for (int i = 0; i < 2; i++) {
        CAPTURE(i);
        const UModelIndex module = model.index(i, 0, data);
        CHECK(model.type(module) == Types::MeModule);
        CHECK(model.subtype(module) == Subtypes::CodeMeModule);
        CHECK(model.compressed(module));
        CHECK(model.body(module) == toBytes(unpackedMe6Chunk(i == 1)));
        CHECK(str(model.info(module)).find("Compression algorithm: Huffman\n" + lines[i]) != std::string::npos);
    }
}

// A module in the partitions below: where its chunks start, counted from the first one of the table, how many
// bytes it claims, and what it unpacks to
struct HuffmanModule {
    std::string name;
    int firstChunk;
    UINT32 codeSize;
    std::string unpacked;
};
// The kind and the bytes of a chunk
typedef std::pair<UINT32, std::string> HuffmanChunk;

static const UINT32 HUFFMAN_OFFSET = 0x600;

// The bytes of all chunks, and their entries in a table that counts places from the one given
static std::string chunkBytes(const std::vector<HuffmanChunk> & chunks, const size_t place,
                              std::vector<UINT32> & entries)
{
    std::string bytes;
    for (size_t i = 0; i < chunks.size(); i++) {
        entries.push_back(meChunkEntry(chunks[i].first, place + bytes.size()));
        bytes += chunks[i].second;
    }
    return bytes;
}

// A code partition of 1000h bytes whose Huffman modules start with their chunk tables, or with the data when there
// are none, and a stored module behind them. The second table is for another place of the partition
static std::string huffmanPartition(const UINT16 major, const std::vector<HuffmanModule> & modules,
                                    const std::vector<HuffmanChunk> & chunks, const size_t tableCount)
{
    std::string entries;
    for (size_t i = 0; i < modules.size(); i++) {
        std::string entry = meModuleEntry(modules[i].name, modules[i].unpacked, HUFFMAN_OFFSET, 0, 1, 0x60);
        const UINT32 address = 0x20040000 + modules[i].firstChunk * ME_CHUNK_SIZE;
        put(entry, offsetof(ME_MODULE_ENTRY, MemoryAddress), address, 4);
        put(entry, offsetof(ME_MODULE_ENTRY, CodeSize), modules[i].codeSize, 4);
        entries += entry;
    }
    const size_t dataOffset =
        HUFFMAN_OFFSET + tableCount * (sizeof(ME_CHUNK_TABLE_HEADER) + chunks.size() * sizeof(UINT32));
    std::string tables;
    std::string bytes;
    for (size_t i = 0; i < tableCount || bytes.empty(); i++) {
        const size_t place = 0x1000 + i * 0x10000 + dataOffset;
        std::vector<UINT32> chunkEntries;
        bytes = chunkBytes(chunks, place, chunkEntries);
        if (i < tableCount)
            tables += meChunkTable("LLUT", chunkEntries, place, bytes.size());
    }
    const std::string stored(0x40, 's');
    entries += meModuleEntry("TDT", stored, (UINT32)(dataOffset + bytes.size()), stored.size(), 0, 0x60);
    std::string partition = meManifest("FTPR", entries + std::string(0x60, '\xFF'));
    put(partition, offsetof(CPD_MANIFEST_HEADER, Reserved1), modules.size() + 1, 4);
    put(partition, offsetof(CPD_MANIFEST_HEADER, VersionMajor), major, 2);
    return padTo(padTo(partition, HUFFMAN_OFFSET, '\xFF') + tables + bytes + stored, 0x1000, '\xFF');
}

// 400h bytes packed with the codes of ME 7 and later for code or for data, which are zeros but for the last ones
static std::string me7Chunk(const bool isData)
{
    const std::string zeros = "11111011";
    if (isData)
        return packBits(repeated(zeros, 67) + std::string(5 * 15, '0') + repeated("1111111", 4));
    return packBits(repeated(zeros, 68) + repeated("1111111", 4));
}

static std::string unpackedMe7Chunk(const bool isData)
{
    if (!isData)
        return std::string(0x3FC, '\0') + "\xD0\xD0\xD0\xD0";
    std::string unpacked(67 * 15, '\0');
    for (int i = 0; i < 5; i++)
        unpacked += std::string("\0\0\x53", 3);
    return unpacked + "\x08\x08\x08\x08";
}

TEST_CASE("The chunks of ME Huffman modules can be packed, stored, empty, cut or in front of the table")
{
    const std::string stored(ME_CHUNK_SIZE, 't');
    const std::vector<HuffmanChunk> chunks = { { ME_CHUNK_CODE, me7Chunk(false) },
                                               { ME_CHUNK_EMPTY, "" },
                                               { ME_CHUNK_STORED, stored },
                                               { ME_CHUNK_DATA, me7Chunk(true) } };
    // The first module starts two chunks before the table and ends inside a stored chunk, the second one ends
    // inside a packed one, and the third is as long as the table
    const std::vector<HuffmanModule> modules = {
        { "BUP", -2, 4 * ME_CHUNK_SIZE + 0x123, unpackedMe7Chunk(false) + stored.substr(0, 0x123) },
        { "KERNEL", 3, 0x3FF, unpackedMe7Chunk(true).substr(0, 0x3FF) },
        { "POLICY", 0, 4 * ME_CHUNK_SIZE, unpackedMe7Chunk(false) + stored + unpackedMe7Chunk(true) },
    };
    // ME 7 has one table. Server firmware comes twice in a region, with a table for each of the places
    for (size_t tableCount = 1; tableCount <= 2; tableCount++) {
        CAPTURE(tableCount);
        const UINT16 major = tableCount == 1 ? 7 : 3;
        TreeModel model;
        std::vector<std::string> messages;
        const UModelIndex index =
            parseMeCodePartition(huffmanPartition(major, modules, chunks, tableCount), model, messages);
        REQUIRE(index.isValid());
        CHECK(messages.empty());
        const std::vector<UModelIndex> items = childrenOf(model, index);
        REQUIRE(items.size() == 4 + tableCount);
        for (size_t i = 0; i < tableCount; i++) {
            CHECK(model.subtype(items[2 + i]) == Subtypes::ChunkTableMeModule);
            CHECK(model.offset(items[2 + i]) == HUFFMAN_OFFSET + i * 0x50);
            CHECK(model.fullSize(items[2 + i]) == 0x50);
        }
        const UModelIndex data = items[2 + tableCount];
        CHECK(model.subtype(data) == Subtypes::HuffmanDataMeModule);
        CHECK(model.offset(data) == HUFFMAN_OFFSET + tableCount * 0x50);
        CHECK(model.offset(items[3 + tableCount]) == model.offset(data) + model.fullSize(data));
        REQUIRE(model.rowCount(data) == (int)modules.size());
        for (size_t i = 0; i < modules.size(); i++) {
            CAPTURE(i);
            const UModelIndex module = model.index((int)i, 0, data);
            CHECK(str(model.name(module)) == modules[i].name);
            CHECK(model.body(module) == toBytes(modules[i].unpacked));
            CHECK(str(model.info(module)).find("\nImage hash: valid\n") != std::string::npos);
        }
        CHECK(str(model.info(model.index(0, 0, data))).find("Chunks: 5, 3 of them empty\n") != std::string::npos);
    }
}

TEST_CASE("Damaged Huffman modules get a message, erased ones and the NAND module of ME 6 don't")
{
    const std::string unpacked = unpackedMe6Chunk(false);
    const std::string packed = me6Chunk(false);
    const std::vector<HuffmanModule> modules = { { "BUP", 0, ME_CHUNK_SIZE, unpacked },
                                                 { "KERNEL", 1, ME_CHUNK_SIZE, unpacked } };
    const HuffmanChunk good(ME_CHUNK_CODE, packed);
    std::vector<HuffmanModule> longer = modules;
    longer[1].codeSize = 2 * ME_CHUNK_SIZE + 1;
    std::vector<HuffmanModule> wrongHash = modules;
    wrongHash[1].unpacked += "x";
    std::vector<HuffmanModule> nand = wrongHash;
    nand[1].name = "VE_FW_NAND";
    // The table is the second item, with its chunk size at 30h and the second entry at 44h
    std::string outside = huffmanPartition(6, modules, { good, good }, 1);
    put(outside, HUFFMAN_OFFSET + 0x44, meChunkEntry(ME_CHUNK_CODE, 0x1000 + HUFFMAN_OFFSET), 4);
    std::string otherSize = huffmanPartition(6, modules, { good, good }, 1);
    put(otherSize, HUFFMAN_OFFSET + offsetof(ME_CHUNK_TABLE_HEADER, ChunkSize), 0x200, 4);
    const std::string erasedBytes(packed.size(), '\xFF');
    const std::string cantUnpack = "KERNEL can't be unpacked: ";
    const struct {
        std::string partition;
        std::string message; // The only one, or none
        int modules;         // How many are unpacked
        std::string info;    // Of the data, or of the last module when all are unpacked
    } cases[] = {
        // A codeword without a known symbol, a symbol longer than what is left of the chunk, and an unknown kind
        { huffmanPartition(6, modules, { good, { ME_CHUNK_CODE, packBits("001001011110") } }, 1),
          cantUnpack + "its chunk 0 is damaged", 1, "Modules: 2" },
        { huffmanPartition(6, modules, { good, { ME_CHUNK_CODE, packBits("1111110" + repeated("1111111", 200)) } },
                           1),
          cantUnpack + "its chunk 0 is damaged", 1, "Modules: 2" },
        { huffmanPartition(6, modules, { good, { 0x10, packed } }, 1),
          cantUnpack + "its chunk 0 is of an unknown kind", 1, "Modules: 2" },
        { outside, cantUnpack + "its chunk 0 lies outside the data", 1, "Modules: 2" },
        { huffmanPartition(6, longer, { good, good }, 1), cantUnpack + "its chunk 1 isn't in the table", 1,
          "Modules: 2" },
        { huffmanPartition(6, modules, { good, { ME_CHUNK_EMPTY, "" } }, 1), cantUnpack + "it has no data", 1,
          "Modules: 2" },
        { otherSize, "Huffman modules have chunks of an unknown size, 200h", 0, "Modules: 2" },
        { huffmanPartition(6, wrongHash, { good, good }, 1), "Module doesn't match its image hash", 2,
          "Image hash: invalid" },
        { huffmanPartition(6, modules, { good, { ME_CHUNK_CODE, erasedBytes } }, 1), "", 1,
          "Modules: 2\nErased modules: KERNEL" },
        { huffmanPartition(6, nand, { good, good }, 1), "", 2,
          "Image hash: not verified, it never matches this module" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        TreeModel model;
        std::vector<std::string> messages;
        const UModelIndex index = parseMeCodePartition(cases[i].partition, model, messages);
        const UModelIndex data = huffmanData(model, index);
        REQUIRE(data.isValid());
        REQUIRE(messages.empty() == cases[i].message.empty());
        REQUIRE(messages.size() <= 1);
        if (!messages.empty())
            CHECK(messages[0].find(cases[i].message) != std::string::npos);
        REQUIRE(model.rowCount(data) == cases[i].modules);
        CHECK(model.holdsUnpackedData(data) == (cases[i].modules > 0));
        CHECK(model.packing(data) == COMPRESSION_ALGORITHM_HUFFMAN);
        UModelIndex described = data;
        if (cases[i].modules == 2)
            described = model.index(1, 0, data);
        CHECK(str(model.info(described)).find(cases[i].info) != std::string::npos);
        // Only a module that was unpacked and has a wrong hash is invalid. The rest can't be verified
        const std::vector<INTEGRITY_RECORD> found =
            integrityOf(model, model.index(1, 0, model.index(0, 0, index)));
        REQUIRE(found.size() == 1);
        const bool isInvalid = cases[i].info == "Image hash: invalid";
        const UINT8 result = isInvalid ? IntegrityResults::Invalid : IntegrityResults::NotVerified;
        CHECK(found[0].result == result);
    }
}

// The chunks of all modules are mixed, so each hash covers all of the packed data
TEST_CASE("Each Huffman module is covered with the result of its own hash, and their data with the worst one")
{
    const std::string unpacked = unpackedMe6Chunk(false);
    const std::string packed = me6Chunk(false);
    const std::string erasedBytes(packed.size(), '\xFF');
    const HuffmanChunk good(ME_CHUNK_CODE, packed);
    const struct {
        std::string name;
        std::string hashed;
        HuffmanChunk chunk;
        UINT8 result;
    } cases[] = {
        { "KERNEL", unpacked, good, IntegrityResults::Valid },
        { "KERNEL", unpacked + "x", good, IntegrityResults::Invalid },
        { "VE_FW_NAND", unpacked + "x", good, IntegrityResults::NotVerified },
        { "KERNEL", unpacked, { ME_CHUNK_CODE, erasedBytes }, IntegrityResults::NotVerified },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const std::vector<HuffmanModule> modules = { { "BUP", 0, ME_CHUNK_SIZE, unpacked },
                                                     { cases[i].name, 1, ME_CHUNK_SIZE, cases[i].hashed },
                                                     { "POLICY", 2, ME_CHUNK_SIZE, unpacked } };
        TreeModel model;
        std::vector<std::string> messages;
        const UModelIndex data =
            huffmanData(model,
                        parseMeCodePartition(huffmanPartition(6, modules, { good, cases[i].chunk, good }, 1),
                                             model, messages));
        REQUIRE(data.isValid());
        CHECK(model.coverage(data) == ItemCoverage::Full);
        CHECK(model.coverageResult(data) == cases[i].result);
        const std::vector<UModelIndex> items = childrenOf(model, data);
        for (size_t j = 0; j < items.size(); j++) {
            CAPTURE(j);
            const UINT8 valid = IntegrityResults::Valid;
            const bool isChanged = str(model.name(items[j])) == cases[i].name;
            const UINT8 expected = isChanged ? cases[i].result : valid;
            CHECK(model.coverage(items[j]) == ItemCoverage::Full);
            CHECK(model.coverageResult(items[j]) == expected);
        }
    }
}

TEST_CASE("A Huffman module that claims to unpack to more than any real one isn't unpacked")
{
    const std::vector<HuffmanModule> modules = { { "BUP", 0, 0x40000000, unpackedMe6Chunk(false) } };
    TreeModel model;
    std::vector<std::string> messages;
    const std::string partition = huffmanPartition(6, modules, { { ME_CHUNK_CODE, me6Chunk(false) } }, 1);
    const UModelIndex data = huffmanData(model, parseMeCodePartition(partition, model, messages));
    REQUIRE(data.isValid());
    CHECK(model.rowCount(data) == 0);
    REQUIRE(messages.size() == 1);
    CHECK(messages[0].find("Packed data unpacks to too much") != std::string::npos);
}

// A code partition of ME 6 without a chunk table, whose two modules are in the glue table instead, and that table.
// Places count from the start of the region, and the partition has the offset given there
static std::string partitionWithGlue(const size_t regionOffset, std::string & glueTable)
{
    const std::vector<HuffmanChunk> chunks = { { ME_CHUNK_CODE, me6Chunk(false) },
                                               { ME_CHUNK_DATA, me6Chunk(true) } };
    std::vector<UINT32> entries;
    (void)chunkBytes(chunks, regionOffset + HUFFMAN_OFFSET, entries);
    glueTable = meChunkTable("GLUT", entries, 0x9000, 0);
    // The glue partition can end before the table does
    put(glueTable, offsetof(ME_CHUNK_TABLE_HEADER, Count), 0x100, 4);
    return huffmanPartition(6,
                            { { "tls", 0, ME_CHUNK_SIZE, unpackedMe6Chunk(false) },
                              { "eac", 1, ME_CHUNK_SIZE, unpackedMe6Chunk(true) } },
                            chunks, 0);
}

// Checks the Huffman data that the glue table places: it ends where the next module starts
static void checkGluedModules(const TreeModel & model, const UModelIndex & partition)
{
    const UModelIndex data = huffmanData(model, partition);
    REQUIRE(data.isValid());
    CHECK(model.offset(data) == HUFFMAN_OFFSET);
    CHECK(model.fullSize(data) == me6Chunk(false).size() + me6Chunk(true).size());
    const std::vector<std::string> items = childItems(model, data);
    REQUIRE(items.size() == 2);
    CHECK(items[0] == "tls 0h 400h");
    CHECK(items[1] == "eac 400h 400h");
    for (int i = 0; i < 2; i++)
        CHECK(str(model.info(model.index(i, 0, data))).find("\nImage hash: valid\n") != std::string::npos);
}

static UModelIndex lastPartition(const TreeModel & model)
{
    UModelIndex last;
    const std::vector<UModelIndex> items = childrenOf(model, model.index(0, 0));
    for (size_t i = 0; i < items.size(); i++) {
        if (model.type(items[i]) == Types::FptPartition)
            last = items[i];
    }
    return last;
}

TEST_CASE("The glue partition of an ME 6 region places the Huffman modules of a partition without a chunk table")
{
    std::string glue;
    const std::string partition = partitionWithGlue(0x3000, glue);
    std::string file = meRegionFile(std::string(0x10, '\xFF'), 0x20).substr(0, 0x1000);
    const size_t entries = 0x30;
    file.replace(entries + 0x20, 0x20, file.substr(entries, 0x20));
    file.replace(entries, 4, "GLUT");
    put(file, 0x10 + offsetof(FPT_HEADER, NumEntries), 2, 4);
    put(file, entries + offsetof(FPT_HEADER_ENTRY, Offset), 0x2000, 4);
    put(file, entries + offsetof(FPT_HEADER_ENTRY, Size), glue.size(), 4);
    put(file, entries + 0x20 + offsetof(FPT_HEADER_ENTRY, Offset), 0x3000, 4);
    file = padTo(padTo(file, 0x2000, '\xFF') + glue, 0x3000, '\xFF') + partition;
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(file)) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(toBytes(file)).empty());
    checkGluedModules(model, lastPartition(model));

    // Without the name of the glue partition, the data stay a padding
    file.replace(entries, 4, "XXXX");
    TreeModel unnamed;
    FfsParser unnamedParser(&unnamed);
    REQUIRE(unnamedParser.parse(toBytes(file)) == U_SUCCESS);
    CHECK_FALSE(huffmanData(unnamed, lastPartition(unnamed)).isValid());
}

TEST_CASE("The glue partition of an ME 6 update image counts places as the chunk table of FTPR does")
{
    // FTPR is at 1000h of the image and of the region, or somewhere else in the region
    for (size_t distance = 0; distance <= 0xF1000; distance += 0xF1000) {
        CAPTURE(distance);
        std::string ftpr = huffmanPartition(6, { { "BUP", 0, ME_CHUNK_SIZE, unpackedMe6Chunk(false) } },
                                            { { ME_CHUNK_CODE, me6Chunk(false) } }, 1);
        const size_t place = 0x1000 + distance + HUFFMAN_OFFSET + sizeof(ME_CHUNK_TABLE_HEADER) + sizeof(UINT32);
        const std::string table =
            meChunkTable("LLUT", { meChunkEntry(ME_CHUNK_CODE, place) }, place, me6Chunk(false).size());
        ftpr.replace(HUFFMAN_OFFSET, table.size(), table);
        std::string glue;
        std::string nftp = partitionWithGlue(0x2000 + distance, glue);
        nftp.replace(nftp.find("FTPR"), 4, "NFTP");
        const UByteArray image = toBytes(me6UpdateImageOf(ftpr, nftp, glue));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(parser.getMessages().empty());
        CHECK(ParserInvariants(&model).verify(image).empty());
        const std::vector<UModelIndex> partitions = childrenOf(model, model.index(0, 0));
        REQUIRE(partitions.size() >= 4);
        CHECK(model.rowCount(huffmanData(model, partitions[1])) == 1);
        checkGluedModules(model, partitions[2]);
    }
}

TEST_CASE("The modules of an ME code partition stay packed once an image has unpacked to too much")
{
    TreeModel model;
    ParserContext context(&model);
    const UByteArray partition = toBytes(meCodePartition(false));
    context.reset(partition);
    context.unpackingBudget = 1;
    const UModelIndex index = model.addItem(0, Types::MePartition, 0, UString("partition"), UString(), UString(),
                                            UByteArray(), partition, UByteArray());
    parseMeCodePartition(context, partition, index);
    const UModelIndex module = model.findByBase(0x750);
    REQUIRE(model.type(module) == Types::MeModule);
    CHECK(model.hasEmptyUncompressedData(module));
    CHECK(str(model.info(module)).find("Image hash: not verified, the module isn't unpacked")
          != std::string::npos);
    CHECK(context.unpackingStopped);
}

TEST_CASE("An LZMA module of an ME code partition that fails counts for the limit of unpacked data as well")
{
    for (int isTxe = 0; isTxe < 2; isTxe++) {
        CAPTURE(isTxe);
        std::string file = meRegionFile(std::string(0x10, '\xFF'), 0x20);
        file.replace(0x1000, 0x1000, meCodePartition(isTxe != 0));
        file.replace(0x1000 + 0x750 + 0x20, 0x10, std::string(0x10, '\xFF')); // In the LZMA data
        const UByteArray image = toBytes(file);
        TreeModel model;
        ParserContext context(&model);
        context.reset(image);
        const UINT64 budget = context.unpackingBudget;
        UModelIndex root;
        REQUIRE(parseImage(context, image, 0, UModelIndex(), root) == U_SUCCESS);
        size_t failed = 0;
        const std::vector<Message> messages = context.getMessages();
        for (size_t i = 0; i < messages.size(); i++)
            failed += messages[i].number == MeCodeMessages::ModuleUnpackFailed;
        CHECK(failed == 1);
        CHECK(budget - context.unpackingBudget >= unpackedCseModule().size());
    }
}

TEST_CASE("No more modules and extensions of an ME code partition become items than an image may have")
{
    std::string modules;
    for (int i = 0; i < 20; i++)
        modules += meModuleEntry("TDT", std::string(1, 's'), 0xF00 + 4 * i, 1, 0, 0x60);
    std::string extensions;
    for (int i = 0; i < 60; i++)
        extensions += std::string("$XYZ\x02\0\0\0", 8);
    const std::string lists[] = { modules, extensions };
    for (size_t i = 0; i < 2; i++) {
        CAPTURE(i);
        std::string partition = meManifest("FTPR", lists[i]);
        put(partition, 0x20, 20 * (1 - i), 4); // The number of modules
        partition.resize(0x1000, '\xFF');
        std::string file = meRegionFile(std::string(0x10, '\xFF'), 0x20);
        file.replace(0x1000, 0x1000, partition);
        CHECK(itemsWithLimit(file, 20) <= 26);
        CHECK(itemsWithLimit(file, 1000) > 60);
    }
}

TEST_SUITE_END();

}
