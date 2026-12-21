/* coreboot_cbfs_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Tests of CBFS.
 */

#include <cstddef>
#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../crypto/sha2.h"
#include "../../ffsparser.h"
#include "../../parserinvariants.h"
#include "../../resolver.h"
#include "../../records.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "../../utility.h"
#include "../uefi/uefi_file.h"
#include "../uefi/uefi_section.h"
#include "coreboot_cbfs.h"

namespace {

TEST_SUITE_BEGIN("coreboot_cbfs");

static std::string number(const UINT32 value)
{
    std::string bytes;
    for (int shift = 24; shift >= 0; shift -= 8)
        bytes += (char)(value >> shift & 0xFF);
    return bytes;
}

static std::string attribute(const UINT32 tag, const std::string & data)
{
    return number(tag) + number((UINT32)(sizeof(CBFS_ATTRIBUTE) + data.size())) + data;
}

static std::string hashAttribute(const std::string & data)
{
    std::string hash(32, '\0');
    sha256(data.data(), (unsigned long)data.size(), &hash[0]);
    return attribute(CBFS_ATTRIBUTE_HASH, number(CBFS_HASH_SHA256) + hash);
}

// The name is padded with zeros to 16 bytes, and has none behind it when it fills them
static std::string cbfsFile(const UINT32 type, const std::string & name, const std::string & data,
                            const std::string & attributes = std::string())
{
    std::string paddedName = name;
    paddedName.resize(16, '\0');
    const UINT32 nameEnd = (UINT32)(sizeof(CBFS_FILE_HEADER) + paddedName.size());
    const UINT32 attributesOffset = attributes.empty() ? 0 : nameEnd;
    return "LARCHIVE"
        + number((UINT32)data.size())
        + number(type)
        + number(attributesOffset)
        + number(nameEnd + (UINT32)attributes.size())
        + paddedName
        + attributes
        + data;
}

static std::string aligned(std::string data, const char fill = '\xFF')
{
    data.resize((data.size() + CBFS_FILE_ALIGNMENT - 1) / CBFS_FILE_ALIGNMENT * CBFS_FILE_ALIGNMENT, fill);
    return data;
}

TEST_CASE("The files of a CBFS are items with their names, types and attributes")
{
    const std::string stage =
        attribute(CBFS_ATTRIBUTE_STAGE, number(1) + number(0x2000) + number(0x10) + number(0x800));
    const std::string packed =
        attribute(CBFS_ATTRIBUTE_COMPRESSION, number(CBFS_COMPRESSION_ZSTD) + number(0x5000));
    const std::string data = "data";
    const std::string files = aligned(cbfsFile(CBFS_FILE_RAW, "config", data, hashAttribute(data)))
        + aligned(cbfsFile(CBFS_FILE_STAGE, "fallback/stage", "code", stage), '\x5A') // Old data in the alignment
        + aligned(cbfsFile(CBFS_FILE_RAW, "locale", "xyz", packed + std::string(8, '\xFF')))
        + aligned(cbfsFile(CBFS_FILE_EMPTY, "", std::string(0x30, '\xFF')))
        + aligned(cbfsFile(CBFS_FILE_CMOS_LAYOUT, "cmos_layout.bin", "cmos"));
    // It doesn't start at a boundary of the image
    const UByteArray image = imageWithControllerFirmware("data" + files + "rest");
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(image).empty());
    CHECK_FALSE(hasMessage(parser, "CBFS"));

    REQUIRE(countItems(model, Types::CbfsFileSystem) == 1);
    const UModelIndex index = firstItem(model, Types::CbfsFileSystem);
    CHECK(model.name(index) == UString("CBFS"));
    CHECK(itemTypeToUString(Types::CbfsFileSystem) == UString("CBFS"));
    CHECK(model.fullSize(index) == files.size());
    CHECK(str(model.info(index)).find("File count: 5") != std::string::npos);
    REQUIRE(model.rowCount(index) == 5);

