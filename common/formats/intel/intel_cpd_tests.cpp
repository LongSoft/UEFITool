/* intel_cpd_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the parser of code partition directories (CPD) of the CSE.
 */

#include <cstddef>
#include <cstring>
#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../bytereader.h"
#include "../../crypto/sha2.h"
#include "../../ffsparser.h"
#include "../../messages.h"
#include "../../parsercontext.h"
#include "../../parserinvariants.h"
#include "../../records.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "../../utility.h"
#include "intel_cpd.h"
#include "intel_cse_extension.h"
#include "intel_me_manifest.h"

namespace {

TEST_SUITE_BEGIN("intel_cpd");

TEST_CASE("A file holding one CSE partition is an ME partition named as its CPD")
{
    const UByteArray image = toBytes(cpdFile(2, 1));
    TreeModel model;
    FfsParser parser(&model);
    (void)parser.parse(image);
    const UModelIndex root = model.index(0, 0);
    CHECK(model.type(root) == Types::MePartition);
    CHECK(model.subtype(root) == Subtypes::CodeFptPartition);
    CHECK(str(model.name(root)) == "TEST");
    CHECK(model.fullSize(root) == 0x1000);
    REQUIRE(model.rowCount(root) > 0);
    CHECK(model.type(model.index(0, 0, root)) == Types::CpdStore);
    CHECK(ParserInvariants(&model).verify(image).empty());

    // A table of another version, or one running past the end of the file, is no CPD
    CHECK(rootSubtype(cpdFile(3, 1)) == Subtypes::UefiImage);
    CHECK(rootSubtype(cpdFile(2, 0x1000)) == Subtypes::UefiImage);
}

TEST_CASE("A code partition that ends before its CPD does stays without items")
{
    // The header is 10h bytes long in version 1 and 14h in version 2, and an entry 18h bytes
    const struct {
        UINT8 version;
        UINT32 entries;
        size_t size; // Of the partition
        const char* messages;
    } cases[] = {
        { 1, 0, 0x0F, "CPD-001 error\n" }, { 1, 0, 0x10, "" },
        { 2, 0, 0x0F, "CPD-001 error\n" }, { 2, 0, 0x10, "CPD-002 error\n" },
        { 2, 0, 0x13, "CPD-002 error\n" }, { 2, 0, 0x14, "" },
        { 1, 1, 0x27, "CPD-004 error\n" }, { 1, 1, 0x28, "" },
        { 2, 1, 0x2B, "CPD-004 error\n" }, { 2, 1, 0x2C, "" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        // The entry leads to no partition
        std::string table(0x40, '\0');
        table.replace(0, 4, "$CPD");
        put(table, offsetof(CPD_REV1_HEADER, NumEntries), cases[i].entries, 4);
        put(table, offsetof(CPD_REV1_HEADER, HeaderVersion), cases[i].version, 1);
        putCpdChecksum(table);
        std::string file = meRegionFile(std::string(0x10, '\xFF'), 0x20);
        put(file, 0x3C, cases[i].size, 4);
        file.replace(0x1000, cases[i].size, table.substr(0, cases[i].size));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(file)) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(toBytes(file)).empty());
        const UModelIndex partition = firstItem(model, Types::FptPartition);
        REQUIRE(partition.isValid());
        CHECK(model.fullSize(partition) == cases[i].size);
        CHECK(messagesAbout(parser, partition) == cases[i].messages);
        const int tables = cases[i].messages[0] == '\0' ? 1 : 0;
        CHECK(model.rowCount(partition) == tables);
        CHECK(countItems(model, Types::CpdStore) == tables);
    }
}

