/* uefi_file_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the parser of the files of firmware volumes.
 */

#include <cstddef>
#include <string>
#include <vector>

#include "../../../tests/unit/ami_packages.h"
#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffsparser.h"
#include "../../messages.h"
#include "../../parserinvariants.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "uefi_file.h"
#include "uefi_section.h"
#include "uefi_volume.h"
#include "../ami/ami_nvar.h"

namespace {

TEST_SUITE_BEGIN("uefi_file");

// A volume whose second file asks for data aligned to 16 bytes. The volume states its own alignment as a power
// of 2
static std::string volumeWithAlignedFile(const bool alignedInVolume, const UINT8 volumeAlignment = 4)
{
    // The header of the volume and of an empty file end at 60h, and the data of the next file is at 78h
    const UINT8 alignment16 = 1 << 3;
    std::string bodyInFront;
    if (alignedInVolume)
        bodyInFront.assign(8, '\x5A');
    std::vector<std::string> files;
    files.push_back(ffsFile(0x22, EFI_FV_FILETYPE_FREEFORM, bodyInFront));
    files.push_back(ffsFile(0x33, EFI_FV_FILETYPE_FREEFORM, std::string(0x20, '\x5A'), alignment16));
    std::string volume = ffsVolume(files, 0x1000);
    volume[offsetof(EFI_FIRMWARE_VOLUME_HEADER, Attributes) + 2] = (char)volumeAlignment;
    sumVolumeHeader(volume);
    return volume;
}

static std::string withWrongHeaderChecksum(std::string file)
{
    file[offsetof(EFI_FFS_FILE_HEADER, IntegrityCheck.Checksum.Header)] ^= 1;
    return file;
}

static std::string withDataChecksum(std::string file, const UINT8 checksum)
{
    file[offsetof(EFI_FFS_FILE_HEADER, IntegrityCheck.Checksum.File)] = (char)checksum;
    return file;
}

// The image in a UEFI capsule, whose header takes 8 bytes more than a multiple of 16
static std::string inCapsule(const std::string & image)
{
    const UINT32 headerSize = 0x38;
    std::string header = bytesOfHex("BD86663B760D3040B70EB5519E2FC5A0") + std::string(headerSize - 0x10, '\0');
    put(header, 0x10, headerSize, 4);
    put(header, 0x18, headerSize + image.size(), 4);
    return header + image;
}

TEST_CASE("The data of a file is aligned from the start of its volume, or by its place in the image")
{
    const struct {
        size_t bytesInFront;
        bool alignedInVolume;
        bool isAligned;
    } cases[] = {
        { 0, true, true }, { 0, false, false }, { 8, true, true }, { 8, false, true }, { 0x10, false, false },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const std::string volume = volumeWithAlignedFile(cases[i].alignedInVolume);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(std::string(cases[i].bytesInFront, '\x5A') + volume)) == U_SUCCESS);
        CHECK(countItems(model, Types::File) == 2);
        CHECK(hasMessage(parser, "Unaligned file") == !cases[i].isAligned);
    }
}

TEST_CASE("A volume aligned to less than one of its files is reported unless the data is aligned by its place")
{
    const struct {
        size_t bytesInFront;
        bool alignedInVolume;
        UINT8 volumeAlignment;
        bool isReported;
    } cases[] = {
        { 0, true, 3, false }, { 8, false, 3, false }, { 0x10, true, 3, false },
        { 8, true, 3, true },  { 0, false, 3, true },  { 8, true, 0, true },
        { 0, true, 4, false }, { 0, false, 4, false }, { 8, true, 5, false },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const std::string volume = volumeWithAlignedFile(cases[i].alignedInVolume, cases[i].volumeAlignment);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(std::string(cases[i].bytesInFront, '\x5A') + volume)) == U_SUCCESS);
        CHECK(countItems(model, Types::File) == 2);
        CHECK((messagePosition(parser, FileMessages::AlignmentAboveVolume) >= 0) == cases[i].isReported);
    }
}

TEST_CASE("The place of a file in the image doesn't count the header in front of the image")
{
    for (int i = 0; i < 2; i++) {
        CAPTURE(i);
        const bool isAligned = i == 0;
        std::string image = volumeWithAlignedFile(true, 3);
        if (!isAligned)
            image.insert(0, std::string(8, '\x5A'));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(inCapsule(image))) == U_SUCCESS);
        CHECK(countItems(model, Types::Capsule) == 1);
        CHECK(countItems(model, Types::File) == 2);
        CHECK((messagePosition(parser, FileMessages::AlignmentAboveVolume) >= 0) == !isAligned);
        CHECK(!hasMessage(parser, "Unaligned file"));
    }
}

TEST_CASE("A file isn't aligned when only the header in front of the image makes its offset a multiple")
{
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(inCapsule(volumeWithAlignedFile(false)))) == U_SUCCESS);
    CHECK(countItems(model, Types::Capsule) == 1);
    CHECK(hasMessage(parser, "Unaligned file"));
}

// The warnings about the alignment of a file in an update package with one part
static size_t alignmentWarnings(const UINT32 address, const std::string & data)
{
    const UByteArray file = toBytes(amiPackage({ { "FV_ACM", 1, address, { data } } }));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(file) == U_SUCCESS);
    REQUIRE(countItems(model, Types::AmiBiosGuardPackagePart) == 1);
    CHECK(countItems(model, Types::File) >= 2);
    return messageCount(parser, "Unaligned file");
}

