/* lenovo_tcpa_block_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Tests of the TCPA blocks of ThinkPads.
 */

#include <cstddef>
#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffsparser.h"
#include "../../messages.h"
#include "../../parserinvariants.h"
#include "../../records.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "../../utility.h"
#include "../formats.h"
#include "../intel/intel_microcode.h"
#include "../uefi/uefi_file.h"
#include "../uefi/uefi_section.h"
#include "lenovo_tcpa_block.h"

namespace {

TEST_SUITE_BEGIN("lenovo_tcpa_block");

static const size_t VOLUME_SIZE = 0x1000;
static const size_t FILE_DATA = 0x60; // Behind the headers of the volume and of its first file
static const std::string VERSION = "TEST1";

static std::string sha1Text(const std::string & data)
{
    return byteString(hashOf(TCG_HASH_ALGORITHM_ID_SHA1, toBytes(data)));
}

static std::string recordHeader(const UINT8 index, const UINT8 type, const size_t size)
{
    const char bytes[] = { (char)index, (char)type, (char)size };
    return std::string(bytes, sizeof(bytes));
}

static std::string hashRecord(const UINT8 index, const UINT8 type, const std::string & sha1,
                              const size_t offset = 0, const size_t size = 0)
{
    std::string record = recordHeader(index, type, sizeof(LENOVO_TCPA_HASH_RECORD)) + sha1;
    record.resize(sizeof(LENOVO_TCPA_HASH_RECORD));
    put(record, offsetof(LENOVO_TCPA_HASH_RECORD, Offset), offset, 4);
    put(record, offsetof(LENOVO_TCPA_HASH_RECORD, Size), size, 4);
    return record;
}

static std::string emptyRecord()
{
    return hashRecord(0, LENOVO_TCPA_RECORD_EMPTY, std::string());
}

static std::string signatureRecord()
{
    const size_t size = sizeof(LENOVO_TCPA_SIGNATURE_RECORD);
    return recordHeader(LENOVO_TCPA_INDEX_SIGNATURE, LENOVO_TCPA_RECORD_OTHER, size)
        + std::string(size - sizeof(LENOVO_TCPA_RECORD_HEADER), 's');
}

static std::string microcodeRecord(const std::string & microcode)
{
    std::string record =
        recordHeader(0, LENOVO_TCPA_RECORD_MICROCODE, sizeof(LENOVO_TCPA_MICROCODE_RECORD)) + sha1Text(microcode);
    record += microcode.substr(offsetof(INTEL_MICROCODE_HEADER, DateYear), 8) + signatureRecord() + '\0';
    return record;
}

static std::string block(const std::string & kind, const std::string & records)
{
    return "TCPA" + kind + VERSION + "02/03/01" + "IBMSECUR" + records;
}

static std::string volumeWith(const char data)
{
    return ffsVolume({ ffsFile(0x31, EFI_FV_FILETYPE_RAW, std::string(0x100, data)) }, VOLUME_SIZE);
}

// Every record with its name and the line that says whether its hash fits
static std::vector<std::string> results(const TreeModel & model, const UModelIndex & block)
{
    std::vector<std::string> lines;
    for (int i = 0; i < model.rowCount(block); i++) {
        const UModelIndex record = model.index(i, 0, block);
        CHECK(model.type(record) == Types::LenovoTcpaRecord);
        std::string line = str(model.name(record));
        const std::string info = str(model.info(record)) + "\n";
        const size_t start = info.find("\nHash: ");
        if (start != std::string::npos)
            line += info.substr(start, info.find("\n", start + 1) - start).replace(0, 6, ":");
        lines.push_back(line);
    }
    return lines;
}

TEST_CASE("A TCPA block shows its records, and the hashes cover the ranges and microcodes of the image")
{
    const std::string first = volumeWith('a');
    const std::string second = volumeWith('b');
    const std::string microcode = microcodeUpdate(0x3D0, 0x400);
    const std::string microcodes = ffsVolume({ ffsFile(0x32, EFI_FV_FILETYPE_RAW, microcode) }, VOLUME_SIZE);
    const size_t start = microcodes.find(microcode) + 3 * VOLUME_SIZE;
    std::string otherMicrocode = microcode;
    otherMicrocode[sizeof(INTEL_MICROCODE_HEADER)] ^= 1;

    // Offsets count from the start of the second volume in one block, and of the image in the other
    const std::string main = block(
        "BIOS",
        hashRecord(0, LENOVO_TCPA_RECORD_MAIN_RANGE, sha1Text(second), 0, VOLUME_SIZE)
            + hashRecord(0, LENOVO_TCPA_RECORD_MAIN_FILE, sha1Text(second.substr(FILE_DATA, 8)), FILE_DATA, 8)
            + hashRecord(1, LENOVO_TCPA_RECORD_MAIN_RANGE, sha1Text("other"), 0, 5)
            + emptyRecord()
            + signatureRecord());
    const std::string boot = block(
        "BBLK",
        hashRecord(0xF9, LENOVO_TCPA_RECORD_OTHER, sha1Text("what it is of isn't known"))
            + hashRecord(LENOVO_TCPA_INDEX_VERSION, LENOVO_TCPA_RECORD_OTHER, sha1Text(VERSION))
            + hashRecord(0, LENOVO_TCPA_RECORD_BOOT_BLOCK, sha1Text(second), VOLUME_SIZE, VOLUME_SIZE)
            + hashRecord(0, LENOVO_TCPA_RECORD_BOOT_BLOCK_RANGE, sha1Text(first.substr(8)), 8, VOLUME_SIZE - 8)
            + hashRecord(0, LENOVO_TCPA_RECORD_BOOT_BLOCK_FILE, sha1Text(""), 0, 0)
            + emptyRecord()
            + signatureRecord());
    const std::string cpu =
        block("CPUH", microcodeRecord(microcode) + microcodeRecord(otherMicrocode) + emptyRecord());
    std::string blocks = std::string(8, 'x') + main + boot + cpu;
    blocks.resize(VOLUME_SIZE, '\xFF');
    const UByteArray image = toBytes(first + second + blocks + microcodes);

    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(image).empty());
    CHECK(parser.getMessages().empty());
    REQUIRE(countItems(model, Types::LenovoTcpaBlock) == 3);
    const UModelIndex mainBlock = firstItem(model, Types::LenovoTcpaBlock);
    const UModelIndex bootBlock = model.index(mainBlock.row() + 1, 0, mainBlock.parent());
    const UModelIndex cpuBlock = model.index(mainBlock.row() + 2, 0, mainBlock.parent());
    CHECK(str(model.text(mainBlock)) == "BIOS");
    CHECK(str(model.info(mainBlock)).find("Block kind: BIOS\nVersion: TEST1\nDate: 02/03/01")
          != std::string::npos);
    CHECK(model.fullSize(mainBlock) == main.size());
    CHECK(model.fullSize(bootBlock) == boot.size());
    CHECK(model.fullSize(cpuBlock) == cpu.size());