TEST_CASE("An entry of a CPD that leads to the table, another one or no data gives no item but a message")
{
    // The table ends at 44h, the first entry leads to 100h to 200h, and the partition ends at 1000h
    const struct {
        UINT32 offset;
        UINT32 length;
        const char* messages; // About the entry
    } cases[] = {
        { 0x43, 0x10, "CPD-007 error\n" },
        { 0x44, 0x10, "" },
        { 0x1000, 1, "CPD-008 error\n" },
        { 0xFFF, 1, "" },
        { 0x1F0, 0x10, "CPD-011 warning\n" },
        { 0x1F0, 0x11, "CPD-012 error\n" },
        { 0x200, 0x11, "" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string file = cpdFile(2, 2);
        const size_t first = sizeof(CPD_REV2_HEADER);
        const size_t second = first + sizeof(CPD_ENTRY);
        put(file, first + offsetof(CPD_ENTRY, Offset), 0x100, 4);
        file.replace(second, sizeof(CPD_ENTRY), std::string(sizeof(CPD_ENTRY), '\0'));
        file.replace(second, 5, "other");
        put(file, second + offsetof(CPD_ENTRY, Offset), cases[i].offset, 4);
        put(file, second + offsetof(CPD_ENTRY, Length), cases[i].length, 4);
        putCpdChecksum(file);
        TreeModel model;
        FfsParser parser(&model);
        (void)parser.parse(toBytes(file));
        CHECK(ParserInvariants(&model).verify(toBytes(file)).empty());
        const UModelIndex table = firstItem(model, Types::CpdStore);
        REQUIRE(model.rowCount(table) == 2);
        CHECK(messagesAbout(parser, model.index(0, 0, table)) == "");
        CHECK(messagesAbout(parser, model.index(1, 0, table)) == cases[i].messages);
        const int partitions = cases[i].messages[0] == '\0' ? 2 : 1;
        CHECK(countItems(model, Types::CpdPartition) == partitions);
        // The other one stays as it is
        const UModelIndex data = model.findByBase(0x100);
        CHECK(model.type(data) == Types::CpdPartition);
        CHECK(str(model.name(data)) == "data");
        CHECK(model.fullSize(data) == 0x100);
    }
}

TEST_CASE("A manifest of a CSE partition that is packed or has no header that fits isn't parsed")
{
    const size_t manifest = 0x40;
    const size_t entry = sizeof(CPD_REV2_HEADER);
    const UINT32 headerDwords = sizeof(CPD_MANIFEST_HEADER) / 4;
    const UINT32 length = sizeof(CPD_MANIFEST_HEADER) + 0x10 + sizeof(CPD_EXT_PARTITION_INFO);
    const struct {
        UINT32 flags; // In the offset of the entry
        UINT32 length;
        UINT32 headerId;
        UINT32 headerDwords;
        bool isParsed;
    } cases[] = {
        { 0, length, ME_MANIFEST_HEADER_ID, headerDwords, true },
        { 1U << 25, length, ME_MANIFEST_HEADER_ID, headerDwords, false },
        { 0, length, ME_MANIFEST_HEADER_ID ^ 1, headerDwords, false },
        { 0, length, ME_MANIFEST_HEADER_ID, length / 4, true },
        { 0, length, ME_MANIFEST_HEADER_ID, length / 4 + 1, false },
        { 0, sizeof(CPD_MANIFEST_HEADER), ME_MANIFEST_HEADER_ID, headerDwords, true },
        { 0, sizeof(CPD_MANIFEST_HEADER) - 1, ME_MANIFEST_HEADER_ID, headerDwords, false },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string file = codePartition("FTPR", 2, CPD_EXT_TYPE_PARTITION_INFO, 0x1000, 0x1000);
        put(file, entry + offsetof(CPD_ENTRY, Offset), manifest | cases[i].flags, 4);
        put(file, entry + offsetof(CPD_ENTRY, Length), cases[i].length, 4);
        put(file, manifest + offsetof(CPD_MANIFEST_HEADER, HeaderId), cases[i].headerId, 4);
        put(file, manifest + offsetof(CPD_MANIFEST_HEADER, HeaderLength), cases[i].headerDwords, 4);
        putCpdChecksum(file);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(file)) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(toBytes(file)).empty());
        const UModelIndex item = firstOfSubtype(model, Types::CpdPartition, Subtypes::ManifestCpdPartition);
        REQUIRE(item.isValid());
        CHECK(str(model.name(item)) == "FTPR.man");
        CHECK(model.fullSize(item) == cases[i].length);
        // One that isn't parsed is an item of nothing but a body
        const char* messages = cases[i].isParsed ? "" : "CPD-013 error\n";
        CHECK(messagesAbout(parser, item) == messages);
        CHECK((model.headerSize(item) > 0) == cases[i].isParsed);
        if (!cases[i].isParsed)
            CHECK(model.rowCount(item) == 0);
    }
}

TEST_CASE("The metadata of a CSE module that contradicts the table or the unpacked data is an error")
{
    // The size of the module in the table, and the unpacked one in the metadata, each larger than the true one
    const struct {
        UINT32 tableChange;
        UINT32 unpackedChange;
        const char* entryMessages;
        const char* moduleMessages;
    } cases[] = {
        { 0, 0, "", "" },
        { 1, 0, "CPD-005 error\n", "" },
        { 0, 1, "", "CPD-019 error\n" },
    };
    const std::string packed = cseModule();
    const std::string unpacked = unpackedCseModule();
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string file = cseModuleFile(packed, CPD_EXT_MODULE_COMPRESSION_TYPE_LZMA, 0,
                                         reversedHash(unpacked, SHA256_HASH_SIZE));
        const size_t entry = sizeof(CPD_REV2_HEADER) + 2 * sizeof(CPD_ENTRY);
        put(file, entry + offsetof(CPD_ENTRY, Length), packed.size() + cases[i].tableChange, 4);
        put(file, 0x100 + offsetof(CPD_EXT_MODULE_ATTRIBUTES, UncompressedSize),
            unpacked.size() + cases[i].unpackedChange, 4);
        putCpdChecksum(file);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(file)) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(toBytes(file)).empty());
        CHECK(messagesAbout(parser, model.index(2, 0, firstItem(model, Types::CpdStore)))
              == cases[i].entryMessages);
        // The metadata counts for the packed size, and the data themselves for the unpacked one
        const UModelIndex module = firstOfSubtype(model, Types::CpdPartition, Subtypes::CodeCpdPartition);
        REQUIRE(module.isValid());
        CHECK(messagesAbout(parser, module) == cases[i].moduleMessages);
        CHECK(model.fullSize(module) == packed.size());
        CHECK((model.uncompressedData(module) == toBytes(unpacked)));
    }
}

// A file holding one CSE partition as a CPD of version 1 with one entry, with its checksum8 over the header alone
// or over the header and the entry
static std::string cpdV1File(const bool headerOnly)
{
    std::string file(0x1000, '\xFF');
    file.replace(0, 0x40, std::string(0x40, '\0'));
    file.replace(0x00, 4, "$CPD");
    put(file, 0x04, 1, 4);
    put(file, 0x08, 1, 1);
    put(file, 0x09, 1, 1);
    put(file, 0x0A, sizeof(CPD_REV1_HEADER), 1);
    file.replace(0x0C, 4, "TEST");
    file.replace(0x10, 4, "data");
    put(file, 0x10 + 12, 0x40, 4);
    put(file, 0x10 + 16, 0x100, 4);
    file.replace(0x40, 0x100, std::string(0x100, 'd'));
    const size_t coveredSize = headerOnly ? sizeof(CPD_REV1_HEADER) : sizeof(CPD_REV1_HEADER) + sizeof(CPD_ENTRY);
    std::string covered = file.substr(0, coveredSize);
    putChecksum8(covered, offsetof(CPD_REV1_HEADER, HeaderChecksum));
    file[offsetof(CPD_REV1_HEADER, HeaderChecksum)] = covered[offsetof(CPD_REV1_HEADER, HeaderChecksum)];
    return file;
}

// The info of the CPD of a file holding one CSE partition
static std::string cpdInfo(const std::string & file)
{
    const UByteArray image = toBytes(file);
    TreeModel model;
    FfsParser parser(&model);
    (void)parser.parse(image);
    const UModelIndex table = model.index(0, 0, model.index(0, 0));
    REQUIRE(model.type(table) == Types::CpdStore);
    return str(model.info(table));
}