    const UModelIndex config = model.index(0, 0, index);
    CHECK(model.name(config) == UString("CBFS file"));
    CHECK(model.text(config) == UString("config"));
    CHECK(itemTypeToUString(Types::CbfsFile) == UString("CBFS file"));
    CHECK(itemSubtypeToUString(Types::CbfsFile, model.subtype(config)) == UString("Raw"));
    CHECK(model.body(config) == toBytes(data));
    CHECK(isUniformByte(model.tail(config), 0xFF) > 0);
    CHECK(str(model.info(config)).find("File name: config\nFile type: 50h\nSHA256 data hash: valid")
          != std::string::npos);
    CHECK(str(uniqueItemName(config)) == "CBFS_file_Raw_CBFS_file_config");

    const UModelIndex code = model.index(1, 0, index);
    CHECK(itemSubtypeToUString(Types::CbfsFile, model.subtype(code)) == UString("Stage"));
    CHECK(str(model.info(code))
              .find("File type: 11h\nLoad address: 100002000h\nEntry point: 100002010h\n"
                    "Memory size: 800h (2048)")
          != std::string::npos);
    CHECK(str(model.info(model.index(2, 0, index)))
              .find("File type: 50h\nCompression algorithm: Zstandard\nUncompressed size: 5000h (20480)")
          != std::string::npos);

    const UModelIndex empty = model.index(3, 0, index);
    CHECK(itemSubtypeToUString(Types::CbfsFile, model.subtype(empty)) == UString("Empty"));
    CHECK(model.text(empty).isEmpty());
    CHECK(str(model.info(empty)).find("File name") == std::string::npos);
    CHECK(itemSubtypeToUString(Types::CbfsFile, model.subtype(model.index(4, 0, index)))
          == UString("CMOS layout"));
}

TEST_CASE("A wrong hash of a CBFS file is an error, and one of another kind isn't verified")
{
    const std::string data = "data";
    std::string wrong = hashAttribute(data);
    wrong[wrong.size() - 1] = (char)(wrong[wrong.size() - 1] ^ 1);
    const std::string other = attribute(CBFS_ATTRIBUTE_HASH, number(1) + std::string(20, '\x11'));
    const std::string files = aligned(cbfsFile(CBFS_FILE_RAW, "wrong", data, wrong))
        + aligned(cbfsFile(CBFS_FILE_RAW, "other", data, other));
    const UByteArray image = imageWithControllerFirmware(files);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(image).empty());
    const UModelIndex index = firstItem(model, Types::CbfsFileSystem);
    REQUIRE(model.rowCount(index) == 2);
    CHECK(countMessages(parser, "Hash of the CBFS file is invalid", model.index(0, 0, index)) == 1);
    CHECK(str(model.info(model.index(0, 0, index))).find("SHA256 data hash: invalid") != std::string::npos);
    CHECK(str(model.info(model.index(1, 0, index))).find("Data hash: not verified, the algorithm isn't supported")
          != std::string::npos);

    // The hash covers the data of the file alone
    const std::vector<INTEGRITY_RECORD> records = integrityOf(model, model.index(0, 0, index));
    REQUIRE(records.size() == 1);
    CHECK(records[0].mechanism == IntegrityMechanisms::CbfsFileHash);
    CHECK(records[0].result == IntegrityResults::Invalid);
    CHECK(records[0].offset
          == model.base(model.index(0, 0, index)) + model.header(model.index(0, 0, index)).size());
    CHECK(records[0].size == data.size());
}

TEST_CASE("The hash of a CBFS file without data is verified, but covers no bytes")
{
    const std::string none;
    const std::string files = aligned(cbfsFile(CBFS_FILE_RAW, "empty", none, hashAttribute(none)))
        + aligned(cbfsFile(CBFS_FILE_RAW, "other", "data"));
    const UByteArray image = imageWithControllerFirmware(files);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK_FALSE(hasMessage(parser, "invariant"));
    CHECK(ParserInvariants(&model).verify(image).empty());
    const UModelIndex file = model.index(0, 0, firstItem(model, Types::CbfsFileSystem));
    REQUIRE(file.isValid());
    CHECK(str(model.info(file)).find("SHA256 data hash: valid") != std::string::npos);
    CHECK(integrityOf(model, file).empty());
}