    const std::vector<std::string> mainResults = { "Main range hash: valid", "Main range hash: valid",
                                                   "Main range hash: not verified, no range of the image has it",
                                                   "Empty record", "Signature" };
    CHECK(results(model, mainBlock) == mainResults);
    const std::vector<std::string> bootResults = {
        "Unknown hash",
        "Version hash: valid",
        "Boot block hash: valid",
        "Boot block range hash: valid",
        "Boot block range hash: not verified, no range of the image has it",
        "Empty record",
        "Signature"
    };
    CHECK(results(model, bootBlock) == bootResults);
    const std::vector<std::string> cpuResults = {
        "Microcode hash: valid", "Microcode hash: not verified, the image doesn't hold the microcode",
        "Empty record"
    };
    CHECK(results(model, cpuBlock) == cpuResults);
    CHECK(str(model.info(model.index(0, 0, cpuBlock))).find("\nDate: 2020-06-15\n") != std::string::npos);
    CHECK(str(model.info(model.index(0, 0, mainBlock))).find("\nBase of the range: 1000h\n") != std::string::npos);

    const std::vector<INTEGRITY_RECORD> ranges = integrityOf(model, mainBlock);
    REQUIRE(ranges.size() == 3);
    CHECK(ranges[0].mechanism == IntegrityMechanisms::LenovoTcpaBlock);
    CHECK(ranges[0].algorithm == TCG_HASH_ALGORITHM_ID_SHA1);
    CHECK(ranges[0].result == IntegrityResults::Valid);
    CHECK(ranges[0].offset == VOLUME_SIZE);
    CHECK(ranges[0].size == VOLUME_SIZE);
    CHECK(ranges[1].offset == VOLUME_SIZE + FILE_DATA);
    CHECK(ranges[0].group != ranges[1].group);
    // No range of the image has the third hash
    CHECK(ranges[2].result == IntegrityResults::NotVerified);
    CHECK(ranges[2].offset == 0);
    CHECK(ranges[2].size == 0);
    const std::vector<INTEGRITY_RECORD> updates = integrityOf(model, cpuBlock);
    REQUIRE(updates.size() == 1);
    CHECK(updates[0].offset == start);
    CHECK(updates[0].size == microcode.size());
    CHECK(str(parser.getSecurityInfo()).find("Lenovo TCPA block BBLK found at base ") != std::string::npos);
}

TEST_CASE("A range of a TCPA block counts in every image of a dump that has it")
{
    const std::string volume = volumeWith('a');
    const std::string records =
        hashRecord(0, LENOVO_TCPA_RECORD_MAIN_RANGE, sha1Text(volume), 0, VOLUME_SIZE) + emptyRecord();
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(volume + volumeWith('b') + volume + block("BIOS", records))) == U_SUCCESS);
    const std::vector<INTEGRITY_RECORD> ranges = integrityOf(model, firstItem(model, Types::LenovoTcpaBlock));
    REQUIRE(ranges.size() == 2);
    CHECK(ranges[0].offset == 0);
    CHECK(ranges[1].offset == 2 * VOLUME_SIZE);
}