// Whether the message on the checksum of the CPD of such a file is there, at the table
static bool isChecksumReported(const std::string & file)
{
    TreeModel model;
    FfsParser parser(&model);
    (void)parser.parse(toBytes(file));
    const std::string text = "CPD partition table checksum is invalid";
    const size_t count = countMessages(parser, text, firstItem(model, Types::CpdStore));
    CHECK(messageCount(parser, text) == count);
    if (count != 0)
        CHECK(messageLevel(parser, text) == MessageLevels::Error);
    return count == 1;
}

TEST_CASE("Metadata without a module is a warning only if it describes one")
{
    const struct {
        UINT32 extensionType;
        bool isWarning;
    } cases[] = {
        { CPD_EXT_TYPE_MODULE_ATTRIBUTES, true },
        { CPD_EXT_TYPE_BOOT_POLICY, false },
    };
    const size_t metadata = 0x200;
    const size_t metadataSize = sizeof(CPD_EXT_MODULE_ATTRIBUTES);
    for (size_t i = 0; i < 2; i++) {
        CAPTURE(i);
        // A manifest without anything in it, and the metadata
        std::string file = cpdV1File(false);
        const size_t manifestEntry = sizeof(CPD_REV1_HEADER);
        const size_t metadataEntry = manifestEntry + sizeof(CPD_ENTRY);
        file.replace(manifestEntry, 8, "TEST.man");
        file.replace(metadataEntry, 7, "BPM.met");
        put(file, metadataEntry + offsetof(CPD_ENTRY, Offset), metadata, 4);
        put(file, metadataEntry + offsetof(CPD_ENTRY, Length), metadataSize, 4);
        put(file, offsetof(CPD_REV1_HEADER, NumEntries), 2, 4);
        file.replace(metadata, metadataSize, std::string(metadataSize, '\0'));
        put(file, metadata, cases[i].extensionType, 4);
        put(file, metadata + 4, metadataSize, 4);
        TreeModel model;
        FfsParser parser(&model);
        (void)parser.parse(toBytes(file));
        REQUIRE(countItems(model, Types::CpdPartition) == 2);
        CHECK(hasMessage(parser, "CPD metadata without a code partition") == cases[i].isWarning);
    }
}

TEST_CASE("The checksum of a CPD header is verified in either version")
{
    // Version 2 keeps a CRC32 of the header and the entries, with the checksum zeroed
    std::string file = cpdFile(2, 1);
    put(file, offsetof(CPD_REV2_HEADER, Checksum), 0, 4);
    const size_t tableSize = sizeof(CPD_REV2_HEADER) + sizeof(CPD_ENTRY);
    const UINT32 crc = (UINT32)crc32(0, reinterpret_cast<const UINT8*>(file.data()), (UINT32)tableSize);
    put(file, offsetof(CPD_REV2_HEADER, Checksum), crc, 4);
    CHECK(cpdInfo(file).find(str(usprintf("\nChecksum: %08Xh, valid", crc))) != std::string::npos);
    CHECK_FALSE(isChecksumReported(file));
    put(file, offsetof(CPD_REV2_HEADER, Checksum), crc ^ 1, 4);
    CHECK(cpdInfo(file).find("\nChecksum: ") != std::string::npos);
    CHECK(cpdInfo(file).find(", invalid, should be ") != std::string::npos);
    CHECK(isChecksumReported(file));

    // Version 1 keeps a checksum8 of the header and the entries, or in some directories of the header alone
    CHECK(cpdInfo(cpdV1File(false)).find(", valid") != std::string::npos);
    CHECK(cpdInfo(cpdV1File(true)).find(", valid") != std::string::npos);
    CHECK_FALSE(isChecksumReported(cpdV1File(false)));
    CHECK_FALSE(isChecksumReported(cpdV1File(true)));
    std::string damaged = cpdV1File(false);
    damaged[offsetof(CPD_REV1_HEADER, HeaderChecksum)] ^= 1;
    CHECK(cpdInfo(damaged).find(", invalid, should be ") != std::string::npos);
    CHECK(isChecksumReported(damaged));
}

// The file of cpdV1File with version information between the table and the entry
static std::string cpdFileWithVersion(const UINT32 checksumChange)
{
    CPD_VERSION_INFORMATION version = { };
    version.FormatVersion = CPD_VERSION_FORMAT;
    version.Size = sizeof(version);
    version.EntryCount = 1;
    version.EntryType = CPD_VERSION_ENTRY_TYPE;
    version.EntrySize = sizeof(version) - offsetof(CPD_VERSION_INFORMATION, EntryType);
    version.VersionMajor = 16;
    version.VersionMinor = 1;
    version.VersionBugfix = 25;
    version.VersionBuild = 2049;
    version.SecurityVersion = 5;
    version.InstanceId = 0x8102;
    version.Checksum =
        (UINT32)crc32(0, reinterpret_cast<const Bytef*>(&version), sizeof(version)) + checksumChange;

    std::string file = cpdV1File(true);
    const std::string entry = file.substr(0x40, 0x100);
    const size_t start = sizeof(CPD_REV1_HEADER) + sizeof(CPD_ENTRY);
    put(file, sizeof(CPD_REV1_HEADER) + offsetof(CPD_ENTRY, Offset), (UINT32)(start + sizeof(version)), 4);
    file.replace(start, sizeof(version), std::string(reinterpret_cast<const char*>(&version), sizeof(version)));
    return file.replace(start + sizeof(version), entry.size(), entry);
}