TEST_CASE("Attributes of a CBFS file that don't fit end the list of them")
{
    const std::string position = attribute(CBFS_ATTRIBUTE_POSITION, number(0x1234));
    const std::string alignment = attribute(CBFS_ATTRIBUTE_ALIGNMENT, number(0x40));
    const struct {
        std::string attributes;
        bool alignmentShown;
        bool hashShown;
    } cases[] = {
        { position + alignment, true, false },
        { position + std::string(8, '\0') + alignment, false, false },                               // A size of 0
        { position + number(CBFS_ATTRIBUTE_ALIGNMENT) + number(0x10) + number(0x40), false, false }, // Too large
        { position + attribute(CBFS_ATTRIBUTE_HASH, number(CBFS_HASH_SHA256) + "cut"), false, true },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const UByteArray image = imageWithControllerFirmware(
            cbfsFile(CBFS_FILE_RAW, "config", std::string(0x40, 'D'), cases[i].attributes));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        const std::string info = str(model.info(firstItem(model, Types::CbfsFile)));
        CHECK(info.find("Fixed position: 1234h") != std::string::npos);
        CHECK((info.find("Alignment: 40h") != std::string::npos) == cases[i].alignmentShown);
        CHECK((info.find("Data hash: not verified") != std::string::npos) == cases[i].hashShown);
    }
}

TEST_CASE("Data in a CBFS file is searched for known items, unless it is packed")
{
    const std::string update = microcodeUpdate(0x3D0, 0x400);
    const std::string packed =
        attribute(CBFS_ATTRIBUTE_COMPRESSION, number(CBFS_COMPRESSION_ZSTD) + number(0x5000));
    const std::string files = aligned(cbfsFile(CBFS_FILE_MICROCODE, "microcode", update))
        + aligned(cbfsFile(CBFS_FILE_RAW, "packed", update, packed));
    const UByteArray image = imageWithControllerFirmware(files);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(image).empty());
    const UModelIndex index = firstItem(model, Types::CbfsFileSystem);
    REQUIRE(model.rowCount(index) == 2);
    REQUIRE(model.rowCount(model.index(0, 0, index)) == 1);
    CHECK(model.type(model.index(0, 0, model.index(0, 0, index))) == Types::IntelMicrocode);
    CHECK(model.rowCount(model.index(1, 0, index)) == 0);
}

static std::string oldStage(const UINT32 compression, const std::string & data)
{
    std::string header(sizeof(CBFS_OLD_STAGE_HEADER), '\0');
    put(header, offsetof(CBFS_OLD_STAGE_HEADER, Compression), compression, 4);
    put(header, offsetof(CBFS_OLD_STAGE_HEADER, EntryPoint), 0x100040, 8);
    put(header, offsetof(CBFS_OLD_STAGE_HEADER, LoadAddress), 0x100000, 8);
    put(header, offsetof(CBFS_OLD_STAGE_HEADER, DataSize), data.size(), 4);
    put(header, offsetof(CBFS_OLD_STAGE_HEADER, MemorySize), 0x3000, 4);
    return header + data;
}

static std::string segment(const UINT32 type, const UINT32 compression, const UINT32 offset, const UINT32 size)
{
    return number(type)
        + number(compression)
        + number(offset)
        + number(0)
        + number(0x800000)
        + number(size)
        + number(0x9000);
}