TEST_CASE("A file in a part of an update package is aligned by the place that the part goes to")
{
    // The data of the file is at 78h in the volume
    const std::string volume = volumeWithAlignedFile(false);
    CHECK(alignmentWarnings(0x7FE008, volume) == 0);
    CHECK(alignmentWarnings(0x7FE000, volume) == 1);
    CHECK(alignmentWarnings(0x7FE000, std::string(8, '\xFF') + volume) == 0);
    // This part would go past 4 GB, so its place isn't known
    CHECK(alignmentWarnings(0xFFFFF808, std::string(8, '\xFF') + volume) == 1);

    // Where data goes that the firmware unpacks isn't known, wherever the part lies
    const std::string sections = ffsSection(EFI_SECTION_FIRMWARE_VOLUME_IMAGE, volume);
    const std::string packed = ffsFile(0x44, EFI_FV_FILETYPE_FIRMWARE_VOLUME_IMAGE, lzmaSectionOf(sections));
    const std::string outer = ffsVolume(std::vector<std::string>(1, packed), 0x1000);
    for (UINT32 i = 0; i < 0x10; i += 4) {
        CAPTURE(i);
        CHECK(alignmentWarnings(0x7FE000 + i, outer) == 1);
    }
}

TEST_CASE("The place of unpacked data says nothing about the alignment of a file in them")
{
    const std::string volumeSection =
        ffsSection(EFI_SECTION_FIRMWARE_VOLUME_IMAGE, volumeWithAlignedFile(false, 3));
    // At all places that a section can have in 16 bytes
    for (size_t size = 0; size < 0x10; size += 4) {
        CAPTURE(size);
        const std::string sections = ffsSection(EFI_SECTION_RAW, std::string(size, '\x5A')) + volumeSection;
        const std::string file = ffsFile(0x44, EFI_FV_FILETYPE_FIRMWARE_VOLUME_IMAGE, lzmaSectionOf(sections));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(ffsVolume(std::vector<std::string>(1, file), 0x1000))) == U_SUCCESS);
        CHECK(countItems(model, Types::File) == 3);
        CHECK(hasMessage(parser, "Unaligned file"));
        CHECK(messagePosition(parser, FileMessages::AlignmentAboveVolume) >= 0);
    }
}

TEST_CASE("The fixed data checksum of revision 1 in a volume of revision 2 is a warning, another one an error")
{
    const std::string body(0x20, 'x'); // Its checksum is 00h
    const struct {
        UINT8 revision;
        UINT8 attributes;
        UINT8 checksum;
        std::string body;
        bool isWarning;
        bool isError;
    } cases[] = {
        { 2, 0, 0xAA, body, false, false },
        { 2, 0, 0x5A, body, true, false },
        { 2, 0, 0x5B, body, false, true },
        { 2, 0, 0, body, false, true },
        { 2, FFS_ATTRIB_CHECKSUM, 0, body, false, false },
        { 2, FFS_ATTRIB_CHECKSUM, 0x5A, body, false, true },
        { 2, 0, 0x5A, std::string(), true, false },
        { 1, 0, 0x5A, body, false, false },
        { 1, 0, 0xAA, body, false, true },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const std::string file = ffsFile(0x22, EFI_FV_FILETYPE_RAW, cases[i].body, cases[i].attributes);
        std::string volume = ffsVolume({ withDataChecksum(file, cases[i].checksum) }, 0x1000);
        volume[offsetof(EFI_FIRMWARE_VOLUME_HEADER, Revision)] = (char)cases[i].revision;
        sumVolumeHeader(volume);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(volume)) == U_SUCCESS);
        const UModelIndex index = firstItem(model, Types::File);
        const size_t warnings = cases[i].isWarning ? 1 : 0;
        const size_t errors = cases[i].isError ? 1 : 0;
        const char* const older = "File has the fixed data checksum 5Ah of revision 1 volumes";
        CHECK(countMessages(parser, older, index) == warnings);
        CHECK(countMessages(parser, "Invalid file data checksum", index) == errors);
        if (cases[i].isWarning) {
            CHECK(messageLevel(parser, older) == MessageLevels::Warning);
            CHECK(hasMessage(parser, " volumes, should be AAh"));
        }
        // The info compares it with what the volume asks for, as the image builder does
        const std::string wrong = "\nData checksum: " + str(usprintf("%02Xh", cases[i].checksum)) + ", invalid";
        const bool isWrong = str(model.info(index)).find(wrong) != std::string::npos;
        CHECK(isWrong == (cases[i].isWarning || cases[i].isError));
    }
}