TEST_CASE("The unpacked length of a compressed module that doesn't fit is an info, and any other length an error")
{
    // The module has E00h bytes up to the end of the file
    const UINT32 huffman = 1U << 25;
    const std::string info = "has no metadata, so only its unpacked length 2E000h is known, which doesn't fit";
    const std::string error = "CPD partition can't fit into its region, truncated";
    const struct {
        UINT32 flags;
        UINT32 length;
        UINT32 packedLength; // In the metadata, 0 without it
        bool isInfo;
        bool isError;
    } cases[] = {
        { huffman, 0x2E000, 0, true, false },     { huffman, 0xE00, 0, false, false },
        { 0, 0x2E000, 0, false, true },           { huffman, 0x2E000, 0xE00, false, false },
        { huffman, 0x2E000, 0xE01, false, true },
    };
    const size_t metadataSize = sizeof(CPD_EXT_MODULE_ATTRIBUTES);
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const bool hasMetadata = cases[i].packedLength != 0;
        const UINT32 entries = hasMetadata ? 3 : 2;
        std::string file = cpdFile(2, entries);
        const size_t first = sizeof(CPD_REV2_HEADER);
        file.replace(0x40, 0x100, std::string(0x100, '\0'));
        put(file, first + offsetof(CPD_ENTRY, Offset), 0x80, 4);
        put(file, first + offsetof(CPD_ENTRY, Length), 0x80, 4);
        const size_t module = first + sizeof(CPD_ENTRY);
        file.replace(module, 3, "ptt");
        put(file, module + offsetof(CPD_ENTRY, Offset), 0x200 | cases[i].flags, 4);
        put(file, module + offsetof(CPD_ENTRY, Length), cases[i].length, 4);
        if (hasMetadata) {
            const size_t metadata = module + sizeof(CPD_ENTRY);
            file.replace(metadata, 7, "ptt.met");
            put(file, metadata + offsetof(CPD_ENTRY, Offset), 0x100, 4);
            put(file, metadata + offsetof(CPD_ENTRY, Length), metadataSize, 4);
            file.replace(0x100, metadataSize, std::string(metadataSize, '\0'));
            put(file, 0x100, CPD_EXT_TYPE_MODULE_ATTRIBUTES, 4);
            put(file, 0x100 + 4, metadataSize, 4);
            put(file, 0x100 + offsetof(CPD_EXT_MODULE_ATTRIBUTES, UncompressedSize), cases[i].length, 4);
            put(file, 0x100 + offsetof(CPD_EXT_MODULE_ATTRIBUTES, CompressedSize), cases[i].packedLength, 4);
        }
        TreeModel model;
        FfsParser parser(&model);
        (void)parser.parse(toBytes(file));
        CHECK(countItems(model, Types::CpdPartition) == (int)entries);
        const int level = messageLevel(parser, info);
        const int expected = cases[i].isInfo ? (int)MessageLevels::Info : -1;
        CHECK(level == expected);
        CHECK(hasMessage(parser, error) == cases[i].isError);
        CHECK(ParserInvariants(&model).verify(toBytes(file)).empty());
    }
}

TEST_CASE("The version information of a CSE partition is an item with its checksum verified")
{
    for (UINT32 change = 0; change < 2; change++) {
        CAPTURE(change);
        const UByteArray image = toBytes(cpdFileWithVersion(change));
        TreeModel model;
        FfsParser parser(&model);
        (void)parser.parse(image);
        CHECK(ParserInvariants(&model).verify(image).empty());
        const UModelIndex index = firstItem(model, Types::CpdVersion);
        REQUIRE(index.isValid());
        CHECK(model.name(index) == UString("Version information"));
        CHECK(model.fullSize(index) == sizeof(CPD_VERSION_INFORMATION));
        const std::string info = str(model.info(index));
        CHECK(info.find("Version: 16.1.25.2049\nSecurity version number: 5\nInstance ID: 8102h\nChecksum: ")
              != std::string::npos);
        CHECK((info.find(", valid") != std::string::npos) == (change == 0));
        CHECK(hasMessage(parser, "Checksum of the CPD version information is invalid") == (change != 0));
    }

    // Anything else in this place stays a padding
    std::string file = cpdFileWithVersion(0);
    const size_t start = sizeof(CPD_REV1_HEADER) + sizeof(CPD_ENTRY);
    file[start + offsetof(CPD_VERSION_INFORMATION, EntrySize)] ^= 1;
    TreeModel model;
    FfsParser parser(&model);
    (void)parser.parse(toBytes(file));
    CHECK(countItems(model, Types::CpdVersion) == 0);
    CHECK(firstItem(model, Types::Padding).isValid());
}

TEST_CASE("An LZMA module of a CSE partition holds its unpacked data")
{
    // The image hash covers the module's packed or its unpacked data, and only the hashes tell which
    const std::string packed = cseModule();
    const std::string unpacked = unpackedCseModule();
    const struct {
        std::string hash;
        const char* result;
    } cases[] = { { reversedHash(unpacked, SHA384_HASH_SIZE), "Image hash: valid for the uncompressed data\n" },
                  { reversedHash(unpacked, SHA256_HASH_SIZE), "Image hash: valid for the uncompressed data\n" },
                  { reversedHash(packed, SHA256_HASH_SIZE), "Image hash: valid for the compressed data\n" } };
    for (size_t i = 0; i < 3; i++) {
        TreeModel model;
        std::vector<std::string> messages;
        const UModelIndex module = parseCseModule(
            cseModuleFile(packed, CPD_EXT_MODULE_COMPRESSION_TYPE_LZMA, 0, cases[i].hash), model, messages);
        REQUIRE(module.isValid());
        CHECK(messages.empty());
        CHECK(model.body(module) == toBytes(packed));
        const std::string info = str(model.info(module));
        CHECK(info.find(str(usprintf("Compression algorithm: LZMA\nLZMA dictionary size: 10000h\n"
                                     "Uncompressed size: %Xh (%u)",
                                     (UINT32)unpacked.size(), (UINT32)unpacked.size())))
              != std::string::npos);
        CHECK(info.find(cases[i].result) != std::string::npos);

        CHECK(model.rowCount(module) == 0);
        CHECK(model.compressed(module));
        CHECK(model.uncompressedData(module) == toBytes(unpacked));
        CHECK(model.packing(module) == COMPRESSION_ALGORITHM_LZMA);
    }
}

