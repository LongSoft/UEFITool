/* intel_microcode_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the parser of Intel's microcode updates.
 */

#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffsparser.h"
#include "../../messages.h"
#include "../../parserinvariants.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "../../utility.h"
#include "intel_microcode.h"

namespace {

TEST_SUITE_BEGIN("intel_microcode");

// A microcode update as above, then FFh up to 1000h and an empty volume
static UByteArray microcodeImage(const UINT32 dataSize, const UINT32 totalSize)
{
    const std::string update = microcodeUpdate(dataSize, totalSize);
    return toBytes(update + std::string(0x1000 - update.size(), '\xFF') + ffsVolume(std::vector<std::string>()));
}

TEST_CASE("An Intel microcode update's total size is a multiple of 400h")
{
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(microcodeImage(0x3D0, 0x400)) == U_SUCCESS);
    CHECK(countItems(model, Types::IntelMicrocode) == 1);

    // A block that looks like an update of 40h bytes is none
    TreeModel smallModel;
    FfsParser smallParser(&smallModel);
    REQUIRE(smallParser.parse(microcodeImage(0x10, 0x40)) == U_SUCCESS);
    CHECK(countItems(smallModel, Types::IntelMicrocode) == 0);
}

// The DWORD that makes the bytes add up to 0 with the one already there
static UINT32 checksumOver(const std::string & bytes, const size_t offset, const size_t size)
{
    UINT32 sum = 0;
    for (size_t i = offset; i < offset + size; i += 4) {
        for (size_t byte = 0; byte < 4; byte++)
            sum += (UINT32)(UINT8)bytes[i + byte] << (8 * byte);
    }
    return 0 - sum;
}

// An update whose table behind the data has the given number of processors, with the checksums of the update, the
// table and all processors made right
static std::string updateWithProcessors(const UINT32 count)
{
    const UINT32 headerSize = 0x30;
    const UINT32 totalSize = 0x800;
    const UINT32 tableSize = 20 + count * 12;
    const UINT32 table = totalSize - tableSize;
    std::string update = microcodeUpdate(table - headerSize, totalSize);
    put(update, 16, 0, 4);
    put(update, table, count, 4);
    const UINT32 dataChecksum = checksumOver(update, headerSize, table - headerSize);
    for (UINT32 i = 0; i < count; i++) {
        std::string header = update.substr(0, headerSize);
        put(header, 12, 0x000A0671 + i, 4);
        put(header, 24, 2, 4);
        const size_t entry = table + 20 + i * 12;
        put(update, entry, 0x000A0671 + i, 4);
        put(update, entry + 4, 2, 4);
        put(update, entry + 8, dataChecksum + checksumOver(header, 0, headerSize), 4);
    }
    put(update, table + 4, checksumOver(update, table, tableSize), 4);
    put(update, 16, checksumOver(update, 0, totalSize), 4);
    return update;
}

// The item of the update at the start of an image, and what its info says behind the sizes
static std::string updateInfo(TreeModel & model, FfsParser & parser, const std::string & update)
{
    const UByteArray image = toBytes(update + ffsVolume(std::vector<std::string>(), 0x1000));
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(image).empty());
    const UModelIndex item = firstItem(model, Types::IntelMicrocode);
    REQUIRE(item.isValid());
    CHECK(model.base(item) == 0);
    CHECK((model.body(item) == toBytes(update)));
    const std::string info = str(model.info(item));
    return info.substr(info.find("Date: "));
}

// An update of the form that leaves both sizes at 0, with its checksum made right
static std::string updateWithoutSizes()
{
    std::string update = microcodeUpdate(2000, 0x800);
    put(update, 16, 0, 4);
    put(update, 28, 0, 4);
    put(update, 32, 0, 4);
    put(update, 16, checksumOver(update, 0, 0x800), 4);
    return update;
}

static const char plainFields[] = "Date: 15.06.2020\nCPU signature: 000906A3h\nRevision: 00000000h\n"
                                  "Minimal update revision: 00000000h\nCPU platform ID: 00000000h\n";

TEST_CASE("The info of an Intel microcode update has the fields of its header")
{
    const std::string update = microcodeUpdate(0x3D0, 0x400);
    TreeModel model;
    FfsParser parser(&model);
    const UINT32 checksum = readUnaligned(reinterpret_cast<const UINT32*>(&update[16]));
    CHECK(updateInfo(model, parser, update) == plainFields + str(usprintf("Checksum: %08Xh, valid", checksum)));
    CHECK(messageCount(parser, "icrocode") == 0);

    std::string changed = update;
    changed[0x100] ^= 1;
    const UINT32 changedChecksum = checksum + checksumOver(changed, 0, 0x400);
    TreeModel changedModel;
    FfsParser changedParser(&changedModel);
    CHECK(updateInfo(changedModel, changedParser, changed)
          == plainFields + str(usprintf("Checksum: %08Xh, invalid, should be %08Xh", checksum, changedChecksum)));
    CHECK(messagePosition(changedParser, MicrocodeMessages::ChecksumInvalid) >= 0);
}