TEST_CASE("The data checksum of a file without data has to be the one that firmware expects")
{
    const struct {
        UINT8 attributes;
        UINT8 revision; // Of the volume
        UINT8 checksum;
        const char* line;
        UINT32 number; // Of the message about the checksum, or 0
    } cases[] = {
        { 0, 2, FFS_FIXED_CHECKSUM2, "Data checksum: AAh, valid", 0 },
        { 0, 2, 0, "Data checksum: 00h, invalid, should be AAh", FileMessages::DataChecksumInvalid },
        { 0, 1, FFS_FIXED_CHECKSUM, "Data checksum: 5Ah, valid", 0 },
        { 0, 1, 0, "Data checksum: 00h, invalid, should be 5Ah", FileMessages::DataChecksumInvalid },
        { FFS_ATTRIB_CHECKSUM, 2, 0, "Data checksum: 00h, valid", 0 },
        { FFS_ATTRIB_CHECKSUM, 2, 0x86, "Data checksum: 86h, invalid, should be 00h",
          FileMessages::DataChecksumInvalid },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(cases[i].line);
        const std::string bytes = ffsFile(0x51, EFI_FV_FILETYPE_RAW, "", cases[i].attributes);
        std::string volume = ffsVolume({ withDataChecksum(bytes, cases[i].checksum) }, 0x1000);
        volume[offsetof(EFI_FIRMWARE_VOLUME_HEADER, Revision)] = (char)cases[i].revision;
        sumVolumeHeader(volume);
        const UByteArray image = toBytes(volume);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        const UModelIndex file = firstItem(model, Types::File);
        CHECK(model.bodySize(file) == 0);
        CHECK(str(model.info(file)).find(cases[i].line) != std::string::npos);
        const size_t messages = cases[i].number == 0 ? 0 : 1;
        CHECK(itemsWithMessage(parser, FileMessages::DataChecksumInvalid)
              == std::vector<UModelIndex>(messages, file));
        const size_t empty = cases[i].attributes == 0 ? 0 : 1;
        CHECK(itemsWithMessage(parser, FileMessages::EmptyWithDataChecksum)
              == std::vector<UModelIndex>(empty, file));
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("The data of a pad file is searched for items like any other raw area")
{
    const std::string update = microcodeUpdate(0x3D0, 0x400);
    const std::string data = std::string(8, '\x5A') + update + std::string(8, '\x3C');
    std::vector<std::string> files;
    files.push_back(ffsFile(0x22, EFI_FV_FILETYPE_PAD, std::string(0x20, '\xFF') + data));
    files.push_back(ffsFile(0x33, EFI_FV_FILETYPE_PAD, std::string(0x40, '\x5A')));
    const UByteArray image = toBytes(ffsVolume(files, 0x1000));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);

    // Free space, then the data with the update between two paddings
    const UModelIndex volume = firstItem(model, Types::Volume);
    const UModelIndex padFile = model.index(0, 0, volume);
    REQUIRE(model.rowCount(padFile) == 2);
    const UModelIndex dataItem = model.index(1, 0, padFile);
    CHECK(model.name(dataItem) == UString("Non-UEFI data"));
    CHECK(model.body(dataItem) == toBytes(data));
    REQUIRE(model.rowCount(dataItem) == 3);
    CHECK(model.type(model.index(0, 0, dataItem)) == Types::Padding);
    CHECK(model.type(model.index(1, 0, dataItem)) == Types::IntelMicrocode);
    CHECK(model.type(model.index(2, 0, dataItem)) == Types::Padding);

    // Data with no known item in it stays one item
    const UModelIndex otherFile = model.index(1, 0, volume);
    REQUIRE(model.rowCount(otherFile) == 1);
    CHECK(model.rowCount(model.index(0, 0, otherFile)) == 0);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("A padding file is reported once, for the first data in it that no parser knows")
{
    const std::string update = microcodeUpdate(0x3D0, 0x400);
    const std::string blank(0x10, '\xFF');
    const std::string zeros(0x10, '\0');
    const std::string unknown(0x10, '\x5A');
    const struct {
        std::string body;
        int unknownItem; // Among the items in the data, -1 for the data itself and -2 for no message
    } cases[] = {
        { update, -2 },          { blank + update + update, -2 },   { update + blank + update + zeros, -2 },
        { update + unknown, 1 }, { unknown + update + unknown, 0 }, { update + blank + update + unknown, 3 },
        { unknown, -1 },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const std::vector<std::string> files(1, ffsFile(0x22, EFI_FV_FILETYPE_PAD, cases[i].body));
        const UByteArray image = toBytes(ffsVolume(files, 0x2000));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());

        const UModelIndex file = firstItem(model, Types::File);
        CHECK(model.name(file) == UString("Non-empty padding file"));
        const UModelIndex data = firstOfSubtype(model, Types::Padding, Subtypes::DataPadding, file);
        REQUIRE(model.name(data) == UString("Non-UEFI data"));
        CHECK(pinCount(model, data, PinReasons::NotUnderstood, NotUnderstoodCauses::DataPadding) == 1);
        const std::string text = "Non-UEFI data found in padding file";
        const size_t expected = cases[i].unknownItem == -2 ? 0 : 1;
        REQUIRE(messageCount(parser, text) == expected);
        UModelIndex unknownData = data;
        if (cases[i].unknownItem >= 0)
            unknownData = model.index(cases[i].unknownItem, 0, data);
        CHECK(countMessages(parser, text, unknownData) == expected);
    }
}

TEST_CASE("A file that should hold sections but holds another known item shows that item")
{
    const std::string update = microcodeUpdate(0x3D0, 0x400);
    const struct {
        UINT8 fileType;
        std::string body;
        int itemType; // Of the one item in the file
    } cases[] = { { EFI_FV_FILETYPE_FREEFORM, update, Types::IntelMicrocode },
                  { EFI_FV_FILETYPE_DRIVER, update, Types::IntelMicrocode },
                  { EFI_FV_FILETYPE_FREEFORM, std::string(0x40, '\x5A'), Types::Padding },
                  { EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, update), Types::Section } };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const UByteArray image = toBytes(
            ffsVolume(std::vector<std::string>(1, ffsFile(0x22, cases[i].fileType, cases[i].body)), 0x1000));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        const UModelIndex file = firstItem(model, Types::File);
        REQUIRE(model.rowCount(file) == 1);
        const UModelIndex item = model.index(0, 0, file);
        CHECK((int)model.type(item) == cases[i].itemType);
        // Only data nothing is known of is worth a message
        const bool unknown = cases[i].itemType == Types::Padding;
        CHECK(hasMessage(parser, "Non-UEFI data found in sections area") == unknown);
        CHECK((model.name(item) == UString("Non-UEFI data")) == unknown);
    }
}