TEST_CASE("Two CSE partition entries for the same bytes are one module, without a message")
{
    // The entry of another place inside the module still gets one
    for (size_t i = 0; i < 2; i++) {
        CAPTURE(i);
        std::string file = cseModuleFile(std::string(0x300, 'm'), CPD_EXT_MODULE_COMPRESSION_TYPE_UNCOMPRESSED, 0,
                                         std::string(SHA256_HASH_SIZE, '\0'));
        // The manifest moves behind the fourth entry
        put(file, 0x04, 4, 4);
        const std::string manifest = file.substr(0x60, 0x80);
        file.replace(0x60, 0x80, std::string(0x80, '\0'));
        file.replace(0x80, 0x80, manifest);
        put(file, 0x14 + 12, 0x80, 4);
        put(file, 0x14 + 16, 0x80, 4);
        file.replace(0x14 + 24 * 3, 6, "second");
        put(file, 0x14 + 24 * 3 + 12, 0x200 + 0x100 * i, 4);
        put(file, 0x14 + 24 * 3 + 16, 0x300 - 0x100 * i, 4);
        TreeModel model;
        std::vector<std::string> messages;
        const UModelIndex module = parseCseModule(file, model, messages);
        REQUIRE(module.isValid());
        CHECK(model.offset(module) == 0x200);
        size_t inside = 0;
        for (size_t k = 0; k < messages.size(); k++)
            inside += messages[k].find("inside another CPD partition") != std::string::npos ? 1 : 0;
        CHECK(inside == i);
    }
}

TEST_CASE("An LZMA module of a CSE partition that matches neither hash or doesn't unpack gets a message")
{
    TreeModel model;
    std::vector<std::string> messages;
    UModelIndex module = parseCseModule(
        cseModuleFile(cseModule(), CPD_EXT_MODULE_COMPRESSION_TYPE_LZMA, 0, std::string(SHA256_HASH_SIZE, 'h')),
        model, messages);
    REQUIRE(module.isValid());
    CHECK_FALSE(model.hasEmptyUncompressedData(module));
    const std::string info = str(model.info(module));
    CHECK(info.find("\nImage hash: invalid\n  Stored hash: ") != std::string::npos);
    CHECK(info.find("\n  Hash of the uncompressed data: ") != std::string::npos);
    CHECK(info.find("\n  Hash of the compressed data: ") != std::string::npos);
    REQUIRE(messages.size() == 1);
    CHECK(messages[0].find("image hash") != std::string::npos);

    // Without the three zero bytes after the LZMA header this isn't the layout CSE modules use
    std::string other = cseModule();
    other[13] = 1;
    TreeModel otherModel;
    messages.clear();
    module = parseCseModule(
        cseModuleFile(other, CPD_EXT_MODULE_COMPRESSION_TYPE_LZMA, 0, reversedHash(other, SHA256_HASH_SIZE)),
        otherModel, messages);
    REQUIRE(module.isValid());
    CHECK(otherModel.hasEmptyUncompressedData(module));
    REQUIRE(messages.size() == 1);
    CHECK(messages[0].find("Decompression failed") != std::string::npos);
}

TEST_CASE("Encrypted, erased and uncompressed modules of a CSE partition stay as they are")
{
    const std::string hash = reversedHash(unpackedCseModule(), SHA256_HASH_SIZE);
    const std::string files[] = {
        cseModuleFile(cseModule(), CPD_EXT_MODULE_COMPRESSION_TYPE_LZMA, 1, hash),
        cseModuleFile(std::string(0x100, '\xFF'), CPD_EXT_MODULE_COMPRESSION_TYPE_LZMA, 0, hash),
        cseModuleFile(unpackedCseModule(), CPD_EXT_MODULE_COMPRESSION_TYPE_UNCOMPRESSED, 0, hash)
    };
    for (size_t i = 0; i < 3; i++) {
        TreeModel model;
        std::vector<std::string> messages;
        const UModelIndex module = parseCseModule(files[i], model, messages);
        REQUIRE(module.isValid());
        CHECK(messages.empty());
        CHECK(model.hasEmptyUncompressedData(module));
        CHECK_FALSE(model.compressed(module));
    }
}

TEST_CASE("A Huffman module of a CSE partition holds its unpacked data")
{
    // The version of the partition's manifest tells the codes, and a module without metadata takes its size from
    // the partition table
    const struct {
        UINT16 major;
        UINT16 minor;
        bool me11;
    } versions[] = { { 11, 8, true },  { 4, 1, true },   { 14, 5, true },
                     { 12, 0, false }, { 14, 1, false }, { 16, 1, false } };
    for (size_t i = 0; i < 12; i++) {
        const bool metadata = i % 2 == 0;
        const bool me11 = versions[i / 2].me11;
        TreeModel model;
        std::vector<std::string> messages;
        const UModelIndex module = parseCseModule(
            cseHuffmanFile(huffmanModule(me11), me11, versions[i / 2].major, versions[i / 2].minor, metadata),
            model, messages);
        REQUIRE(module.isValid());
        CHECK(messages.empty());
        const std::string info = str(model.info(module));
        CHECK(info.find("Compression algorithm: Huffman") != std::string::npos);
        CHECK(model.rowCount(module) == 0);
        CHECK(model.uncompressedData(module) == toBytes(unpackedHuffmanModule(me11)));
        CHECK(model.packing(module) == COMPRESSION_ALGORITHM_HUFFMAN);
        CHECK((info.find("\nImage hash: valid for the uncompressed data\n") != std::string::npos) == metadata);
    }
}