TEST_CASE("A packed CBFS file and the code of an old stage are unpacked and searched")
{
    // The attribute and the header of the stage give the compression
    const std::string stream = compressedFixedFile();
    const std::string packed =
        attribute(CBFS_ATTRIBUTE_COMPRESSION, number(CBFS_COMPRESSION_LZMA) + number(0x1004));
    const std::string files = aligned(cbfsFile(CBFS_FILE_FSP, "fspm.bin", stream, packed))
        + aligned(cbfsFile(CBFS_FILE_OLD_STAGE, "ramstage", oldStage(CBFS_COMPRESSION_LZMA, stream)))
        + aligned(cbfsFile(CBFS_FILE_OLD_STAGE, "cut", oldStage(CBFS_COMPRESSION_LZMA, stream) + "x"));
    const UByteArray image = imageWithControllerFirmware(files);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(image).empty());
    const UModelIndex index = firstItem(model, Types::CbfsFileSystem);
    REQUIRE(model.rowCount(index) == 3);
    for (int i = 0; i < 2; i++) {
        CAPTURE(i);
        const UModelIndex file = model.index(i, 0, index);
        CHECK(model.compressed(file));
        CHECK(model.body(file) == toBytes(stream));
        CHECK(firstItem(model, Types::Volume, file).isValid());
    }
    const UModelIndex stage = model.index(1, 0, index);
    CHECK(model.headerSize(stage) == sizeof(CBFS_FILE_HEADER) + 16 + sizeof(CBFS_OLD_STAGE_HEADER));
    CHECK(str(model.info(stage))
              .find("File type: 10h\nCompression algorithm: LZMA\nLoad address: 00100000h\n"
                    "Entry point: 00100040h\nMemory size: 3000h (12288)")
          != std::string::npos);
    // Without its header the data aren't those of a stage
    const UModelIndex cut = model.index(2, 0, index);
    CHECK_FALSE(model.compressed(cut));
    CHECK(str(model.info(cut)).find("Load address") == std::string::npos);
}

// An LZ4 frame with one block that is stored
static std::string storedLz4Frame(const std::string & data)
{
    std::string frame =
        std::string("\x04\x22\x4D\x18\x60\x40\xC0", 7) + std::string(4, '\0') + data + std::string(4, '\0');
    put(frame, 7, data.size() | 0x80000000, 4);
    return frame;
}

TEST_CASE("A CBFS file packed with LZ4 is unpacked up to the size its attribute gives")
{
    const std::string update = microcodeUpdate(0x3D0, 0x400);
    const std::string frame = storedLz4Frame(update);
    // A size no stream of this length can have doesn't count for what may be unpacked
    const UINT32 sizes[] = { (UINT32)update.size(), 0xFFFFFFFF, (UINT32)update.size() - 1 };
    for (size_t i = 0; i < sizeof(sizes) / sizeof(sizes[0]); i++) {
        CAPTURE(i);
        const std::string packed =
            attribute(CBFS_ATTRIBUTE_COMPRESSION, number(CBFS_COMPRESSION_LZ4) + number(sizes[i]));
        const UByteArray image = imageWithControllerFirmware(
            aligned(cbfsFile(CBFS_FILE_MICROCODE, "microcode", frame, packed)) + std::string(0x8000, 'x'));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        const UModelIndex file = firstItem(model, Types::CbfsFile);
        const bool fits = i < 2;
        CHECK(model.compressed(file) == fits);
        CHECK(firstItem(model, Types::IntelMicrocode, file).isValid() == fits);
        CHECK(hasMessage(parser, "CBFS file can't be unpacked") == !fits);
    }
}

