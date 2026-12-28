/* phoenix_volume_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the parser of Phoenix volumes.
 */

#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/parsed_image.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../buildsession.h"
#include "../../databases.h"
#include "../../ffsparser.h"
#include "../../itemcopies.h"
#include "../../listresolver.h"
#include "../../parserinvariants.h"
#include "../../records.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "../../utility.h"
#include "../uefi/uefi_file.h"
#include "../uefi/uefi_section.h"
#include "phoenix_volume.h"

namespace {

TEST_SUITE_BEGIN("phoenix_volume");

// A name in the place of a GUID, whose ninth byte is FFh
static std::string phoenixName(const std::string & name)
{
    std::string field = name;
    field.resize(15, '\0');
    field.insert(8, 1, '\xFF');
    return field;
}

static std::string phoenixFile(const std::string & name, const UINT8 type, const std::string & body,
                               const UINT8 attributes = 0)
{
    std::string header(8, '\0');
    header[0] = '\xF8';
    header[1] = (char)attributes;
    put(header, 4, 0x18 + body.size(), 3);
    header[7] = (char)type;
    header += name;
    UINT8 headerSum = 0xF8; // Doesn't count
    for (size_t i = 0; i < header.size(); i++)
        headerSum = (UINT8)(headerSum - (UINT8)header[i]);
    UINT8 dataSum = 0;
    for (size_t i = 0; i < body.size(); i++)
        dataSum = (UINT8)(dataSum - (UINT8)body[i]);
    header[2] = (char)headerSum;
    header[3] = type == EFI_FV_FILETYPE_PAD ? '\0' : (char)dataSum;
    return header + body;
}

// What a range of the flash holds, by the GUID it has in the directory of older Phoenix firmware
static const char phoenixFilesGuid[] = "BA1FD9FE7BD3EA4E87292EF29FB37A78";

static const char phoenixDataGuid[] = "630FAEF68C5F1643A2EA76B9AF762756";

static const char phoenixBlocksGuid[] = "FDE821FD2525954ABB9047EC5763FF9E";

static const char phoenixDefaultsGuid[] = "D01023C054D73945B0CF9F9F2618D4A9";

static const char phoenixVariablesGuid[] = "112BF272ABCEE242958A0DA1622D94E3";

static std::string phoenixRange(const char* guid, const UINT32 address, const UINT32 size)
{
    std::string entry = bytesOfHex(guid);
    entry.resize(24, '\0');
    put(entry, 16, address, 4);
    put(entry, 20, size, 4);
    return entry;
}

// Sections that unpack from EFI 1.1 compression: a UI section with the name "Packed" and a raw section
static const char packedPhoenixSections[] =
    "3C0000005200000000345255B645635D7BE12127E627A7A77C66621A686D15A170EB7007"
    "F620007F069C0C82E5127CDC35EDFAA5E5AB6135D38BD4AF2A336E71B2FFD000";

// The last 128 KB of a flash with older Phoenix firmware: data with an option ROM, then a range with files, which
// follow each other without alignment, as their sections do
static std::string phoenixFlash(const std::string & ranges)
{
    std::string directory("\x01\0\x08\0\0\0\0\0", 8);
    put(directory, 4, 8 + ranges.size(), 4);
    const std::string code = phoenixName("0000000021");
    std::string files = phoenixFile(phoenixName("volumedir.bin2"), EFI_FV_FILETYPE_RAW, directory + ranges, 0x42);
    files += phoenixFile(std::string(16, '\x21'), EFI_FV_FILETYPE_PEIM,
                         ffsSection(EFI_SECTION_USER_INTERFACE, std::string("P\0e\0i\0m\0\0\0", 10))
                             + ffsSection(0xD1, "ab")
                             + ffsSection(0xC4, code + std::string("\x10\x03\xFF\xFF\x03\0", 6)));
    files += std::string(5, '\xFF');
    files += phoenixFile(std::string(16, '\x22'), EFI_FV_FILETYPE_DRIVER,
                         ffsSection(0xC6, "abcd")
                             + ffsSection(EFI_SECTION_COMPRESSION, bytesOfHex(packedPhoenixSections)));
    files += phoenixFile(
        std::string(16, '\x23'), EFI_FV_FILETYPE_FREEFORM,
        ffsSection(EFI_SECTION_COMPRESSION, bytesOfHex(packedPhoenixSections) + std::string(0x21, '\0'))
            + std::string(pe32Section(0x10000, 0, 0)).replace(3, 1, "\x1A"));
    files += phoenixFile(code, 0xC3, std::string(0x101, '\x90'), 0x40);
    files += std::string(0x100, '\xFF');
    files += phoenixFile(std::string(16, '\xFF'), EFI_FV_FILETYPE_PAD,
                         std::string(0x10000 - 0x18 - files.size(), '\xFF'));
    std::string flash(0x10000, '\xFF');
    flash.replace(0x2000, 0x400, optionRom(3));
    return flash + files;
}

static const std::string phoenixRanges =
    phoenixRange(phoenixDataGuid, 0xFFFE0000, 0x10000) + phoenixRange(phoenixFilesGuid, 0xFFFF0000, 0x10000);

// A variable of older Phoenix firmware: its name, attributes and data, of the first vendor GUID in the store
static std::string phoenixVariable(const std::string & name, const UINT32 attributes, const std::string & data)
{
    std::string variable(10, '\0');
    for (size_t i = 0; i <= name.size(); i++) {
        variable += i < name.size() ? name[i] : '\0';
        variable += '\0';
    }
    variable[2] = 1;
    variable[3] = (char)variable.size();
    variable[4] = 1;
    put(variable, 5, attributes, 4);
    variable += data;
    put(variable, 0, variable.size(), 2);
    putChecksum8(variable, 9);
    return variable;
}

TEST_CASE("Files of older Phoenix firmware are found by the directory of the flash")
{
    const std::string behind[] = { "", std::string(0x252, '\x11') };
    for (int i = 0; i < 2; i++) {
        CAPTURE(i);
        const UByteArray image = toBytes(phoenixFlash(phoenixRanges) + behind[i]);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        CHECK(countItems(model, Types::OptionRom) == 1);
        REQUIRE(countItems(model, Types::Volume) == 1);
        const UModelIndex volume = firstItem(model, Types::Volume);
        CHECK(model.subtype(volume) == Subtypes::PhoenixVolume);
        CHECK(str(model.name(volume)) == "FED91FBA-D37B-4EEA-8729-2EF29FB37A78");
        CHECK(str(model.info(volume)).find("Address: FFFF0000h") != std::string::npos);
        CHECK(model.base(volume) == 0x10000);
        CHECK(model.fullSize(volume) == 0x10000);

        struct Expected {
            UINT8 type;
            const char* name;
            const char* text;
            UINT32 offset;
            UINT32 size;
        };
        const UINT32 pe32 = (UINT32)pe32Section(0x10000, 0, 0).size();
        const Expected expected[] = {
            { EFI_FV_FILETYPE_RAW, "volumedir.bin2", "", 0, 0x50 },
            { EFI_FV_FILETYPE_PEIM, "21212121-2121-2121-2121-212121212121", "Peim", 0x50, 0x46 },
            { EFI_FV_FILETYPE_DRIVER, "22222222-2222-2222-2222-222222222222", "Packed", 0x9B, 0x68 },
            { EFI_FV_FILETYPE_FREEFORM, "23232323-2323-2323-2323-232323232323", "Packed", 0x103, pe32 + 0x81 },
            { 0xC3, "0000000021", "", pe32 + 0x184, 0x119 },
            { EFI_FV_FILETYPE_PAD, "Padding file", "", pe32 + 0x39D, 0xFC63 - pe32 },
        };
        std::vector<UModelIndex> files;
        for (int row = 0; row < model.rowCount(volume); row++)
            if (model.type(model.index(row, 0, volume)) == Types::File)
                files.push_back(model.index(row, 0, volume));
        REQUIRE(files.size() == 6);
        for (size_t j = 0; j < 6; j++) {
            CAPTURE(j);
            CHECK(model.subtype(files[j]) == expected[j].type);
            CHECK(str(model.name(files[j])) == expected[j].name);
            CHECK(str(model.text(files[j])) == expected[j].text);
            CHECK(model.offset(files[j]) == expected[j].offset);
            CHECK(model.fullSize(files[j]) == expected[j].size);
            CHECK(str(model.info(files[j])).find(", invalid") == std::string::npos);
        }
        FILE_RECORD fileRecord;
        REQUIRE(model.record(files[1], fileRecord));
        CHECK(str(guidToUString(fileRecord.guid, false)) == expected[1].name);

        // A code reference names the file its code is in, and no section has to start at a multiple of 4
        REQUIRE(model.rowCount(files[1]) == 3);
        const UModelIndex reference = model.index(2, 0, files[1]);
        CHECK(model.offset(reference) == 0x2C);
        CHECK(str(model.name(reference)) == "Phoenix code reference section");
        CHECK(str(model.info(reference)).find("Code file: 0000000021\nCode address: FFFF0310h\n")
              != std::string::npos);

        // The size of the unpacked data is in the stream, and no other fields are in front of that
        REQUIRE(model.rowCount(files[2]) == 2);
        const UModelIndex packed = model.index(1, 0, files[2]);
        CHECK(model.headerSize(packed) == 4);
        CHECK(str(model.info(packed)).find("Compression algorithm: EFI 1.1") != std::string::npos);
        CHECK(str(model.info(packed)).find("Decompressed size: 52h (82)") != std::string::npos);
        REQUIRE(model.rowCount(packed) == 2);
        CHECK(model.subtype(model.index(1, 0, packed)) == EFI_SECTION_RAW);

        // A section can be larger than its stream, and one more type holds images
        REQUIRE(model.rowCount(files[3]) == 2);
        const UModelIndex roomy = model.index(0, 0, files[3]);
        CHECK(model.bodySize(roomy) == 0x44);
        CHECK(model.tailSize(roomy) == 0x21);
        CHECK(model.rowCount(roomy) == 2);
        CHECK(str(model.name(model.index(1, 0, files[3]))) == "Phoenix PE32 image section");
        CHECK(str(model.info(model.index(1, 0, files[3]))).find("Image base: 10000h") != std::string::npos);

        // Names of modules are kept by the GUID of their file, which isn't where an FFS file has it
        const GuidDatabase names = guidDatabaseFromTreeRecursive(&model, model.index(0, 0));
        EFI_GUID guid;
        memset(&guid, 0x23, sizeof(guid));
        REQUIRE(names.count(guid) == 1);
        CHECK(str(names.find(guid)->second) == "Packed");
        CHECK(messageCount(parser, "") == 0);
    }
}

TEST_CASE("A wrong checksum of the data of an older Phoenix file is an error, unless it is a padding file")
{
    // Behind the headers of the second file and of the padding file at the end of the volume
    const size_t places[] = { 0x10050 + 0x20, 0x20000 - 8 };
    for (size_t i = 0; i < 2; i++) {
        CAPTURE(i);
        std::string flash = phoenixFlash(phoenixRanges);
        flash[places[i]] ^= 1;
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(flash)) == U_SUCCESS);
        const UModelIndex volume = firstItem(model, Types::Volume);
        size_t invalid = 0;
        for (int row = 0; row < model.rowCount(volume); row++) {
            const UModelIndex file = model.index(row, 0, volume);
            if (model.type(file) != Types::File)
                continue;
            const bool isInvalid = str(model.info(file)).find("\nData checksum: ") != std::string::npos
                && str(model.info(file)).find("h, invalid, should be ") != std::string::npos;
            CHECK(countMessages(parser, "Data checksum of the Phoenix file is invalid", file)
                  == (size_t)isInvalid);
            invalid += (size_t)isInvalid;
        }
        CHECK(invalid == (size_t)(i == 0));
        if (i == 0)
            CHECK(messageLevel(parser, "Data checksum of the Phoenix file is invalid") == MessageLevels::Error);
    }
}