TEST_CASE("The table behind the data of an Intel microcode update names more processors")
{
    TreeModel model;
    FfsParser parser(&model);
    std::string update = updateWithProcessors(2);
    const std::string info = updateInfo(model, parser, update);
    CHECK(info.find("\nExtended header entries: 2\nExtended header checksum: ") != std::string::npos);
    CHECK(info.find("\nCPU signature #1: 000A0671h\nCPU platform ID #1: 00000002h\nChecksum #1: ")
          != std::string::npos);
    CHECK(info.find("\nCPU signature #2: 000A0672h\nCPU platform ID #2: 00000002h\nChecksum #2: ")
          != std::string::npos);
    CHECK(info.find("invalid") == std::string::npos);
    CHECK(messageCount(parser, "icrocode") == 0);
    const std::string text = "Invalid checksum in the extended header of the microcode";
    CHECK(messageCount(parser, "Extended header") == 0);

    // A wrong checksum of a processor is shown behind it
    put(update, 0x800 - 4, 0x12345678, 4);
    TreeModel wrongModel;
    FfsParser wrongParser(&wrongModel);
    CHECK(updateInfo(wrongModel, wrongParser, update).find("\nChecksum #2: 12345678h, invalid, should be ")
          != std::string::npos);
    CHECK(messageCount(wrongParser, text) == 1);
    CHECK(messageLevel(wrongParser, text) == MessageLevels::Error);

    // So is the one of the table alone, whose reserved bytes no other checksum covers
    std::string wrongTable = updateWithProcessors(2);
    const size_t tableChecksum = 0x800 - 2 * 12 - 20 + 4;
    wrongTable[tableChecksum] ^= 1;
    TreeModel tableModel;
    FfsParser tableParser(&tableModel);
    const std::string tableInfo = updateInfo(tableModel, tableParser, wrongTable);
    const UINT32 stored = littleEndianValue<UINT32>(reinterpret_cast<const uint8_t*>(&wrongTable[tableChecksum]));
    CHECK(tableInfo.find(str(usprintf("\nExtended header checksum: %08Xh\n  invalid\n", stored)))
          != std::string::npos);
    CHECK(tableInfo.find("\nChecksum #1: ") != std::string::npos);
    CHECK(messageCount(tableParser, text) == 1);
}

TEST_CASE("The info of an Intel microcode update lists 16 more processors and counts the rest")
{
    std::string update = updateWithProcessors(19);
    put(update, 0x800 - 4, 0x12345678, 4);
    // The checksum of the table and the one of the update are right
    const size_t tableSize = 20 + 19 * 12;
    const size_t table = 0x800 - tableSize;
    put(update, table + 4, 0, 4);
    put(update, table + 4, checksumOver(update, table, tableSize), 4);
    put(update, 16, 0, 4);
    put(update, 16, checksumOver(update, 0, 0x800), 4);
    TreeModel model;
    FfsParser parser(&model);
    const std::string info = updateInfo(model, parser, update);
    CHECK(info.find("\nCPU signature #16: ") != std::string::npos);
    CHECK(info.find("#17") == std::string::npos);
    CHECK(info.find("\nEntries not listed: 3\n  Invalid checksums: 1") != std::string::npos);
    CHECK(info.find("h, invalid") == std::string::npos);
    CHECK(messagePosition(parser, MicrocodeMessages::ProcessorChecksumInvalid) >= 0);
}

TEST_CASE("Data behind an Intel microcode update that is no table of processors is a message")
{
    for (int i = 0; i < 4; i++) {
        CAPTURE(i);
        std::string update = updateWithProcessors(2);
        const size_t table = 0x800 - 20 - 2 * 12;
        if (i == 0) // No processors
            put(update, table, 0, 4);
        if (i == 1) // More than there are
            put(update, table, 3, 4);
        if (i == 2) // A count whose size passes 32 bits
            put(update, table, 0x15555557, 4);
        if (i == 3) // The reserved bytes aren't 0
            update[table + 19] = 1;
        TreeModel model;
        FfsParser parser(&model);
        CHECK(updateInfo(model, parser, update).find("Extended header") == std::string::npos);
        CHECK(
            messageCount(parser, "Extended header of size 2Ch (44) found, but it's damaged or has unknown format")
            == 1);
    }
}

TEST_CASE("An Intel microcode update whose sizes contradict each other stays a padding")
{
    // The data alone would be larger than the update with its header
    std::string update = microcodeUpdate(0x3D0, 0x400);
    put(update, 28, 0x3D4, 4);
    const UByteArray image = toBytes(update + ffsVolume(std::vector<std::string>(), 0x1000));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(countItems(model, Types::IntelMicrocode) == 0);
    CHECK(messagePosition(parser, RawAreaMessages::IntelMicrocodeFailed) >= 0);
    CHECK(model.fullSize(model.index(0, 0, model.index(0, 0))) == 0x400);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("An Intel microcode update without sizes has 2000 bytes of data")
{
    const std::string update = updateWithoutSizes();
    const std::string volume = ffsVolume(std::vector<std::string>(), 0x1000);
    // Two of them follow each other, as in real images
    const UByteArray image = toBytes(update + update + volume);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(image).empty());
    CHECK(countItems(model, Types::IntelMicrocode) == 2);
    CHECK(messageCount(parser, "icrocode") == 0);
    const UModelIndex item = firstItem(model, Types::IntelMicrocode);
    CHECK((model.body(item) == toBytes(update)));
    CHECK(str(model.info(item)).find(", valid") != std::string::npos);
}

TEST_CASE("Data that look like an Intel microcode update without sizes need its checksum")
{
    for (int i = 0; i < 2; i++) {
        CAPTURE(i);
        std::string update = updateWithoutSizes();
        if (i == 0)
            update[0x100] ^= 1;
        else
            update.resize(0x7F0); // Less data than such an update has
        const UByteArray image = toBytes(ffsVolume(std::vector<std::string>(), 0x1000) + update);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(countItems(model, Types::IntelMicrocode) == 0);
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_SUITE_END();

}