TEST_CASE("An empty file that should hold sections stays empty")
{
    const UByteArray image = toBytes(
        ffsVolume(std::vector<std::string>(1, ffsFile(0x22, EFI_FV_FILETYPE_FREEFORM, std::string())), 0x1000));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex file = firstItem(model, Types::File);
    REQUIRE(file.isValid());
    CHECK(model.rowCount(file) == 0);
    CHECK(model.text(file).isEmpty());
    CHECK_FALSE(hasMessage(parser, "sections area"));
}

TEST_CASE("Data behind the sections of a file is searched for items like any other raw area")
{
    // The second data starts like a section of 410h bytes, more than the 408h that are left of the body's 414h
    const std::string starts[] = { std::string(8, '\0'), std::string("\x10\x04\0\x19\0\0\0\0", 8) };
    for (size_t i = 0; i < sizeof(starts) / sizeof(starts[0]); i++) {
        CAPTURE(i);
        const std::string data = starts[i] + microcodeUpdate(0x3D0, 0x400);
        const std::string body = ffsSection(EFI_SECTION_RAW, std::string(8, '\x5A')) + data;
        const UByteArray image =
            toBytes(ffsVolume(std::vector<std::string>(1, ffsFile(0x22, EFI_FV_FILETYPE_FREEFORM, body)), 0x1000));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());

        const UModelIndex file = firstItem(model, Types::File);
        REQUIRE(model.rowCount(file) == 2);
        const UModelIndex dataItem = model.index(1, 0, file);
        CHECK(model.name(dataItem) == UString("Non-UEFI data"));
        CHECK(model.body(dataItem) == toBytes(data));
        CHECK(hasMessage(parser, "Non-UEFI data found in sections area"));
        REQUIRE(model.rowCount(dataItem) == 2);
        CHECK(model.type(model.index(0, 0, dataItem)) == Types::Padding);
        CHECK(model.type(model.index(1, 0, dataItem)) == Types::IntelMicrocode);
    }
}

TEST_CASE("The address of the reset vector in a padding file has a name, if nothing else stands behind it")
{
    const std::string address("\xF0\xFF\xFF\xFF\0\0\0\0", 8);
    for (int i = 0; i < 3; i++) {
        CAPTURE(i);
        const std::string bodies[] = { address + std::string(0x50, '\xFF'),
                                       address + std::string(0x4F, '\xFF') + "x",
                                       "\xE0" + address.substr(1) + std::string(0x50, '\xFF') };
        const UByteArray image =
            toBytes(ffsVolume(std::vector<std::string>(1, ffsFile(0xFF, EFI_FV_FILETYPE_PAD, bodies[i]))));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        CHECK(hasMessage(parser, "Non-UEFI data found in padding file") == (i > 0));
        const UModelIndex file = firstItem(model, Types::File);
        REQUIRE(file.isValid());
        const char* fileName = i == 0 ? "Reset vector address padding file" : "Non-empty padding file";
        CHECK(model.name(file) == UString(fileName));
        const size_t unknownData =
            pinCount(model, model.index(0, 0, file), PinReasons::NotUnderstood, NotUnderstoodCauses::DataPadding);
        const size_t expected = i == 0 ? 0 : 1;
        CHECK(unknownData == expected);
        if (i > 0)
            continue;
        REQUIRE(model.rowCount(file) == 2);
        const UModelIndex data = model.index(0, 0, file);
        CHECK(model.type(data) == Types::Padding);
        CHECK(model.name(data) == UString("Reset vector address"));
        CHECK(model.body(data) == toBytes(address));
        CHECK(str(model.info(data)).find("Address: FFFFFFF0h") != std::string::npos);
        CHECK(pinCount(model, data, PinReasons::LocatedByAddress) == 1);
        CHECK(model.type(model.index(1, 0, file)) == Types::FreeSpace);
    }
}