TEST_CASE("The directory, variables and blocks of older Phoenix firmware are tables")
{
    std::string blocks("NAPI\x17\0\0ESCD\x17\0\x0E\0PCID\x25\0\x03\0", 0x17);
    putChecksum8(blocks, 6);
    blocks += "block of ESCD.abc";
    blocks.resize(0x1000, '\0');
    putChecksum8(blocks, 0xFFF);
    std::string store = std::string("\x12\0", 2) + std::string(16, '\x31') + std::string("\x02\0", 2);
    store += phoenixVariable("Lang", 7, "eng") + phoenixVariable("Timeout", 3, std::string("\x05\0", 2));
    const size_t variablesEnd = store.size();
    store.resize(0x1000, '\0');
    putChecksum8(store, variablesEnd);

    std::string flash = phoenixFlash(phoenixRange(phoenixDataGuid, 0xFFFE0000, 0xD000)
                                     + phoenixRange(phoenixBlocksGuid, 0xFFFED000, 0x1000)
                                     + phoenixRange(phoenixDefaultsGuid, 0xFFFEE000, 0x1000)
                                     + phoenixRange(phoenixVariablesGuid, 0xFFFEF000, 0x1000)
                                     + phoenixRange(phoenixFilesGuid, 0xFFFF0000, 0x10000));
    flash.replace(0xD000, 0x1000, blocks);
    flash.replace(0xE000, 0x1000, store);
    for (int damaged = 0; damaged < 2; damaged++) {
        CAPTURE(damaged);
        if (damaged) {
            flash[0xE000 + variablesEnd - 1] = '\x11'; // The last byte of the last variable
            flash[0xD800] = '\x11';                    // Behind the last block
        }
        const UByteArray image = toBytes(flash);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());

        // The range of variables that is still blank stays blank
        CHECK(countItems(model, Types::PhoenixVariableStore) == 1);
        std::vector<UModelIndex> tables;
        const std::vector<UModelIndex> items = childrenOf(model, model.index(0, 0));
        for (size_t i = 0; i < items.size(); i++)
            if (model.type(items[i]) == Types::PhoenixBlockDirectory
                || model.type(items[i]) == Types::PhoenixVariableStore)
                tables.push_back(items[i]);
        tables.push_back(firstItem(model, Types::PhoenixFlashDirectory));
        REQUIRE(tables.size() == 3);
        CHECK(str(model.name(tables[0])) == "Phoenix block directory");
        CHECK(model.base(tables[0]) == 0xD000);
        CHECK(model.headerSize(tables[0]) == 0x17);
        CHECK(model.fullSize(tables[0]) == 0x1000);
        // Its blocks are only named, and its last byte is the checksum of the whole range
        CHECK(model.rowCount(tables[0]) == 0);
        const std::string blocksInfo = str(model.info(tables[0]));
        CHECK(blocksInfo.find("Blocks: ESCD, PCID\nDirectory checksum: ") != std::string::npos);
        CHECK(blocksInfo.find("h, valid\nChecksum: ") != std::string::npos);
        CHECK((blocksInfo.find("h, invalid, should be ") != std::string::npos) == (damaged == 1));

        CHECK(str(model.name(tables[1])) == "Phoenix variable store");
        CHECK(model.base(tables[1]) == 0xE000);
        CHECK(model.headerSize(tables[1]) == 0x14);
        CHECK(model.fullSize(tables[1]) == 0x1000);
        CHECK(str(model.info(tables[1])).find("Address: FFFEE000h\nVendor GUIDs: 1\nVariables: 2\nChecksum: ")
              != std::string::npos);
        const char* checksumText = damaged ? "Checksum: invalid" : "Checksum: valid";
        CHECK(str(model.info(tables[1])).find(checksumText) != std::string::npos);
        REQUIRE(model.rowCount(tables[1]) == 3);
        const UModelIndex lang = model.index(0, 0, tables[1]);
        CHECK(str(model.name(lang)) == "Lang");
        CHECK(model.body(lang) == toBytes("eng"));
        CHECK(str(model.info(lang))
                  .find("Vendor GUID: 31313131-3131-3131-3131-313131313131\n"
                        "Attributes: 00000007h (")
              != std::string::npos);
        CHECK(str(model.info(lang)).find("h, valid") != std::string::npos);
        const UModelIndex timeout = model.index(1, 0, tables[1]);
        CHECK(str(model.name(timeout)) == "Timeout");
        CHECK(model.bodySize(timeout) == 2);
        CHECK((str(model.info(timeout)).find(", invalid, should be ") != std::string::npos) == (damaged == 1));
        const struct {
            const char* text;
            UModelIndex index;
        } expected[] = {
            { "Checksum of the range with Phoenix blocks is invalid", tables[0] },
            { "Phoenix variable store checksum is invalid", tables[1] },
            { "Phoenix variable checksum is invalid", timeout },
        };
        const size_t wrong = damaged ? 3 : 0;
        CHECK(messageCount(parser, "") == wrong);
        for (size_t i = 0; i < wrong; i++) {
            CAPTURE(i);
            CHECK(countMessages(parser, expected[i].text, expected[i].index) == 1);
            CHECK(messageLevel(parser, expected[i].text) == MessageLevels::Error);
        }

        CHECK(str(model.name(tables[2])) == "Phoenix flash directory");
        CHECK(model.base(tables[2]) == 0x10018);
        CHECK(model.headerSize(tables[2]) == 8);
        REQUIRE(model.rowCount(tables[2]) == 5);
        const UModelIndex range = model.index(4, 0, tables[2]);
        CHECK(str(model.name(range)) == "FED91FBA-D37B-4EEA-8729-2EF29FB37A78");
        CHECK(str(model.info(range)).find("Address: FFFF0000h\nSize: 10000h (65536)") != std::string::npos);
    }

    // The directory has a checksum of its own
    std::string changed = flash;
    changed[0xD006] ^= 1;
    TreeModel changedModel;
    FfsParser changedParser(&changedModel);
    REQUIRE(changedParser.parse(toBytes(changed)) == U_SUCCESS);
    CHECK(countMessages(changedParser, "Phoenix block directory checksum is invalid",
                        firstItem(changedModel, Types::PhoenixBlockDirectory))
          == 1);

    // A store whose variables don't fit, or a directory whose blocks don't, is data
    flash = flash.replace(0xE014, 1, "\xFF").replace(0xD00D, 1, "\xFF");
    putChecksum8(flash, 0xD006);
    const UByteArray image = toBytes(flash);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(image).empty());
    CHECK(countItems(model, Types::PhoenixFlashDirectory) == 1);
    CHECK(countItems(model, Types::PhoenixVariableStore) == 0);
    CHECK(countItems(model, Types::PhoenixBlockDirectory) == 0);
}