TEST_CASE("The segments of a payload are items, and packed ones are unpacked")
{
    const std::string stream = compressedFixedFile();
    const UINT32 listSize = 4 * sizeof(CBFS_PAYLOAD_SEGMENT);
    const UINT32 dataOffset = listSize + 8 + (UINT32)stream.size();
    const std::string list = segment(CBFS_SEGMENT_CODE, CBFS_COMPRESSION_LZMA, listSize + 8, (UINT32)stream.size())
        + segment(CBFS_SEGMENT_BSS, 0, 0, 0)
        + segment(CBFS_SEGMENT_DATA, CBFS_COMPRESSION_NONE, dataOffset, 4)
        + segment(CBFS_SEGMENT_ENTRY, 0, 0, 0);
    const std::string payload = list + std::string(8, 'p') + stream + "data" + "rest";
    const UByteArray image = imageWithControllerFirmware(aligned(cbfsFile(CBFS_FILE_PAYLOAD, "payload", payload)));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(image).empty());
    const UModelIndex file = firstItem(model, Types::CbfsFile);
    CHECK(str(model.info(file)).find("File type: 20h\nEntry point: 00800000h") != std::string::npos);
    REQUIRE(model.rowCount(file) == 4);
    CHECK(model.type(model.index(0, 0, file)) == Types::Padding);

    const UModelIndex code = model.index(1, 0, file);
    CHECK(model.name(code) == UString("CBFS payload segment"));
    CHECK(itemTypeToUString(Types::CbfsPayloadSegment) == UString("CBFS payload segment"));
    CHECK(itemSubtypeToUString(Types::CbfsPayloadSegment, model.subtype(code)) == UString("Code"));
    CHECK(str(model.info(code))
              .find("Segment type: 434F4445h\nCompression algorithm: LZMA\nLoad address: 00800000h\n"
                    "Memory size: 9000h (36864)")
          != std::string::npos);
    CHECK(firstItem(model, Types::Volume, code).isValid());

    const UModelIndex dataItem = model.index(2, 0, file);
    CHECK(itemSubtypeToUString(Types::CbfsPayloadSegment, model.subtype(dataItem)) == UString("Data"));
    CHECK(model.body(dataItem) == toBytes("data"));
    CHECK(model.type(model.index(3, 0, file)) == Types::Padding);
}

TEST_CASE("A payload with a list of segments that doesn't fit its data stays whole")
{
    const UINT32 listSize = 2 * sizeof(CBFS_PAYLOAD_SEGMENT);
    const std::string entry = segment(CBFS_SEGMENT_ENTRY, 0, 0, 0);
    const std::string lists[] = {
        segment(CBFS_SEGMENT_CODE, 0, listSize - 1, 4) + entry,      // The data are in the list
        segment(CBFS_SEGMENT_CODE, 0, listSize, 0xFFFFFFFF) + entry, // More data than there is
        segment(CBFS_SEGMENT_CODE, 0, listSize, 4),                  // No entry point
    };
    for (size_t i = 0; i < sizeof(lists) / sizeof(lists[0]); i++) {
        CAPTURE(i);
        const std::string payload = lists[i] + "data";
        const UByteArray image =
            imageWithControllerFirmware(aligned(cbfsFile(CBFS_FILE_PAYLOAD, "payload", payload)));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        CHECK(countItems(model, Types::CbfsPayloadSegment) == 0);
        CHECK(model.body(firstItem(model, Types::CbfsFile)) == toBytes(payload));
    }
}

TEST_CASE("A CBFS file whose data can't be unpacked is an error, and one that unpacks to too much stays packed")
{
    const std::string packed =
        attribute(CBFS_ATTRIBUTE_COMPRESSION, number(CBFS_COMPRESSION_LZMA) + number(0x1004));
    std::string large = compressedFixedFile();
    put(large, 5, 100 << 20, 8); // More than 16 times the size of the image, and less than a stream may give
    const std::string files = aligned(cbfsFile(CBFS_FILE_RAW, "damaged", std::string(0x40, '\x11'), packed))
        + aligned(cbfsFile(CBFS_FILE_RAW, "large", large, packed))
        + aligned(cbfsFile(CBFS_FILE_RAW, "large too", large, packed));
    const UByteArray image = imageWithControllerFirmware(files);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(image).empty());
    const UModelIndex index = firstItem(model, Types::CbfsFileSystem);
    REQUIRE(model.rowCount(index) == 3);
    CHECK(countMessages(parser, "CBFS file can't be unpacked", model.index(0, 0, index)) == 1);
    // One message for all of them
    CHECK(countMessages(parser, "Packed data unpacks to too much", model.index(1, 0, index)) == 1);
    CHECK(countMessages(parser, "Packed data unpacks to too much", model.index(2, 0, index)) == 0);
    for (int i = 0; i < 3; i++)
        CHECK_FALSE(model.compressed(model.index(i, 0, index)));
}