TEST_CASE("Startup code for a swap of the top 64 KB blocks has a name")
{
    // It stands 64 KB and 80h bytes before the end of the volume and has the jump of the reset vector at 70h
    std::string code(0x80, '\x90');
    code.replace(0, 15, std::string("\x66\x2E\x0F\x01\x16\xE1\xFF\x0F\x20\xC0\x0C\x01\x0F\x22\xC0", 15));
    code[0x70] = '\xE9';
    std::string noJump = code;
    noJump[0x70] = '\x90';
    std::string noSwitch = code;
    noSwitch[7] = '\x90';
    const struct {
        std::string code;
        UINT32 distance; // From the start of the code to the end of the volume
        bool known;
    } cases[] = {
        { code, 0x10080, true }, { code, 0x10070, false }, { noJump, 0x10080, false }, { noSwitch, 0x10080, false }
    };
    const UINT32 volumeSize = 0x20000;
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const std::string before(volumeSize - cases[i].distance - 0x48 - 0x18, '\xFF');
        const UByteArray image = toBytes(ffsVolume(
            std::vector<std::string>(
                1, ffsFile(0xFF, EFI_FV_FILETYPE_PAD, before + cases[i].code + std::string(0x100, '\xFF'))),
            volumeSize));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        CHECK(hasMessage(parser, "Non-UEFI data found in padding file") == !cases[i].known);
        const UModelIndex file = firstItem(model, Types::File);
        REQUIRE(file.isValid());
        const char* fileName = cases[i].known ? "Top swap startup code padding file" : "Non-empty padding file";
        CHECK(model.name(file) == UString(fileName));
        if (!cases[i].known)
            continue;
        REQUIRE(model.rowCount(file) == 3);
        const UModelIndex data = model.index(1, 0, file);
        CHECK(model.type(data) == Types::Padding);
        CHECK(model.name(data) == UString("Top swap startup code"));
        CHECK(model.body(data) == toBytes(code));
        CHECK(str(model.info(data)).find("Top swap block size: 10000h (65536)") != std::string::npos);
        CHECK(pinCount(model, data, PinReasons::LocatedByAddress) == 1);
        CHECK(model.type(model.index(2, 0, file)) == Types::FreeSpace);
    }
}