TEST_CASE("A directory of older Phoenix firmware that doesn't match the flash is data")
{
    const std::string flash = phoenixFlash(phoenixRanges);
    const std::string shortRanges =
        phoenixRange(phoenixDataGuid, 0xFFFE0000, 0x10000) + phoenixRange(phoenixFilesGuid, 0xFFFF0000, 0xF000);
    const std::string gapRanges =
        phoenixRange(phoenixDataGuid, 0xFFFE0000, 0xF000) + phoenixRange(phoenixFilesGuid, 0xFFFF0000, 0x10000);
    const std::string images[] = {
        std::string(flash).replace(0x10002, 1, "\x55"), // The checksum of the directory's header
        std::string(flash).replace(0x10003, 1, "\x55"), // The checksum of its data
        std::string(flash).replace(0x10054, 1, "\x55"), // The size of the next file
        std::string(flash).replace(0x103F0, 1, "\x55"), // Data between the files
        phoenixFlash(shortRanges),
        phoenixFlash(gapRanges),
        std::string(0x1000, '\xFF') + flash, // The flash doesn't end at a multiple of 64 KB
        flash.substr(0, 0x11000)             // Nor is it cut
    };
    for (size_t i = 0; i < sizeof(images) / sizeof(images[0]); i++) {
        CAPTURE(i);
        const UByteArray image = toBytes(images[i]);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        CHECK(countItems(model, Types::Volume) == 0);
        CHECK(countItems(model, Types::OptionRom) == 1);
    }
}