TEST_CASE("A SEC core in a CBFS file is that of an FSP, so the image needs no volume top file")
{
    const std::string secCore = ffsFile(0x21, EFI_FV_FILETYPE_SECURITY_CORE, teSection(0, 0, 0));
    const std::string volume = ffsVolume({ secCore }, 0x1000);
    const bool inFile[] = { true, false };
    for (size_t i = 0; i < 2; i++) {
        CAPTURE(i);
        TreeModel model;
        FfsParser parser(&model);
        const std::string data = inFile[i] ? cbfsFile(CBFS_FILE_FSP, "fspm.bin", volume) : volume;
        REQUIRE(parser.parse(imageWithControllerFirmware(data)) == U_SUCCESS);
        CHECK(countItems(model, Types::Volume) == 2);
        CHECK(hasMessage(parser, "Not a single Volume Top File is found") == !inFile[i]);
    }
}

TEST_CASE("Data with the signature of a CBFS file and fields that make no sense is none")
{
    const struct {
        size_t offset;
        std::string bytes;
    } cases[] = {
        { 4, "HIVX" },
        { 8, "\x7F" },                  // More data than there is
        { 16, number(0x18) },           // The attributes where the name is
        { 16, number(0x28) },           // The attributes where the data is
        { 20, number(0x18) },           // No room for a name
        { 20, number(0xFFFFFFF0) },     // Wraps around with the size of the data
        { 24, std::string(1, '\x01') }, // A name that isn't text
        { 24, std::string(16, 'A') },   // A name without an end
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string file = cbfsFile(CBFS_FILE_RAW, "config", std::string(0x20, 'D'));
        file.replace(cases[i].offset, cases[i].bytes.size(), cases[i].bytes);
        const UByteArray image = imageWithControllerFirmware(file);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        CHECK(countItems(model, Types::CbfsFileSystem) == 0);
    }
}

TEST_CASE("A CBFS ends behind its last file, with the blank bytes up to the next boundary")
{
    const std::string file = cbfsFile(CBFS_FILE_RAW, "config", "data");
    const struct {
        std::string data;
        UINT32 size;
        int count;
    } cases[] = {
        { file + "x", (UINT32)file.size(), 1 },
        { aligned(file), (UINT32)aligned(file).size(), 1 },
        { aligned(file, '\x5A'), (UINT32)file.size(), 1 },
        // The second file isn't at a boundary
        { aligned(file) + std::string(8, '\xFF') + file, (UINT32)aligned(file).size(), 2 },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const UByteArray image = imageWithControllerFirmware(cases[i].data);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        REQUIRE(countItems(model, Types::CbfsFileSystem) == cases[i].count);
        CHECK(model.fullSize(firstItem(model, Types::CbfsFileSystem)) == cases[i].size);
    }
}

static std::string masterHeader(const UINT32 architecture = CBFS_ARCHITECTURE_NOT_SET)
{
    return number(CBFS_MASTER_HEADER_SIGNATURE)
        + number(0x31313132)
        + number(0x800000)
        + number(4)
        + number(CBFS_FILE_ALIGNMENT)
        + number(0x100)
        + number(architecture)
        + number(0);
}