TEST_CASE("A damaged Huffman module of a CSE partition gets a message, an encrypted or erased one doesn't")
{
    // A page with another code than the two known, pages out of order, a page whose codewords run past its end,
    // and a size that isn't whole pages
    const std::string module = huffmanModule(true);
    std::string otherCode = module;
    put(otherCode, 0, 0x80000000, 4);
    std::string unordered = module;
    put(unordered, 0, 0x40000400, 4);
    const std::string cut = module.substr(0, module.size() - 1);
    const std::string damaged[] = { cseHuffmanFile(otherCode, true, 11, 8, true),
                                    cseHuffmanFile(unordered, true, 11, 8, true),
                                    cseHuffmanFile(cut, true, 11, 8, true),
                                    cseHuffmanFile(module, true, 11, 8, true, 0x1F00) };
    for (size_t i = 0; i < 4; i++) {
        TreeModel model;
        std::vector<std::string> messages;
        const UModelIndex item = parseCseModule(damaged[i], model, messages);
        REQUIRE(item.isValid());
        CHECK(model.rowCount(item) == 0);
        CHECK_FALSE(model.holdsUnpackedData(item));
        CHECK(model.packing(item) == COMPRESSION_ALGORITHM_HUFFMAN);
        REQUIRE(messages.size() == 1);
        CHECK(messages[0].find("Decompression failed") != std::string::npos);
    }

    const std::string unchanged[] = { cseHuffmanFile(module, true, 11, 8, true, 0x2000, 1),
                                      cseHuffmanFile(std::string(0x100, '\xFF'), true, 11, 8, true),
                                      cseHuffmanFile(std::string(0x100, '\xFF'), true, 11, 8, false) };
    for (size_t i = 0; i < 3; i++) {
        TreeModel model;
        std::vector<std::string> messages;
        const UModelIndex item = parseCseModule(unchanged[i], model, messages);
        REQUIRE(item.isValid());
        CHECK(model.rowCount(item) == 0);
        CHECK(messages.empty());
    }
}

TEST_CASE("The contents of a code partition end at the length its manifest states or behind its last item")
{
    const size_t size = 0x1000;
    const size_t manifestEnd = 0x40 + sizeof(CPD_MANIFEST_HEADER) + 0x10 + sizeof(CPD_EXT_PARTITION_INFO);
    for (UINT8 version = CPD_HEADER_VERSION_1; version <= CPD_HEADER_VERSION_2; version++) {
        CAPTURE(version);
        const std::string stated = codePartition("FTPR", version, CPD_EXT_TYPE_PARTITION_INFO, 0x800, size);
        CHECK(cpdContentsEnd(toBytes(stated)) == 0x800);
        // Without a length, the manifest itself is the last item
        const std::string unstated = codePartition("FTPR", version, CPD_EXT_TYPE_USER_INFO, 0x800, size);
        CHECK(cpdContentsEnd(toBytes(unstated)) == manifestEnd);
        // An item that runs past the partition ends with it
        CHECK(cpdContentsEnd(toBytes(unstated.substr(0, 0x100))) == 0x100);
        // A table that can't be read tells nothing
        std::string unknown = stated;
        unknown[offsetof(CPD_REV1_HEADER, HeaderVersion)] = 3;
        CHECK(cpdContentsEnd(toBytes(unknown)) == size);
        std::string tooMany = stated;
        put(tooMany, offsetof(CPD_REV1_HEADER, NumEntries), 0x1000, 4);
        CHECK(cpdContentsEnd(toBytes(tooMany)) == size);
    }
}

TEST_CASE("The metadata of a packed module tells where the contents of its code partition end")
{
    const std::string module = huffmanModule(true);
    const std::string packed = cseHuffmanFile(module, true, 11, 8, true);
    CHECK(cpdContentsEnd(toBytes(packed)) == 0x200 + module.size());
    // The table has the length of the unpacked module, so without metadata nothing tells
    const std::string unknown = cseHuffmanFile(module, true, 11, 8, false);
    CHECK(cpdContentsEnd(toBytes(unknown)) == unknown.size());
}

TEST_CASE("A partition split over two boot partitions is read as a whole, each item at its place in the image")
{
    // The cut 3000h bytes into the partition goes through the OBB volume and its second file. The second part
    // comes first in the image, at 1000h, and the first part at 4000h
    const std::string whole = obbPartition();
    const std::string bytes = splitBootPartition(whole.substr(0x3000), splitSecondPart)
        + splitBootPartition(whole.substr(0, 0x3000), splitFirstPart);
    const UByteArray image = toBytes(bytes);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(image).empty());

    const UModelIndex root = model.index(0, 0);
    REQUIRE(model.rowCount(root) == 2);
    const UModelIndex second =
        model.index(model.rowCount(model.index(0, 0, root)) - 1, 0, model.index(0, 0, root));
    const UModelIndex first = model.index(model.rowCount(model.index(1, 0, root)) - 1, 0, model.index(1, 0, root));
    REQUIRE(model.base(second) == 0x1000);
    REQUIRE(model.base(first) == 0x4000);

    // The first part ends with the bytes of the cut entry up to the cut, which holds the whole volume
    REQUIRE(model.rowCount(first) == 4);
    const UModelIndex obb = model.index(3, 0, first);
    CHECK(str(model.name(obb)) == "OBB");
    CHECK(model.base(obb) == 0x5800);
    CHECK(model.body(obb) == toBytes(whole.substr(0x1800, 0x1800)));
    CHECK(model.uncompressedData(obb) == toBytes(whole.substr(0x1800, 0x3000)));
    CHECK(model.packing(obb) == COMPRESSION_ALGORITHM_NONE); // Its data are joined, and not packed
    REQUIRE(model.rowCount(obb) == 1);
    const UModelIndex volume = model.index(0, 0, obb);
    REQUIRE(model.type(volume) == Types::Volume);
    CHECK(model.fullSize(volume) == 0x3000);
    CHECK(countItems(model, Types::File, volume) == 3);
    CHECK_FALSE(model.compressed(volume));

    // Files before, across and after the cut
    const UINT32 bases[] = { 0x5848, 0x5C60, 0x1478 };
    for (int i = 0; i < 3; i++) {
        CAPTURE(i);
        const UModelIndex file = model.index(i, 0, volume);
        CHECK(model.base(file) == bases[i]);
        UINT32 offset = 0;
        CHECK(model.findByBase(bases[i] + 0x20, UModelIndex(), &offset) == file);
        CHECK(offset == 0x20);
        const std::string info = str(model.info(file));
        CHECK(info.find(str(usprintf("Base: %Xh\n", bases[i]))) != std::string::npos);
        CHECK((info.find("Split: 13A0h bytes at base 5C60h, 478h bytes at base 1000h") != std::string::npos)
              == (i == 1));
    }
    UINT32 offset = 0;
    CHECK(model.findByBase(0x1010, UModelIndex(), &offset) == model.index(1, 0, volume));
    CHECK(offset == 0x13B0);

    // The second part holds the rest of the cut entry and the entry behind it
    REQUIRE(model.rowCount(second) == 2);
    const UModelIndex rest = model.index(0, 0, second);
    CHECK(str(model.name(rest)) == "OBB");
    CHECK(str(model.text(rest)) == "");
    CHECK(str(model.info(rest)).find("The whole contents are shown at base ") != std::string::npos);
    CHECK(model.rowCount(rest) == 0);
    CHECK(model.body(rest) == toBytes(whole.substr(0x3000, 0x1800)));
    const UModelIndex storage = model.index(1, 0, second);
    CHECK(str(model.name(storage)) == "NvStorage");
    CHECK(model.base(storage) == 0x2800);
    CHECK(countItems(model, Types::Volume, storage) == 1);

    // One message tells what happened, at the item that shows the whole
    const std::vector<Message> messages = parser.getMessages();
    REQUIRE(messages.size() == 1);
    CHECK(str(messages[0].text).find("split") != std::string::npos);
    CHECK(messages[0].index == obb);
}