TEST_CASE("Unexpected alignment bytes behind a code reference are the last line of its info")
{
    std::string reference(sizeof(PHOENIX_CODE_REFERENCE_SECTION), '\x21'); // 2 bytes short of a multiple of 4
    const std::string sections = ffsSection(PHOENIX_SECTION_CODE_REFERENCE, reference)
        + "\x55\xAA"
        + ffsSection(EFI_SECTION_RAW, std::string(0x20, '\x42'));
    const UByteArray image =
        toBytes(ffsVolume(std::vector<std::string>(1, ffsFile(0x21, EFI_FV_FILETYPE_PEIM, sections)), 0x1000));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex section = firstItem(model, Types::Section);
    REQUIRE(model.subtype(section) == PHOENIX_SECTION_CODE_REFERENCE);
    CHECK(str(model.info(section)).find("\nUnknown: 2121h\nAlignment bytes: 55 AA") != std::string::npos);
}

// What a list means in an image, with one file for its line
static ResolvedList resolvedList(const Parsed & image, const std::string & text, const std::string & file)
{
    ChangeList list;
    std::vector<ListRemark> problems;
    std::vector<ListRemark> notes;
    REQUIRE(readChangeList(toBytes(text), list, problems, notes));
    REQUIRE(list.lines.size() == 1);
    return resolveChangeList(image.image(), list, std::vector<UByteArray>(1, toBytes(file)));
}