TEST_CASE("A file with the fixed attribute is pinned, unless its bytes are decompressed")
{
    std::vector<std::string> files;
    files.push_back(ffsFile(0x41, EFI_FV_FILETYPE_RAW, std::string(16, 'x'), FFS_ATTRIB_FIXED));
    files.push_back(ffsFile(0x42, EFI_FV_FILETYPE_RAW, std::string(16, 'y')));
    files.push_back(ffsFile(0x43, EFI_FV_FILETYPE_FREEFORM, lzmaSection(compressedFixedFile())));
    const UByteArray image = toBytes(ffsVolume(files));

    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex volume = firstItem(model, Types::Volume);
    REQUIRE(model.rowCount(volume) >= 3);
    const std::vector<PIN_RECORD> pins = pinsOf(model, model.index(0, 0, volume));
    REQUIRE(pins.size() == 1);
    CHECK(pins[0].reason == PinReasons::FfsFixedAttribute);
    CHECK(pins[0].detail == 0);
    CHECK(pinsOf(model, model.index(1, 0, volume)).empty());

    // The decompressed file has the attribute as well, and no pin: nothing there runs from flash
    const UModelIndex innerVolume = firstItem(model, Types::Volume, model.index(2, 0, volume));
    REQUIRE(model.rowCount(innerVolume) >= 1);
    const UModelIndex innerFile = model.index(0, 0, innerVolume);
    REQUIRE(model.compressed(innerFile));
    CHECK(((UINT8)model.header(innerFile)[19] & FFS_ATTRIB_FIXED) != 0);
    // The only other pin is the outer volume's, which the firmware finds by its address
    CHECK(countPins(model) == 2);
    CHECK(pinsOf(model, volume).size() == 1);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("An AMI ROM hole file is pinned, once per reason")
{
    std::vector<std::string> files;
    files.push_back(ffsFileWithGuid(std::string(AMI_ROM_HOLE_FILE_GUID_0.constData(), 16), EFI_FV_FILETYPE_RAW,
                                    std::string(16, '\0')));
    files.push_back(ffsFileWithGuid(std::string(AMI_ROM_HOLE_FILE_GUID_1.constData(), 16), EFI_FV_FILETYPE_RAW,
                                    std::string(16, '\0'), FFS_ATTRIB_FIXED));
    const UByteArray image = toBytes(ffsVolume(files));

    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex volume = firstItem(model, Types::Volume);
    REQUIRE(model.rowCount(volume) >= 2);
    const std::vector<PIN_RECORD> romHole = pinsOf(model, model.index(0, 0, volume));
    REQUIRE(romHole.size() == 1);
    CHECK(romHole[0].reason == PinReasons::RomHole);
    const std::vector<PIN_RECORD> fixedRomHole = pinsOf(model, model.index(1, 0, volume));
    REQUIRE(fixedRomHole.size() == 2);
    CHECK(fixedRomHole[0].reason == PinReasons::FfsFixedAttribute);
    CHECK(fixedRomHole[1].reason == PinReasons::RomHole);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("A raw file that begins with its size holds no section")
{
    // The size reads as the header of a section of type 00h, which no section has
    const std::string inner = ffsVolume(std::vector<std::string>(1, ffsFile(0x22, EFI_FV_FILETYPE_RAW, "inner")));
    for (int holdsVolume = 0; holdsVolume < 2; holdsVolume++) {
        CAPTURE(holdsVolume);
        std::string data = std::string(16, 'x');
        if (holdsVolume)
            data += inner;
        put(data, 0, data.size(), 4);
        const std::string file = ffsFile(0x53, EFI_FV_FILETYPE_RAW, data);
        const UByteArray image = toBytes(ffsVolume(std::vector<std::string>(1, file), 0x2000));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(countItems(model, Types::Section) == 0);
        CHECK_FALSE(hasMessage(parser, "unknown type"));
        CHECK(countItems(model, Types::Volume) == 1 + holdsVolume);
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("A file with an encrypted volume is taken whole and its data isn't parsed")
{
    for (int i = 0; i < 3; i++) {
        CAPTURE(i);
        // 1000h bytes of data between a header and a field for a signature, of which the file states 99h less
        std::string data(0x1058, '\x53');
        data.replace(0, 4, "BIOS");
        put(data, 4, data.size(), 4);
        data.replace(0x1010, 0x48, std::string(0x48, '\xFF'));
        put(data, 0x1010, 0x20024430, 4);
        put(data, 0x1034, 0x2002, 2);
        if (i == 1)
            data[0x1034] = 3; // Not the second number of a signature
        std::string file = ffsFile(0x75, EFI_FV_FILETYPE_FIRMWARE_VOLUME_IMAGE, data);
        if (i != 2) {
            const std::string header =
                ffsFile(0x75, EFI_FV_FILETYPE_FIRMWARE_VOLUME_IMAGE, data.substr(0, data.size() - 0x99));
            file.replace(0, sizeof(EFI_FFS_FILE_HEADER), header, 0, sizeof(EFI_FFS_FILE_HEADER));
        }
        std::vector<std::string> files;
        files.push_back(file);
        files.push_back(ffsFile(0x76, EFI_FV_FILETYPE_RAW, "abcdefgh"));
        TreeModel model;
        FfsParser parser(&model);
        const UByteArray image = toBytes(ffsVolume(files, 0x2000));
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        const UModelIndex index = firstItem(model, Types::File);
        REQUIRE(index.isValid());
        CHECK((str(model.text(index)) == "Encrypted data") == (i != 1));
        CHECK(parser.getMessages().empty() == (i != 1));
        if (i == 1)
            continue;
        CHECK(model.fullSize(index) == file.size());
        CHECK(model.rowCount(index) == 0);
        CHECK(countItems(model, Types::File) == 2);
        const std::string info = str(model.info(index));
        CHECK(info.find("\nEncrypted data size: 1000h (4096)\nEncrypted data signature: ECDSA")
              != std::string::npos);
        CHECK((info.find("\nSize in the file header: FD7h (4055)") != std::string::npos) == (i == 0));
    }
}

TEST_CASE("A raw file holding a TE image keeps its file facts beside the TE facts")
{
    std::string te(40, '\0');
    put(te, 0, 0x5A56, 2);
    put(te, 2, 0x8664, 2);
    te[4] = 1;
    te[5] = 0x0B;
    put(te, 6, 0x200, 2);
    put(te, 8, 0x1000, 4);
    put(te, 12, 0x1000, 4);
    put(te, 16, 0xFFF00000, 8);
    std::vector<std::string> files;
    files.push_back(ffsFile(0x31, EFI_FV_FILETYPE_RAW, te + std::string(32, 'c')));
    files.push_back(ffsFile(0x32, EFI_FV_FILETYPE_RAW, std::string(32, '\x11')));
    const UByteArray image = toBytes(ffsVolume(files));

    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex volume = firstItem(model, Types::Volume);
    REQUIRE(model.rowCount(volume) >= 2);
    const UModelIndex teFile = model.index(0, 0, volume);
    const UModelIndex plainFile = model.index(1, 0, volume);

    FILE_RECORD fileRecord;
    REQUIRE(model.record(teFile, fileRecord));
    CHECK(fileRecord.guid.Data1 == 0x31313131);
    TE_IMAGE_SECTION_RECORD teRecord;
    REQUIRE(model.record(teFile, teRecord));
    CHECK(teRecord.originalImageBase == 0xFFF00000);
    // A raw file whose body is no TE image keeps no TE record from the probe
    CHECK(model.records(plainFile).size() == 1);
    CHECK(model.records(plainFile, RecordKinds::File).size() == 1);
}

TEST_CASE("A raw file of an NVAR store GUID is named for its store")
{
    const struct {
        const UByteArray* guid;
        const char* text;
        size_t pins; // Firmware writes the store where it is, and only reads the default values
    } cases[] = {
        { &NVRAM_NVAR_STORE_FILE_GUID, "NVAR store", 1 },
        { &NVRAM_NVAR_PEI_EXTERNAL_DEFAULTS_FILE_GUID, "NVRAM external defaults", 0 },
        { &NVRAM_NVAR_BB_DEFAULTS_FILE_GUID, "NVAR BB defaults", 0 },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::vector<std::string> files(1,
                                       ffsFileWithGuid(std::string(cases[i].guid->constData(), 16),
                                                       EFI_FV_FILETYPE_RAW, std::string(0x200, '\xFF')));
        const UByteArray image = toBytes(ffsVolume(files));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        const UModelIndex file = firstItem(model, Types::File);
        REQUIRE(file.isValid());
        CHECK(str(model.text(file)) == cases[i].text);
        CHECK(pinCount(model, file, PinReasons::WrittenAtRunTime) == cases[i].pins);
    }
}

TEST_CASE("A file of the NVAR store GUID that holds a DVAR store after erased bytes is parsed as a raw file")
{
    // A DVAR store of 100h bytes without entries: its size and flags are kept inverted
    std::string dvar = std::string("DVAR") + std::string(4, '\0') + std::string(0xF8, '\xFF');
    put(dvar, 4, 0xFFFFFFFF - 0x100, 4);
    std::vector<std::string> files(1,
                                   ffsFileWithGuid(std::string(NVRAM_NVAR_STORE_FILE_GUID.constData(), 16),
                                                   EFI_FV_FILETYPE_RAW, std::string(0x100, '\xFF') + dvar));
    const UByteArray image = toBytes(ffsVolume(files));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(countItems(model, Types::DellDvarStore) == 1);
    CHECK(pinCount(model, firstItem(model, Types::File), PinReasons::WrittenAtRunTime) == 1);
    CHECK_FALSE(hasMessage(parser, "can't be parsed as NVAR variable store"));
    CHECK(ParserInvariants(&model).verify(image).empty());

    // An erased store is still an empty NVAR store
    std::vector<std::string> empty(1,
                                   ffsFileWithGuid(std::string(NVRAM_NVAR_STORE_FILE_GUID.constData(), 16),
                                                   EFI_FV_FILETYPE_RAW, std::string(0x200, '\xFF')));
    TreeModel emptyModel;
    FfsParser emptyParser(&emptyModel);
    REQUIRE(emptyParser.parse(toBytes(ffsVolume(empty))) == U_SUCCESS);
    const UModelIndex store = firstItem(emptyModel, Types::File);
    REQUIRE(store.isValid());
    CHECK(emptyModel.text(store) == UString("NVAR store"));
    CHECK_FALSE(hasMessage(emptyParser, "NVAR"));
}

TEST_CASE("The items in an AMI ROM hole file are shown")
{
    const std::string firmware = smscControllerFirmware();
    const std::string hole = ffsVolume(std::vector<std::string>(), 0x1000) + std::string(0x20, '\xFF') + firmware;
    const std::vector<std::string> files(
        1, ffsFileWithGuid(std::string(AMI_ROM_HOLE_FILE_GUID_11.constData(), 16), EFI_FV_FILETYPE_RAW, hole));
    const UByteArray image = toBytes(ffsVolume(files, 0x4000));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex file = firstItem(model, Types::File);
    REQUIRE(file.isValid());
    CHECK(model.text(file) == UString("AMI ROM hole"));
    REQUIRE(model.rowCount(file) == 3);
    const UModelIndex volume = model.index(0, 0, file);
    CHECK(model.type(volume) == Types::Volume);
    CHECK(model.type(model.index(1, 0, file)) == Types::Padding);
    CHECK(model.type(model.index(2, 0, file)) == Types::EmbeddedControllerFirmware);
    const std::vector<PIN_RECORD> pins = pinsOf(model, file);
    REQUIRE(pins.size() == 1);
    CHECK(pins[0].reason == PinReasons::RomHole);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("The state of a file that isn't simply valid has a name")
{
    const struct {
        int state;
        bool erasePolarity;
        const char* line;
    } cases[] = {
        { 0xF8, true, "State: F8h\n" },
        { 0xF0, true, "State: F0h (marked for update)\n" },
        { 0xE0, true, "State: E0h (deleted)\n" },
        { 0xE8, true, "State: E8h (deleted)\n" },
        { 0xC0, true, "State: C0h (header invalid)\n" },
        { 0xFC, true, "State: FCh (data not written)\n" },
        { 0xFE, true, "State: FEh (header not written)\n" },
        { 0xFF, true, "State: FFh (not written)\n" },
        { 0x07, true, "State: 07h (of the other erase polarity)\n" },
        { 0x07, false, "State: 07h\n" },
        { 0x0F, false, "State: 0Fh (marked for update)\n" },
        { 0x1F, false, "State: 1Fh (deleted)\n" },
        { 0xF8, false, "State: F8h (of the other erase polarity)\n" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(cases[i].line);
        std::string file = ffsFile(0x11, EFI_FV_FILETYPE_RAW, "abc");
        file[offsetof(EFI_FFS_FILE_HEADER, State)] = (char)cases[i].state;
        std::string volume = ffsVolume(std::vector<std::string>(1, file), 0x1000);
        if (!cases[i].erasePolarity)
            stateErasePolarity0(volume);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(volume)) == U_SUCCESS);
        const UModelIndex index = firstItem(model, Types::File);
        REQUIRE(index.isValid());
        CHECK(str(model.info(index)).find(cases[i].line) != std::string::npos);
    }
}

TEST_CASE("The state of a file outside of a volume is read by its own erase polarity")
{
    const struct {
        int state;
        const char* line;
    } cases[] = {
        { 0xF8, "State: F8h\n" },
        { 0x07, "State: 07h\n" },
        { 0xF0, "State: F0h (marked for update)\n" },
        { 0x0F, "State: 0Fh (marked for update)\n" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(cases[i].line);
        std::string file = ffsFile(0x11, EFI_FV_FILETYPE_DRIVER, pe32Section(0, 0, 0));
        file[offsetof(EFI_FFS_FILE_HEADER, State)] = (char)cases[i].state;
        const std::string volume = ffsVolume(std::vector<std::string>(), 0x1000);
        TreeModel model;
        FfsParser parser(&model);
        parser.setBruteForce(true);
        REQUIRE(parser.parse(toBytes(volume + std::string(0x40, 'x') + file + std::string(0x40, 'x')))
                == U_SUCCESS);
        const UModelIndex index = firstItem(model, Types::File);
        REQUIRE(index.isValid());
        CHECK(str(model.info(index)).find(cases[i].line) != std::string::npos);
    }
}

TEST_CASE("The tail of a file in a volume of revision 1 has to be the inverse of what its header says")
{
    const struct {
        std::string name;
        std::string data;
        UINT16 change; // Of the right tail
        size_t tailSize;
        UINT32 number; // Of the message, or 0
    } cases[] = {
        { "right", "data", 0, 2, 0 },
        { "wrong", "data", 1, 2, FileMessages::TailInvalid },
        { "nothing in front of it", "", 0, 2, 0 },
        { "cut", "", 0, 1, FileMessages::TooSmallForTail },
        { "none", "", 0, 0, FileMessages::TooSmallForTail },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(cases[i].name);
        const std::string body = cases[i].data + std::string(cases[i].tailSize, '\0');
        std::string bytes = ffsFile(0x51, EFI_FV_FILETYPE_RAW, body, FFS_ATTRIB_TAIL_PRESENT);
        const size_t check = offsetof(EFI_FFS_FILE_HEADER, IntegrityCheck);
        bytes[check + 1] = (char)FFS_FIXED_CHECKSUM;
        const UINT16 reference = (UINT16)((UINT8)bytes[check] | (UINT8)bytes[check + 1] << 8);
        const bool isTail = cases[i].tailSize == 2;
        if (isTail)
            put(bytes, bytes.size() - 2, (UINT16)(~reference ^ cases[i].change), 2);
        std::string volume = ffsVolume({ bytes }, 0x1000);
        volume[offsetof(EFI_FIRMWARE_VOLUME_HEADER, Revision)] = 1;
        sumVolumeHeader(volume);
        const UByteArray image = toBytes(volume);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        const UModelIndex file = firstItem(model, Types::File);
        const UINT32 tailSize = isTail ? 2 : 0;
        CHECK(model.tailSize(file) == tailSize);
        CHECK(model.bodySize(file) == body.size() - tailSize);
        const size_t messages = cases[i].number == 0 ? 0 : 1;
        CHECK(parser.getMessages().size() == messages);
        CHECK(itemsWithMessage(parser, cases[i].number) == std::vector<UModelIndex>(messages, file));
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("The type of a file, its checksums and its attributes are checked")
{
    const char* const right = "h, valid\n";
    const std::string section = ffsSection(EFI_SECTION_RAW, "data");
    const struct {
        std::string name;
        std::string file;
        const char* headerChecksum;
        UINT32 number; // Of the message, or 0
    } cases[] = {
        { "last known type", ffsFile(0x51, EFI_FV_FILETYPE_MM_CORE_STANDALONE, section), right, 0 },
        { "type behind it", ffsFile(0x51, EFI_FV_FILETYPE_MM_CORE_STANDALONE + 1, section), right,
          FileMessages::TypeUnknown },
        { "type in front of the one of pad files", ffsFile(0x51, EFI_FV_FILETYPE_PAD - 1, section), right,
          FileMessages::TypeUnknown },
        { "pad file", ffsFile(0x51, EFI_FV_FILETYPE_PAD, "\xFF\xFF"), right, 0 },
        { "empty", ffsFile(0x51, EFI_FV_FILETYPE_RAW, ""), right, 0 },
        { "empty with a checksum of its data",
          withDataChecksum(ffsFile(0x51, EFI_FV_FILETYPE_RAW, "", FFS_ATTRIB_CHECKSUM), 0), right,
          FileMessages::EmptyWithDataChecksum },
        { "data without the right checksum", ffsFile(0x51, EFI_FV_FILETYPE_RAW, "x", FFS_ATTRIB_CHECKSUM), right,
          FileMessages::DataChecksumInvalid },
        { "wrong checksum of the header", withWrongHeaderChecksum(ffsFile(0x51, EFI_FV_FILETYPE_RAW, "data")),
          "h, invalid, should be ", FileMessages::HeaderChecksumInvalid },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(cases[i].name);
        const UByteArray image = toBytes(ffsVolume({ cases[i].file }, 0x1000));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        const UModelIndex file = firstItem(model, Types::File);
        const size_t messages = cases[i].number == 0 ? 0 : 1;
        CHECK(parser.getMessages().size() == messages);
        CHECK(itemsWithMessage(parser, cases[i].number) == std::vector<UModelIndex>(messages, file));
        CHECK(model.fullSize(file) == cases[i].file.size());
        const std::string line = "Header checksum: ";
        const std::string info = str(model.info(file));
        const size_t place = info.find(line);
        REQUIRE(place != std::string::npos);
        CHECK(info.find(cases[i].headerChecksum, place) == place + line.size() + 2);
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_SUITE_END();

}