TEST_CASE("Parts of a split partition that don't make a whole are read on their own")
{
    const std::string whole = obbPartition();
    const std::string first = splitBootPartition(whole.substr(0, 0x3000), splitFirstPart);
    const std::string second = splitBootPartition(whole.substr(0x3000), splitSecondPart);
    // No second part, two of them, one too short for the directory, and one longer than it by a whole page
    const std::string images[] = {
        first, second + second + first, splitBootPartition(whole.substr(0x3000, 0x1F00), splitSecondPart) + first,
        splitBootPartition(whole.substr(0x3000) + std::string(0x1000, '\xFF'), splitSecondPart) + first
    };
    for (size_t i = 0; i < 4; i++) {
        CAPTURE(i);
        const UByteArray image = toBytes(images[i]);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        // The volume of the first part that isn't cut, and the one in each second part
        const int minimumVolumes = i == 0 ? 1 : 2;
        CHECK(countItems(model, Types::Volume) >= minimumVolumes);
        bool truncated = false;
        const std::vector<Message> messages = parser.getMessages();
        for (size_t k = 0; k < messages.size(); k++) {
            const std::string message = str(messages[k].text);
            CHECK(message.find("split") == std::string::npos);
            truncated = truncated || message.find("can't fit into its region, truncated") != std::string::npos;
        }
        CHECK(truncated);
    }
}

TEST_CASE("The metadata of a code partition is read until its entries name far more than the partition holds")
{
    for (UINT32 i = 0; i < 2; i++) {
        CAPTURE(i);
        // Entries for metadata of the whole partition, then a packed module and its own metadata
        const UINT32 wholeEntries = i == 0 ? 7 : 8;
        std::string file = cpdFile(2, wholeEntries + 3);
        const size_t metadataSize = sizeof(CPD_EXT_MODULE_ATTRIBUTES);
        const auto putEntry = [&file](const UINT32 number, const char* name, const UINT32 offset,
                                      const UINT32 length) {
            const size_t entry = sizeof(CPD_REV2_HEADER) + number * sizeof(CPD_ENTRY);
            std::string bytes(sizeof(CPD_ENTRY), '\0');
            bytes.replace(0, strlen(name), name);
            put(bytes, offsetof(CPD_ENTRY, Offset), offset, 4);
            put(bytes, offsetof(CPD_ENTRY, Length), length, 4);
            file.replace(entry, bytes.size(), bytes);
        };
        for (UINT32 number = 1; number <= wholeEntries; number++)
            putEntry(number, "x.met", 0, (UINT32)file.size());
        putEntry(wholeEntries + 1, "ptt", 0x600 | 1U << 25, 0x2E000);
        putEntry(wholeEntries + 2, "ptt.met", 0x400, (UINT32)metadataSize);
        file.replace(0x400, metadataSize, std::string(metadataSize, '\0'));
        put(file, 0x400, CPD_EXT_TYPE_MODULE_ATTRIBUTES, 4);
        put(file, 0x400 + 4, metadataSize, 4);
        put(file, 0x400 + offsetof(CPD_EXT_MODULE_ATTRIBUTES, CompressedSize), 0x80, 4);
        const UINT64 end = cpdContentsEnd(toBytes(file));
        const UINT64 expected = i == 0 ? 0x680 : file.size();
        CHECK(end == expected);
    }
}

// Adds what a file holds to a tree the way a region of an image is
static void parseRegion(ParserContext & context, const UByteArray & file)
{
    const UModelIndex area = context.model->addItem(0, Types::Padding, Subtypes::DataPadding, UString("area"),
                                                    UString(), UString(), UByteArray(), file, UByteArray());
    UModelIndex table;
    CHECK(parseCpdRegion(context, file, 0, area, table) == U_SUCCESS);
}