TEST_CASE("A list finds a file of older Phoenix firmware by its GUID, and changes its packed data")
{
    const Parsed before(phoenixFlash(phoenixRanges));
    const std::string name = "23232323-2323-2323-2323-232323232323 19";
    // The new data is larger than the room for the stream, but packs well
    const std::string content(0x400, 'n');
    const ResolvedList list = resolvedList(before, "replace " + name + " body new.bin", content);
    CHECK(list.problems.empty());
    REQUIRE(list.changes.size() == 1);
    CHECK(textOf(writeChangeList(changeListOf(before.image(), list.changes)))
          == "replace " + name + " body new.bin\n");

    const BuildOutcome outcome = tryChanges(before.image(), list.changes);
    CHECK(outcome.refusals.empty());
    REQUIRE(outcome.image.size() == before.bytes.size());
    const Parsed after(textOf(outcome.image));
    const std::vector<ImageChange> again = resolvedList(after, "replace " + name + " body new.bin", "x").changes;
    REQUIRE(again.size() == 1);
    CHECK((after.model.body(again[0].index) == toBytes(content)));
}

static UINT8 sumOf(const UByteArray & data)
{
    return calculateSum8(reinterpret_cast<const UINT8*>(data.constData()), (UINT32)data.size());
}

// How many files have a wrong checksum: the header without its state and the one of the data adds up to 0, and so
// does the data with its own
static size_t countWrongFiles(const TreeModel & model)
{
    size_t count = 0;
    const UModelIndex volume = firstItem(model, Types::Volume);
    for (int i = 0; i < model.rowCount(volume); i++) {
        const UModelIndex file = model.index(i, 0, volume);
        const UByteArray header = model.header(file);
        if (model.type(file) != Types::File || model.subtype(file) == EFI_FV_FILETYPE_PAD)
            continue;
        const UINT8 dataChecksum = (UINT8)header.at(3);
        const UINT8 headerSum = (UINT8)(sumOf(header) - (UINT8)header.at(0) - dataChecksum);
        const UINT8 dataSum = (UINT8)(sumOf(model.body(file)) + dataChecksum);
        if (headerSum != 0 || dataSum != 0)
            count++;
    }
    return count;
}