TEST_CASE("A range of a TCPA block can count from the start of an image that begins with other data")
{
    const std::string volume = volumeWith('a');
    const std::string records =
        hashRecord(0, LENOVO_TCPA_RECORD_BOOT_BLOCK, sha1Text(volume), VOLUME_SIZE, VOLUME_SIZE) + emptyRecord();
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(std::string(VOLUME_SIZE, 'x') + volume + block("BBLK", records))) == U_SUCCESS);
    const std::vector<INTEGRITY_RECORD> ranges = integrityOf(model, firstItem(model, Types::LenovoTcpaBlock));
    REQUIRE(ranges.size() == 1);
    CHECK(ranges[0].offset == VOLUME_SIZE);
}

TEST_CASE("The hash of a packed microcode is verified, but covers no bytes of the image")
{
    const std::string microcode = microcodeUpdate(0x3D0, 0x400);
    const std::string volume = ffsVolume({ ffsFile(0x33, EFI_FV_FILETYPE_RAW, microcode) }, VOLUME_SIZE);
    const std::string packed = zlibSection(ffsSection(EFI_SECTION_FIRMWARE_VOLUME_IMAGE, volume));
    const std::string outer = ffsVolume({ ffsFile(0x32, EFI_FV_FILETYPE_FIRMWARE_VOLUME_IMAGE, packed) });
    const std::string records = microcodeRecord(microcode) + emptyRecord();
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(outer + block("CPUH", records))) == U_SUCCESS);
    REQUIRE(countItems(model, Types::IntelMicrocode) == 1);
    const UModelIndex cpuBlock = firstItem(model, Types::LenovoTcpaBlock);
    const std::vector<std::string> expected = { "Microcode hash: valid", "Empty record" };
    CHECK(results(model, cpuBlock) == expected);
    CHECK(integrityOf(model, cpuBlock).empty());
}

TEST_CASE("A wrong version hash of a TCPA block is invalid")
{
    const std::string records =
        hashRecord(LENOVO_TCPA_INDEX_VERSION, LENOVO_TCPA_RECORD_OTHER, sha1Text("TEST2")) + emptyRecord();
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(volumeWith('a') + block("BBLK", records))) == U_SUCCESS);
    const std::vector<std::string> expected = { "Version hash: invalid", "Empty record" };
    CHECK(results(model, firstItem(model, Types::LenovoTcpaBlock)) == expected);
    const std::string text = "Version hash of the Lenovo TCPA block is invalid";
    REQUIRE(countMessages(parser, text, firstItem(model, Types::LenovoTcpaRecord)) == 1);
    CHECK(messageLevel(parser, text) == MessageLevels::Error);
}

TEST_CASE("Data that only starts like a TCPA block is none")
{
    const std::string range = hashRecord(0, LENOVO_TCPA_RECORD_MAIN_RANGE, std::string(SHA1_HASH_SIZE, 'h'), 0, 8);
    const std::string good = block("BIOS", range + emptyRecord() + signatureRecord());
    std::string otherVendor = good;
    otherVendor[offsetof(LENOVO_TCPA_BLOCK_HEADER, Vendor)] = 'J';
    std::string otherType = good;
    otherType[sizeof(LENOVO_TCPA_BLOCK_HEADER) + offsetof(LENOVO_TCPA_RECORD_HEADER, Type)] = 'A';
    std::string otherSize = good;
    otherSize[sizeof(LENOVO_TCPA_BLOCK_HEADER) + offsetof(LENOVO_TCPA_RECORD_HEADER, Size)] ^= 1;
    std::string many;
    for (int i = 1; i < LENOVO_TCPA_MAX_RECORDS; i++)
        many += range;
    const struct {
        std::string data;
        size_t size;
    } cases[] = {
        { good, good.size() },
        { good + "behind it", good.size() },
        // Without all of its signature the block ends behind the empty record
        { good.substr(0, good.size() - 1), good.size() - sizeof(LENOVO_TCPA_SIGNATURE_RECORD) },
        { block("CPUH", emptyRecord() + range),
          sizeof(LENOVO_TCPA_BLOCK_HEADER) + sizeof(LENOVO_TCPA_HASH_RECORD) },
        { block("BIOS", range), 0 },
        { block("BIOS", range + emptyRecord().substr(1)), 0 },
        { otherVendor, 0 },
        { otherType, 0 },
        { otherSize, 0 },
        { block("BIOS", recordHeader(0, 'A', 0) + range + emptyRecord()), 0 },
        { good.substr(0, sizeof(LENOVO_TCPA_BLOCK_HEADER) - 1), 0 },
        // With as many records as there can be, and with one more
        { block("BIOS", many + emptyRecord()),
          sizeof(LENOVO_TCPA_BLOCK_HEADER) + LENOVO_TCPA_MAX_RECORDS * range.size() },
        { block("BIOS", many + range + emptyRecord()), 0 },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const UByteArray data = toBytes(cases[i].data);
        TreeModel model;
        ParserContext context(&model);
        RawAreaSearch search(context, data);
        CHECK(lenovoTcpaBlockSize(search, 0) == cases[i].size);
    }
}

TEST_SUITE_END();

}