TEST_CASE("A packed module whose metadata is behind the limit counts as one without")
{
    const size_t metadataSize = sizeof(CPD_EXT_MODULE_ATTRIBUTES);
    // So many entries for metadata of 800h bytes leave room for more, or don't
    for (UINT32 others = 31; others <= 32; others++) {
        CAPTURE(others);
        std::string file = cpdFile(2, others + 4) + std::string(0x1000, '\xFF');
        const auto putEntry = [&file](const UINT32 number, const char* name, const UINT32 offset,
                                      const UINT32 length) {
            std::string bytes(sizeof(CPD_ENTRY), '\0');
            bytes.replace(0, strlen(name), name);
            put(bytes, offsetof(CPD_ENTRY, Offset), offset, 4);
            put(bytes, offsetof(CPD_ENTRY, Length), length, 4);
            file.replace(sizeof(CPD_REV2_HEADER) + number * sizeof(CPD_ENTRY), bytes.size(), bytes);
        };
        putEntry(0, "TEST.man", 0x800, 0x80);
        for (UINT32 number = 1; number <= others; number++)
            putEntry(number, "x.met", 0x900, 0x800);
        putEntry(others + 1, "ptt.met", 0x1100, (UINT32)metadataSize);
        putEntry(others + 2, "ptt", 0x1200 | 1U << 25, 0x200);
        putEntry(others + 3, "yyy", 0x1A00, 0x100);
        file.replace(0x1100, metadataSize, std::string(metadataSize, '\0'));
        put(file, 0x1100, CPD_EXT_TYPE_MODULE_ATTRIBUTES, 4);
        put(file, 0x1100 + 4, metadataSize, 4);
        put(file, 0x1100 + offsetof(CPD_EXT_MODULE_ATTRIBUTES, CompressedSize), 0x80, 4);
        const UByteArray region = toBytes(file);
        TreeModel model;
        ParserContext context(&model);
        context.reset(region);
        parseRegion(context, region);
        std::vector<std::string> modules;
        const std::vector<UModelIndex> items = childrenOf(model, model.index(0, 0));
        for (size_t i = 0; i < items.size(); i++) {
            if (model.type(items[i]) == Types::CpdPartition
                && model.subtype(items[i]) == Subtypes::CodeCpdPartition)
                modules.push_back(str(model.name(items[i]) + usprintf(" %Xh", model.fullSize(items[i]))));
        }
        const std::string first = others == 31 ? "ptt 80h" : "ptt 200h";
        CHECK(modules == std::vector<std::string>({ first, "yyy 100h" }));
    }
}

TEST_CASE("An LZMA module that fails counts for the limit of unpacked data as well")
{
    std::string packed = cseModule();
    packed.resize(packed.size() - 8);
    const UByteArray region = toBytes(
        cseModuleFile(packed, CPD_EXT_MODULE_COMPRESSION_TYPE_LZMA, 0, std::string(SHA256_HASH_SIZE, 'h')));
    TreeModel model;
    ParserContext context(&model);
    context.reset(region);
    const UINT64 budget = context.unpackingBudget;
    parseRegion(context, region);
    REQUIRE(context.getMessages().size() == 1);
    CHECK(context.getMessages()[0].number == CpdMessages::ModuleUnpackFailed);
    CHECK(context.unpackingBudget == budget - unpackedCseModule().size());
}

TEST_CASE("The size that a Huffman module states is compared with the limit before it is unpacked")
{
    // It can't be unpacked, as its first page has another code than the two known
    std::string module = huffmanModule(true);
    put(module, 0, 0x80000000, 4);
    const UByteArray region = toBytes(cseHuffmanFile(module, true, 11, 8, true));
    const UINT64 size = unpackedHuffmanModule(true).size();
    for (UINT64 missing = 0; missing < 2; missing++) {
        CAPTURE(missing);
        TreeModel model;
        ParserContext context(&model);
        context.reset(region);
        context.unpackingBudget = size - missing;
        parseRegion(context, region);
        CHECK(context.unpackingStopped == (missing == 1));
        REQUIRE(context.getMessages().size() == 1);
        const UINT32 number =
            missing == 1 ? (UINT32)RawAreaMessages::TooMuchUnpackedData : (UINT32)CpdMessages::ModuleUnpackFailed;
        CHECK(context.getMessages()[0].number == number);
    }
}

TEST_CASE("A padding behind the first 32 MB of a CSE partition is where it is")
{
    const size_t moduleEnd = 0x2001000;
    std::string file = cpdFile(2, 1);
    const size_t entry = sizeof(CPD_REV2_HEADER);
    put(file, entry + offsetof(CPD_ENTRY, Offset), 0x1FFF000, 4);
    put(file, entry + offsetof(CPD_ENTRY, Length), moduleEnd - 0x1FFF000, 4);
    file.resize(moduleEnd, 'm');
    file += std::string(0x1000, 'p');
    const UByteArray image = toBytes(file);
    TreeModel model;
    FfsParser parser(&model);
    (void)parser.parse(image);
    const UModelIndex root = model.index(0, 0);
    const UModelIndex last = model.index(model.rowCount(root) - 1, 0, root);
    CHECK(model.type(last) == Types::Padding);
    CHECK(model.base(last) == moduleEnd);
    CHECK(model.fullSize(last) == 0x1000);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("No more entries of a CPD become items than an image may have")
{
    std::string file = cpdFile(2, 60);
    for (UINT32 i = 0; i < 60; i++) {
        const size_t entry = sizeof(CPD_REV2_HEADER) + i * sizeof(CPD_ENTRY);
        file.replace(entry, sizeof(CPD_ENTRY), std::string(sizeof(CPD_ENTRY), '\0'));
        file.replace(entry, 4, "data");
        put(file, entry + offsetof(CPD_ENTRY, Offset), 0x800 + i * 0x10, 4);
        put(file, entry + offsetof(CPD_ENTRY, Length), 0x10, 4);
    }
    putCpdChecksum(file);
    CHECK(itemsWithLimit(file, 20) <= 22);
    CHECK(itemsWithLimit(file, 1000) > 120);

    // In a partition split over two boot partitions each part gets a rest of its own
    const std::string whole = obbPartition();
    const std::string split = splitBootPartition(whole.substr(0x3000), splitSecondPart)
        + splitBootPartition(whole.substr(0, 0x3000), splitFirstPart);
    for (size_t limit = 5; limit < 40; limit++) {
        CAPTURE(limit);
        (void)itemsWithLimit(split, limit);
    }
}

TEST_SUITE_END();

}