TEST_CASE("A change in a file of older Phoenix firmware corrects the checksums of the file")
{
    const Parsed before(phoenixFlash(phoenixRanges));
    REQUIRE(countWrongFiles(before.model) == 0);
    const struct {
        std::string list;
        std::string data;
    } cases[] = {
        { "replace 21212121-2121-2121-2121-212121212121 15 body a", std::string("N\0e\0w\0!\0\0\0", 10) },
        { "replace 22222222-2222-2222-2222-222222222222 19 body a", std::string(0x40, 'n') },
        { "replace 23232323-2323-2323-2323-232323232323 19 body a", std::string(0x400, 'n') },
        { "replace 21212121-2121-2121-2121-212121212121 a",
          phoenixFile(
              std::string(16, '\x2A'), EFI_FV_FILETYPE_PEIM,
              ffsSection(EFI_SECTION_USER_INTERFACE, std::string("O\0t\0h\0r\0\0\0", 10))
                  + ffsSection(0xD1, "cd")
                  + ffsSection(0xC4, phoenixName("0000000021") + std::string("\x10\x03\xFF\xFF\x03\0", 6))) },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(cases[i].list);
        const ResolvedList list = resolvedList(before, cases[i].list, cases[i].data);
        REQUIRE(list.changes.size() == 1);
        const BuildOutcome outcome = tryChanges(before.image(), list.changes);
        CHECK(outcome.refusals.empty());
        REQUIRE(outcome.image.size() == before.bytes.size());
        CHECK((outcome.image != before.bytes));
        CHECK(countWrongFiles(Parsed(textOf(outcome.image)).model) == 0);
    }
}