TEST_CASE("The info of a master header has its fields")
{
    const std::string headers[] = { masterHeader(), masterHeader(0x10), "?" + masterHeader().substr(1),
                                    masterHeader().substr(0, sizeof(CBFS_MASTER_HEADER) - 1) };
    const std::string fields = "Version: 31313132h\nFlash size: 800000h (8388608)\nBoot block size: 4h (4)\n"
                               "Alignment: 40h (64)\nFiles offset: 100h\nArchitecture: ";
    const std::string expected[] = { fields + "not set", fields + "10h", "", "" };
    for (size_t i = 0; i < sizeof(headers) / sizeof(headers[0]); i++) {
        CAPTURE(i);
        const std::string file = cbfsFile(CBFS_FILE_MASTER_HEADER, "master header", headers[i]);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(imageWithControllerFirmware(file)) == U_SUCCESS);
        const std::string info = str(model.info(firstItem(model, Types::CbfsFile)));
        if (expected[i].empty())
            CHECK(info.find("Architecture") == std::string::npos);
        else
            CHECK(info.find(expected[i]) != std::string::npos);
    }
}

// A CBFS that ends with a boot block. The volume in it has two images, linked for another address. The block has a
// FIT at its start, and the address of the master header at its end
struct BootImage {
    std::string header;
    std::string volumeFile;
    std::string block;
    UINT32 masterHeaderAddress; // 0 for the right one
    BootImage() : masterHeaderAddress(0)
    {
        const std::string firstImage = ffsFile(0x61, EFI_FV_FILETYPE_FREEFORM, teSection(0x200000, 0x28, 0x10));
        const std::string secondImage = ffsFile(0x62, EFI_FV_FILETYPE_FREEFORM,
                                                teSection(0x200000 + (firstImage.size() + 7) / 8 * 8, 0x28, 0x10));
        header = aligned(cbfsFile(CBFS_FILE_MASTER_HEADER, "master", masterHeader()));
        volumeFile = aligned(cbfsFile(CBFS_FILE_FSP, "fsps.bin", ffsVolume({ firstImage, secondImage }, 0x1000)));
        const UINT32 fitAddress = (UINT32)(0x100000000ULL - blockSize);
        block = fitTable(std::vector<std::pair<UINT64, UINT8>>(1, std::make_pair(0, INTEL_FIT_TYPE_EMPTY)));
        block.resize(blockSize, '\x90');
        put(block, blockSize - INTEL_FIT_POINTER_OFFSET, fitAddress, 4);
        put(block, blockSize - 16, 0x00FFFDE9, 4); // Jumps to the start of the block
        put(block, blockSize - 15, (UINT16)(16 - 3 - blockSize), 2);
    }
    std::string fileSystem() const
    {
        // Makes the block end at a boundary, as real ones do
        const std::string padding = attribute(CBFS_ATTRIBUTE_PADDING, std::string(16, '\0'));
        std::string data = header + volumeFile + cbfsFile(CBFS_FILE_BOOT_BLOCK, "bootblock", block, padding);
        const UINT32 rightAddress = (UINT32)(0x100000000ULL - (data.size() - masterHeaderOffset));
        const UINT32 address = masterHeaderAddress != 0 ? masterHeaderAddress : rightAddress;
        put(data, data.size() - 4, address, 4);
        return data;
    }
    static const UINT32 blockSize = 0x100;
    static const UINT32 masterHeaderOffset = sizeof(CBFS_FILE_HEADER) + 16;
};