TEST_CASE("A file of older Phoenix firmware keeps its size, with a word on what to do")
{
    const Parsed before(phoenixFlash(phoenixRanges));
    const char* const line = "replace 21212121-2121-2121-2121-212121212121 15 body a";
    const std::string data[] = { std::string("N\0\0\0", 4), std::string(0x20, '\0') };
    for (size_t i = 0; i < sizeof(data) / sizeof(data[0]); i++) {
        CAPTURE(data[i].size());
        const ResolvedList list = resolvedList(before, line, data[i]);
        REQUIRE(list.changes.size() == 1);
        const BuildOutcome outcome = tryChanges(before.image(), list.changes);
        REQUIRE(outcome.refusals.size() == 1);
        const BuildRefusal & refusal = outcome.refusals[0];
        CHECK(refusal.error == ReplaceErrors::OtherSize);
        CHECK(str(refusal.tried.text) == "Peim can't have another size");
        CHECK(str(refusal.inTheWay.text) == "FED91FBA-D37B-4EEA-8729-2EF29FB37A78 can't move what follows it");
        CHECK(str(refusal.waysOut) == "Use new data of the size of the old, so that the file keeps its 46h bytes");
    }
}

TEST_CASE("New files and sections of older Phoenix firmware have to be whole")
{
    const Parsed before(phoenixFlash(phoenixRanges));
    const std::string file = "replace 21212121-2121-2121-2121-212121212121 ";
    const struct {
        std::string list;
        std::string data;
        const char* problem;
    } cases[] = {
        { file + "a", ffsFile('A', EFI_FV_FILETYPE_PEIM, "abcd"), "The new data isn't a whole file" },
        { file + "a", std::string(0x46, 'n'), "The new data isn't a whole file" },
        { file + "a", "n", "The new data isn't a whole file" },
        { file + "15 a", std::string(14, 'n'), "The new data isn't a whole section" },
        { file + "file body a", std::string(0x2E, 'n'), "Peim holds sections, and the new data isn't any" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(cases[i].list);
        const ResolvedList list = resolvedList(before, cases[i].list, cases[i].data);
        REQUIRE(list.problems.size() == 1);
        CHECK(str(list.problems[0].text).find(cases[i].problem) == 0);
    }
    const UModelIndex peim = before.model.index(1, 0, firstItem(before.model, Types::Volume));
    CHECK(resolvedList(before, file + "file body a", textOf(before.model.body(peim))).problems.empty());
}

TEST_CASE("Files of older Phoenix firmware can't be inserted or removed, with a word on why")
{
    const Parsed image(phoenixFlash(phoenixRanges));
    const UModelIndex volume = firstItem(image.model, Types::Volume);
    const UModelIndex file = image.model.index(1, 0, volume);
    const struct {
        UINT8 kind;
        UModelIndex index;
        std::string start;
    } cases[] = {
        { ChangeKinds::Remove, file, "Peim can't be removed" },
        { ChangeKinds::InsertBehind, file, "Nothing can be inserted at Peim" },
        { ChangeKinds::InsertInto, volume, "Nothing can be inserted at FED91FBA-D37B-4EEA-8729-2EF29FB37A78" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        ImageChange change = { };
        change.kind = cases[i].kind;
        change.index = cases[i].index;
        if (change.kind != ChangeKinds::Remove)
            change.bytes = image.model.full(file);
        UString problem;
        CHECK(BuildSession(&image.model).add(change, problem) == 0);
        CHECK(str(problem) == cases[i].start + ", as the files of older Phoenix firmware can only be replaced");
    }
}

TEST_CASE("Files of older Phoenix firmware with one GUID are copies")
{
    const std::string flash = phoenixFlash(phoenixRanges);
    const std::string file = phoenixFile(std::string(16, '\x24'), EFI_FV_FILETYPE_FREEFORM, "data");
    const std::string other = phoenixFile(std::string(16, '\x24'), EFI_FV_FILETYPE_FREEFORM, "more data");
    std::string changed = flash;
    const std::string files = file + other + file;
    const size_t blank = flash.find(std::string(0x100, '\xFF'), 0x10000);
    changed.replace(blank + 0x10, files.size(), files);
    const Parsed image(changed);
    std::vector<UModelIndex> found;
    const UModelIndex volume = firstItem(image.model, Types::Volume);
    for (int row = 0; row < image.model.rowCount(volume); row++) {
        const UModelIndex index = image.model.index(row, 0, volume);
        if (str(image.model.name(index)).find("24242424-") == 0)
            found.push_back(index);
    }
    REQUIRE(found.size() == 3);
    const ItemCopies copies = copiesOf(image.model, found[0]);
    CHECK(copies.same == std::vector<UModelIndex>(1, found[2]));
    CHECK(copies.others == std::vector<UModelIndex>(1, found[1]));
}

TEST_SUITE_END();

}