TEST_CASE("The boot block of a coreboot image that leads to the master header ends at 4 GB")
{
    const std::string volume = ffsVolume(std::vector<std::string>(), 0x1000);
    const UByteArray image = toBytes(volume + BootImage().fileSystem());
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(image).empty());
    const std::vector<ADDRESS_MAPPING_RECORD> mappings = mappingsOf(model, model.index(0, 0));
    REQUIRE(mappings.size() == 1);
    CHECK(mappings[0].addressDiff == 0x100000000ULL - image.size());

    const UModelIndex files = firstItem(model, Types::CbfsFileSystem);
    const UModelIndex block = model.index(model.rowCount(files) - 1, 0, files);
    REQUIRE(model.subtype(block) == CBFS_FILE_BOOT_BLOCK);
    CHECK(recoveryPathCount(model, block, RecoveryPathReasons::BootBlock) == 1);
    CHECK(str(model.info(block)).find("Reset vector: E9 0D FF 00 90 90 90 90\nMaster header address: FFFF")
          != std::string::npos);
    CHECK(countItems(model, Types::IntelFit) == 1);
    const std::vector<REFERENCE_RECORD> references = referencesOf(model, block);
    REQUIRE(references.size() == 3);
    const UINT8 purposes[] = { ReferencePurposes::ResetVector, ReferencePurposes::MasterHeader,
                               ReferencePurposes::FitPointer };
    for (size_t i = 0; i < 3; i++) {
        CAPTURE(i);
        ReferenceTarget target;
        CHECK(references[i].purpose == purposes[i]);
        REQUIRE(resolveReference(&model, block, references[i], target));
        if (purposes[i] == ReferencePurposes::MasterHeader)
            CHECK(target.item == model.index(0, 0, files));
        else
            CHECK(model.type(target.item) == Types::IntelFit);
    }

    // Coreboot copies the volume to memory, so its images may be linked for any address
    CHECK_FALSE(hasMessage(parser, "are linked for volume address"));
    const UModelIndex copied = firstItem(model, Types::Volume, files);
    CHECK(str(model.info(firstItem(model, Types::Section, copied))).find("but the image is at")
          != std::string::npos);
}

TEST_CASE("A boot block that leads to no master header or isn't at the end of the image gives no addresses")
{
    const std::string volume = ffsVolume(std::vector<std::string>(), 0x1000);
    BootImage elsewhere;
    BootImage outside;
    BootImage small;
    elsewhere.masterHeaderAddress = 0xFFFFFFE0;
    outside.masterHeaderAddress = 0xFF000000;
    small.block = small.block.substr(BootImage::blockSize - sizeof(X86_RESET_VECTOR_DATA) + 1);
    std::string otherType = BootImage().fileSystem();
    put(otherType, otherType.rfind("LARCHIVE") + offsetof(CBFS_FILE_HEADER, Type) + 3, CBFS_FILE_RAW, 1);
    // What is unpacked has no address
    const std::string files = cbfsFile(CBFS_FILE_RAW, "middle", BootImage().fileSystem());
    const std::string unpackedSize = number((UINT32)files.size());
    const std::string packed =
        cbfsFile(CBFS_FILE_RAW, "inner", storedLz4Frame(files),
                 attribute(CBFS_ATTRIBUTE_COMPRESSION, number(CBFS_COMPRESSION_LZ4) + unpackedSize));
    const struct {
        std::string data;
        bool hasInfo;
    } cases[] = {
        { volume + BootImage().fileSystem() + std::string(0x1000, '\xFF'), true },
        { BootImage().fileSystem() + std::string(0x40, 'x') + volume, true },
        { volume + elsewhere.fileSystem(), false },
        { volume + outside.fileSystem(), false },
        { volume + small.fileSystem(), false },
        { volume + otherType, false },
        { volume + packed, false },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(cases[i].data)) == U_SUCCESS);
        CHECK(mappingsOf(model, model.index(0, 0)).empty());
        const UModelIndex files = firstItem(model, Types::CbfsFileSystem);
        const UModelIndex block = model.index(model.rowCount(files) - 1, 0, files);
        const bool hasInfo = str(model.info(block)).find("Master header address") != std::string::npos;
        CHECK(hasInfo == cases[i].hasInfo);
    }
}

TEST_CASE("A CBFS stays with its file outside a volume, which the brute-force search finds")
{
    const std::string files = aligned(cbfsFile(CBFS_FILE_RAW, "config", "data"));
    const std::string file = ffsFile(0x41, EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, files));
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
    REQUIRE(countItems(normalModel, Types::CbfsFileSystem) == 1);
    // The item of the normal parse is marked for removal, and the one in the file follows it
    CHECK(countItems(model, Types::CbfsFileSystem) == 2);
    CHECK(countItems(model, Types::File) == countItems(normalModel, Types::File) + 1);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_SUITE_END();

}
