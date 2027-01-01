/* uefi_volume_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the parser of firmware volumes.
 */

#include <cstddef>
#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../bytereader.h"
#include "../../ffsparser.h"
#include "../../messages.h"
#include "../../parserinvariants.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "../../utility.h"
#include "uefi_file.h"
#include "uefi_volume.h"
#include "uefi_vss.h"

namespace {

TEST_SUITE_BEGIN("uefi_volume");

// A volume of HP's file system GUID with the data given right after its header, the rest FFh
static std::string hpVolume(const std::string & data)
{
    std::string volume = volumeWithDataAt100h(std::string(EFI_HP_FILE_SYSTEM_GUID.constData(), 16), std::string());
    volume.replace(0x48, data.size(), data);
    return volume;
}

// An empty VSS2 store of 100h bytes with the signature given
static std::string vss2Store(const UByteArray & signature)
{
    std::string store(0x100, '\xFF');
    store.replace(0, 16, std::string(signature.constData(), 16));
    put(store, 0x10, store.size(), 4);
    store[0x14] = (char)NVRAM_VSS_VARIABLE_STORE_FORMATTED;
    store[0x15] = (char)NVRAM_VSS_VARIABLE_STORE_HEALTHY;
    put(store, 0x16, 0, 6);
    return store;
}

// How many items of a type the volume with these files has
static int itemsOfType(const std::vector<std::string> & files, const UINT8 type)
{
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(ffsVolume(files))) == U_SUCCESS);
    const UModelIndex volume = firstItem(model, Types::Volume);
    int count = 0;
    for (int i = 0; i < model.rowCount(volume); i++)
        count += model.type(model.index(i, 0, volume)) == type;
    return count;
}

TEST_CASE("A volume that holds nothing but its header is an empty volume")
{
    // The extended header at 60h names the volume, and both headers fill its 78h bytes
    std::string empty = ffsVolume(std::vector<std::string>(), 0x78);
    put(empty, 0x34, 0x60, 2);
    empty.replace(0x60, 16, std::string(16, 'V'));
    put(empty, 0x70, 0x14, 4);
    put(empty, 0x32, 0, 2);
    UINT16 sum = 0;
    for (size_t i = 0; i < 0x48; i += 2)
        sum = (UINT16)(sum + (UINT8)empty[i] + ((UINT8)empty[i + 1] << 8));
    put(empty, 0x32, (UINT16)(0x10000 - sum), 2);

    const UByteArray image = toBytes(ffsVolume(std::vector<std::string>(), 0x1000) + empty);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex volume = model.findByBase(0x1000);
    CHECK(model.type(volume) == Types::Volume);
    CHECK(model.header(volume).size() == 0x78);
    CHECK(model.hasEmptyBody(volume));
    CHECK(model.name(volume) == guidToUString(readUnaligned(reinterpret_cast<const EFI_GUID*>(&empty[0x60]))));
    CHECK_FALSE(hasMessage(parser, "Volume header parsing failed"));
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("The marker that HP writes over the start of a volume isn't a part of its header checksum")
{
    const struct {
        const char* marker;
        bool changed; // Whether the header was changed behind the marker too
        bool valid;
    } cases[] = {
        { "HP BB BFR OK\x55\xAA\x55\xAA", false, true },
        { "HP BB BFR OK\x55\xAA\x55\xAA", true, false },
        { "HP BB BFR KO\x55\xAA\x55\xAA", false, false },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string volume = ffsVolume(std::vector<std::string>(1, ffsFile('A', EFI_FV_FILETYPE_RAW, "a")));
        volume.replace(0, 16, std::string(cases[i].marker, 16));
        if (cases[i].changed)
            put(volume, offsetof(EFI_FIRMWARE_VOLUME_HEADER, Attributes), 0, 1);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(volume)) == U_SUCCESS);
        const UModelIndex index = firstItem(model, Types::Volume);
        REQUIRE(index.isValid());
        CHECK(hasMessage(parser, "Volume header checksum is invalid") == !cases[i].valid);
        const std::string info = str(model.info(index));
        CHECK((info.find("h, valid") != std::string::npos) == cases[i].valid);
        CHECK((info.find("Marker: HP BB BFR OK") != std::string::npos) == (i != 2));
    }
}

// A volume whose first bytes are those of a JPEG picture that ends with the volume
static std::string volumeLikePicture(const bool isHeaderRight)
{
    static const size_t SIZE = 0x4000;
    static const size_t HEADER_SIZE = 0x48;
    const std::string frame("\xFF\xC0\x00\x0B\x08\x00\x10\x00\x10\x01\x01\x11\x00", 13);
    const std::string scan("\xFF\xDA\x00\x08\x01\x01\x00\x00\x3F\x00\x12\x34\xFF\xD9", 14);
    const std::string driver = ffsFile(0x51, EFI_FV_FILETYPE_DRIVER, teSection(0, 0x28, 0));
    const size_t used = HEADER_SIZE + (driver.size() + 7) / 8 * 8 + sizeof(EFI_FFS_FILE_HEADER);
    const std::string filler(SIZE - used - frame.size() - scan.size(), ' ');
    std::vector<std::string> files(1, driver);
    files.push_back(ffsFile(0x52, EFI_FV_FILETYPE_RAW, filler + frame + scan));
    std::string volume = ffsVolume(files, SIZE);
    REQUIRE(volume.size() == SIZE);
    // One segment from the start of the picture to its frame
    const size_t segmentSize = SIZE - frame.size() - scan.size() - 4;
    volume.replace(0, 4, "\xFF\xD8\xFF\xE1");
    volume[4] = (char)(segmentSize >> 8);
    volume[5] = (char)segmentSize;
    put(volume, offsetof(EFI_FIRMWARE_VOLUME_HEADER, Checksum), 0, 2);
    UINT16 sum = 0;
    for (size_t i = 0; i < HEADER_SIZE; i += 2)
        sum = (UINT16)(sum + (UINT8)volume[i] + ((UINT8)volume[i + 1] << 8));
    if (!isHeaderRight)
        sum += 1;
    put(volume, offsetof(EFI_FIRMWARE_VOLUME_HEADER, Checksum), (UINT16)(0x10000 - sum), 2);
    return volume;
}

TEST_CASE("A volume whose zero vector looks like the start of a picture is a volume")
{
    const std::string first = ffsVolume(std::vector<std::string>(1, ffsFile(0x41, EFI_FV_FILETYPE_RAW, "Text")));
    // With a wrong checksum it is a picture that happens to hold the signature of a volume
    const struct {
        bool isHeaderRight;
        int volumes;
        int files;
        int pictures;
    } cases[] = { { true, 2, 3, 0 }, { false, 1, 1, 1 } };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const UByteArray image = toBytes(first + volumeLikePicture(cases[i].isHeaderRight));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        CHECK(countItems(model, Types::Volume) == cases[i].volumes);
        CHECK(countItems(model, Types::File) == cases[i].files);
        CHECK(countItems(model, Types::Picture) == cases[i].pictures);
    }
}

TEST_CASE("Files that follow each other without alignment are found")
{
    // The first file has 1Bh bytes, so the second one starts at 63h, five bytes before the aligned place
    const std::string first = ffsFile(0x72, EFI_FV_FILETYPE_RAW, "abc");
    const std::string second = ffsFile(0x73, EFI_FV_FILETYPE_RAW, "defgh");
    const std::string third = ffsFile(0x74, EFI_FV_FILETYPE_RAW, "ijkl");
    for (int i = 0; i < 3; i++) {
        CAPTURE(i);
        std::string volume = ffsVolume(std::vector<std::string>(1, first + second + third), 0x1000);
        if (i == 1) {
            // A file at the aligned place, with bytes in front that make a second header there right as well
            volume.replace(0x63, 5, std::string("\1\2\3\4\0", 5));
            volume.replace(0x68, second.size(), second);
            UINT8 sum = 0;
            for (size_t j = 0; j < sizeof(EFI_FFS_FILE_HEADER) - 1; j++) {
                const int summedByte = j == 17 ? 0 : (UINT8)volume[0x63 + j];
                sum = (UINT8)(sum + summedByte);
            }
            volume[0x67] = (char)(0x100 - sum);
            volume.replace(0x68 + second.size(), 0x100, std::string(0x100, '\xFF'));
        }
        // The size in a header with a wrong checksum doesn't tell where the next file starts
        if (i == 2)
            volume[0x48] ^= 1;
        TreeModel model;
        FfsParser parser(&model);
        const UByteArray image = toBytes(volume);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        CHECK(hasMessage(parser, "Files follow each other without alignment to 8 bytes") == (i == 0));
        CHECK(hasMessage(parser, "Invalid file header checksum") == (i == 2));
        if (i == 2)
            continue;
        const int fileCount = i == 0 ? 3 : 2;
        CHECK(countItems(model, Types::File) == fileCount);
        CHECK(hasMessage(parser, "Unexpected bytes found in file alignment area") == (i == 1));
    }
}

TEST_CASE("A volume of zero file system GUID is an Apple microcode volume only with its layout")
{
    const std::string zero(16, '\0');
    const UByteArray image = toBytes(volumeWithDataAt100h(zero, microcodeUpdate(0x3D0, 0x400)));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(firstOfSubtype(model, Types::Volume, Subtypes::AppleMicrocodeVolume).isValid());
    CHECK(countItems(model, Types::IntelMicrocode) == 1);
    CHECK(ParserInvariants(&model).verify(image).empty());

    // A byte set before 100h, or no update at 100h, leaves the volume unknown
    std::string early = volumeWithDataAt100h(zero, microcodeUpdate(0x3D0, 0x400));
    early[0x80] = 0;
    TreeModel earlyModel;
    FfsParser earlyParser(&earlyModel);
    REQUIRE(earlyParser.parse(toBytes(early)) == U_SUCCESS);
    CHECK(firstOfSubtype(earlyModel, Types::Volume, Subtypes::UnknownVolume).isValid());
    TreeModel dataModel;
    FfsParser dataParser(&dataModel);
    REQUIRE(dataParser.parse(toBytes(volumeWithDataAt100h(zero, std::string(0x40, 'x')))) == U_SUCCESS);
    CHECK(firstOfSubtype(dataModel, Types::Volume, Subtypes::UnknownVolume).isValid());
}

TEST_CASE("A volume of an unknown file system gets one message, and its body stays whole")
{
    const std::string file = ffsFile(0x51, EFI_FV_FILETYPE_RAW, std::string(0x20, 'x'));
    for (int i = 0; i < 2; i++) {
        CAPTURE(i);
        const bool isKnown = i == 0;
        std::string volume = ffsVolume(std::vector<std::string>(1, file), 0x1000);
        if (!isKnown)
            volume.replace(offsetof(EFI_FIRMWARE_VOLUME_HEADER, FileSystemGuid), sizeof(EFI_GUID),
                           std::string(sizeof(EFI_GUID), '\x33'));
        sumVolumeHeader(volume);
        const UByteArray image = toBytes(volume);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        const UModelIndex index = firstItem(model, Types::Volume);
        REQUIRE(index.isValid());
        CHECK((model.subtype(index) == Subtypes::UnknownVolume) == !isKnown);
        const size_t messages = isKnown ? 0 : 1;
        CHECK(countMessages(parser, "Unknown file system 33333333-3333-", index) == messages);
        CHECK(countMessages(parser, std::string(), index) == messages);
        CHECK((model.rowCount(index) == 0) == !isKnown);
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("A volume of HP's file system GUID with a VSS2 store after its header is an NVRAM volume")
{
    const UByteArray image = toBytes(hpVolume(vss2Store(NVRAM_VSS2_AUTH_VAR_KEY_DATABASE_GUID)));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(firstOfSubtype(model, Types::Volume, Subtypes::NvramVolume).isValid());
    CHECK(countItems(model, Types::Vss2Store) == 1);
    CHECK(countItems(model, Types::File) == 0);
    CHECK(ParserInvariants(&model).verify(image).empty());

    // Files after the header keep it an FFSv2 volume
    const UByteArray files = toBytes(hpVolume(ffsFile(0x51, EFI_FV_FILETYPE_RAW, std::string(0x10, 'x'))));
    TreeModel filesModel;
    FfsParser filesParser(&filesModel);
    REQUIRE(filesParser.parse(files) == U_SUCCESS);
    CHECK(firstOfSubtype(filesModel, Types::Volume, Subtypes::Ffs2Volume).isValid());
    CHECK(countItems(filesModel, Types::File) == 1);
    CHECK(countItems(filesModel, Types::Vss2Store) == 0);
}

TEST_CASE("A volume records the GUIDs its pad files use, with their counts")
{
    std::vector<std::string> files;
    files.push_back(ffsFile(0x22, EFI_FV_FILETYPE_PAD, std::string()));
    files.push_back(ffsFile(0x33, EFI_FV_FILETYPE_RAW, std::string(8, 'r')));
    files.push_back(ffsFile(0x11, EFI_FV_FILETYPE_PAD, std::string()));
    files.push_back(ffsFile(0x22, EFI_FV_FILETYPE_PAD, std::string()));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(ffsVolume(files))) == U_SUCCESS);
    const std::vector<ItemRecord> pads = model.records(firstItem(model, Types::Volume), RecordKinds::PadFileGuid);
    REQUIRE(pads.size() == 2);
    PAD_FILE_GUID_RECORD first;
    PAD_FILE_GUID_RECORD second;
    REQUIRE(ByteReader(pads[0].data).read(0, first));
    REQUIRE(ByteReader(pads[1].data).read(0, second));
    CHECK(first.guid.Data1 == 0x22222222);
    CHECK(first.count == 2);
    CHECK(second.guid.Data1 == 0x11111111);
    CHECK(second.count == 1);

    TreeModel plainModel;
    FfsParser plainParser(&plainModel);
    const UByteArray plain = toBytes(ffsVolume(std::vector<std::string>(1, files[1])));
    REQUIRE(plainParser.parse(plain) == U_SUCCESS);
    CHECK(plainModel.records(firstItem(plainModel, Types::Volume), RecordKinds::PadFileGuid).empty());
}

TEST_CASE("A volume with more pad file GUIDs than it keeps records the first ones in order and says so")
{
    std::vector<std::string> files;
    for (UINT32 i = 0; i < MAX_PAD_FILE_GUID_RECORDS + 10; i++) {
        std::string guid(16, '\x5A');
        put(guid, 0, i, 4);
        files.push_back(ffsFileWithGuid(guid, EFI_FV_FILETYPE_PAD, std::string()));
    }
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(ffsVolume(files))) == U_SUCCESS);
    const std::vector<ItemRecord> kept = model.records(firstItem(model, Types::Volume), RecordKinds::PadFileGuid);
    REQUIRE(kept.size() == MAX_PAD_FILE_GUID_RECORDS);
    for (size_t i = 0; i < kept.size(); i++) {
        PAD_FILE_GUID_RECORD padFileGuidRecord;
        REQUIRE(ByteReader(kept[i].data).read(0, padFileGuidRecord));
        CHECK(padFileGuidRecord.guid.Data1 == (UINT32)i);
        CHECK(padFileGuidRecord.count == 1);
    }
    CHECK(hasMessage(parser, "pad file GUIDs"));
}

TEST_CASE("A volume whose header doesn't fit in its length is reported and kept as padding")
{
    std::string volume = ffsVolume(std::vector<std::string>(1, ffsFile(0x51, EFI_FV_FILETYPE_RAW, "abc")), 0x1000);
    std::string message;
    SUBCASE("A header length smaller than the header")
    {
        put(volume, offsetof(EFI_FIRMWARE_VOLUME_HEADER, HeaderLength), 0x30, 2);
        message = "Input volume header length 0030h (48) is smaller than volume header size";
    }
    SUBCASE("A header length past the end of the volume")
    {
        put(volume, offsetof(EFI_FIRMWARE_VOLUME_HEADER, HeaderLength), 0x2000, 2);
        message = "Volume header overlaps the end of data";
    }
    SUBCASE("An extended header past the end of the volume")
    {
        put(volume, offsetof(EFI_FIRMWARE_VOLUME_HEADER, ExtHeaderOffset), 0xFF8, 2);
        message = "Extended volume header overlaps the end of data";
    }
    const UByteArray image = toBytes(volume);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(hasMessage(parser, message));
    CHECK(hasMessage(parser, "Volume header parsing failed with error Invalid UEFI volume"));
    CHECK(countItems(model, Types::Volume) == 0);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("A header without a block in its map is a volume only when it is as short as its map")
{
    const struct {
        UINT32 blocks;
        UINT32 length;
        UINT32 headerLength;
        bool isVolume;
    } cases[] = {
        { 1, 0x1000, 0x48, true }, { 0, 0, 0x48, true },       { 1, 0, 0x48, true },      { 0, 0x80, 0x50, false },
        { 0x80, 0, 0x50, false },  { 0, 0x80, 0x0F00, false }, { 1, 0x1000, 0x50, true },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string volume = ffsVolume(std::vector<std::string>(), 0x1000);
        const size_t map = sizeof(EFI_FIRMWARE_VOLUME_HEADER);
        put(volume, map + offsetof(EFI_FV_BLOCK_MAP_ENTRY, NumBlocks), cases[i].blocks, 4);
        put(volume, map + offsetof(EFI_FV_BLOCK_MAP_ENTRY, Length), cases[i].length, 4);
        put(volume, offsetof(EFI_FIRMWARE_VOLUME_HEADER, HeaderLength), cases[i].headerLength, 2);
        sumVolumeHeader(volume, cases[i].headerLength);
        // A volume behind it is found either way
        const UByteArray image = toBytes(volume + ffsVolume(std::vector<std::string>(), 0x1000));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        const int volumes = cases[i].isVolume ? 2 : 1;
        CHECK(countItems(model, Types::Volume) == volumes);
        const UModelIndex behind = model.findByBase(0x1000);
        CHECK(model.type(behind) == Types::Volume);
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("A file whose extended size can't hold its header is non-UEFI data, and the files behind it are parsed")
{
    // A large file in a volume of revision 2 and FFS version 2 keeps its size in the 4 bytes behind its header,
    // which here are the start of the next file's GUID
    std::vector<std::string> files;
    files.push_back(ffsFile(0x11, EFI_FV_FILETYPE_RAW, std::string(), FFS_ATTRIB_LARGE_FILE));
    const std::string guid = std::string("\x18\0\0\0", 4) + std::string(12, 'G');
    files.push_back(ffsFileWithGuid(guid, EFI_FV_FILETYPE_RAW, std::string(8, 'D')));
    const UByteArray image = toBytes(ffsVolume(files));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(hasMessage(parser, "File header parsing failed with error Invalid file"));
    const UModelIndex volume = firstItem(model, Types::Volume);
    REQUIRE(model.rowCount(volume) >= 2);
    const UModelIndex padding = model.index(0, 0, volume);
    CHECK(model.type(padding) == Types::Padding);
    CHECK(str(model.name(padding)) == "Non-UEFI data");
    CHECK(model.body(padding).size() == 0x18);
    const UModelIndex file = model.index(1, 0, volume);
    CHECK(model.type(file) == Types::File);
    CHECK(model.header(file).left(16) == toBytes(guid));
    CHECK(ParserInvariants(&model).verify(image).empty());
}

// The offset of the first file in the volumes that ffsVolume makes
static const size_t FIRST_FILE = 0x48;

TEST_CASE("A record in free space isn't a file, even if a size could be read from it")
{
    // A date and a number in letters. As a file header they have the unknown type 33h, the attribute of a large
    // file, and a size that fits
    const std::string record =
        bytesOfHex("E707040E010000333041333134313538323000000000000001") + std::string(7, '\0');
    std::string volume = ffsVolume(std::vector<std::string>(), 0x10000);
    volume.replace(FIRST_FILE + 8, record.size(), record);
    const UByteArray image = toBytes(volume);
    REQUIRE(getFileSize(image, FIRST_FILE, FFS_VERSION_2, 2) == 0x3032);

    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(hasMessage(parser, "Non-UEFI data found in volume free space"));
    CHECK_FALSE(firstItem(model, Types::File).isValid());
    const UModelIndex index = firstItem(model, Types::Volume);
    REQUIRE(model.rowCount(index) == 1);
    const UModelIndex data = model.index(0, 0, index);
    CHECK(model.type(data) == Types::Padding);
    CHECK(str(model.name(data)) == "Non-UEFI data");
    CHECK(model.body(data).size() == (int)(volume.size() - FIRST_FILE));
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("A file with a wrong header checksum stays a file if its type is known or a file follows it")
{
    static const UINT8 UNKNOWN_TYPE = 0x33;
    const size_t checksum = offsetof(EFI_FFS_FILE_HEADER, IntegrityCheck);
    const std::string body(8, 'D');
    std::vector<std::string> files(1, ffsFile(0x11, UNKNOWN_TYPE, body));
    files[0][checksum]++;
    CHECK(itemsOfType(files, Types::File) == 0);

    files.push_back(ffsFile(0x12, EFI_FV_FILETYPE_RAW, body));
    CHECK(itemsOfType(files, Types::File) == 2);

    // One that follows with a size of its own behind the header counts too
    files[1] = ffsFile(0x12, EFI_FV_FILETYPE_RAW, std::string("\x20\0\0\0", 4) + std::string(4, 'D'),
                       FFS_ATTRIB_LARGE_FILE);
    files[1][checksum] = (char)(files[1][checksum] - 0x20);
    CHECK(itemsOfType(files, Types::File) == 2);

    files.assign(1, ffsFile(0x11, EFI_FV_FILETYPE_RAW, body));
    files[0][checksum]++;
    CHECK(itemsOfType(files, Types::File) == 1);
}

TEST_CASE("Free space of FFh is reported in a volume whose erase polarity asks for zeros")
{
    std::string file = ffsFile(0x11, EFI_FV_FILETYPE_RAW, std::string(8, 'D'));
    file[offsetof(EFI_FFS_FILE_HEADER, State)] = '\x07';
    std::string erased = ffsVolume(std::vector<std::string>(1, file), 0x1000);
    stateErasePolarity0(erased);
    const size_t end = 0x48 + file.size();
    std::string zeros = erased;
    zeros.replace(end, zeros.size() - end, zeros.size() - end, '\0');
    std::string withData = erased;
    withData[0x800] = 'X';
    const char* wrongByte = "Volume free space is filled with FFh instead of 00h, "
                            "which the erase polarity asks for";
    const char* otherData = "Non-UEFI data found in volume free space";
    const struct {
        const std::string & volume;
        UINT8 type;
        const char* warning;
    } cases[] = {
        { erased, Types::FreeSpace, wrongByte },
        { zeros, Types::FreeSpace, "" },
        { withData, Types::Padding, otherData },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const UByteArray image = toBytes(cases[i].volume);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        const UModelIndex volume = firstItem(model, Types::Volume);
        REQUIRE(model.rowCount(volume) == 2);
        CHECK(model.type(model.index(0, 0, volume)) == Types::File);
        const UModelIndex rest = model.index(1, 0, volume);
        CHECK(model.type(rest) == cases[i].type);
        CHECK(model.offset(rest) == end);
        CHECK(hasMessage(parser, wrongByte) == (cases[i].warning == wrongByte));
        CHECK(hasMessage(parser, otherData) == (cases[i].warning == otherData));
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("A large file whose size doesn't fit in 32 bits has an invalid size")
{
    // The low half of the size is that of the whole file, so a size cut to 32 bits looks right
    const std::string extendedSize = std::string("\x40\0\0\0", 4) + std::string("\x01\0\0\0", 4);
    const std::string body = extendedSize + std::string(0x20, 'D');
    std::string volume = ffsVolume(
        std::vector<std::string>(1, ffsFile(0x51, EFI_FV_FILETYPE_RAW, body, FFS_ATTRIB_LARGE_FILE)), 0x1000);
    volume.replace(offsetof(EFI_FIRMWARE_VOLUME_HEADER, FileSystemGuid), sizeof(EFI_GUID),
                   std::string(EFI_FIRMWARE_FILE_SYSTEM3_GUID.constData(), sizeof(EFI_GUID)));
    sumVolumeHeader(volume);
    const UByteArray image = toBytes(volume);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(countItems(model, Types::Volume) == 1);
    CHECK(countItems(model, Types::File) == 0);
    CHECK(hasMessage(parser, "File header parsing failed with invalid size"));
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("A volume whose extended header ends past 32 bits isn't a volume")
{
    // The offset of the extended header and its size add up to 50h in 32 bits
    std::string volume = ffsVolume(std::vector<std::string>(1, ffsFile(0x51, EFI_FV_FILETYPE_RAW, "abc")), 0x1000);
    put(volume, offsetof(EFI_FIRMWARE_VOLUME_HEADER, ExtHeaderOffset), 0x100, 2);
    put(volume, 0x100 + offsetof(EFI_FIRMWARE_VOLUME_EXT_HEADER, ExtHeaderSize), 0xFFFFFF50, 4);
    sumVolumeHeader(volume);
    const UByteArray image = toBytes(volume);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(countItems(model, Types::Volume) == 0);
    CHECK(hasMessage(parser, "Extended volume header overlaps the end of data"));
    CHECK(hasMessage(parser, "Volume header parsing failed with error Invalid UEFI volume"));
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("A volume is reported as unaligned unless it is weakly aligned")
{
    // The volume lies at 1000h and asks for an alignment of 2000h
    UINT32 attributes = 0xDFEFF;
    bool reported = true;
    SUBCASE("A volume that needs its alignment") { }
    SUBCASE("A weakly aligned volume can lie anywhere")
    {
        attributes |= EFI_FVB2_WEAK_ALIGNMENT;
        reported = false;
    }
    const std::vector<std::string> files(1, ffsFile(0x51, EFI_FV_FILETYPE_RAW, "abc"));
    std::string volume = ffsVolume(files, 0x1000);
    put(volume, offsetof(EFI_FIRMWARE_VOLUME_HEADER, Attributes), attributes, 4);
    sumVolumeHeader(volume);
    const UByteArray image = toBytes(ffsVolume(files, 0x1000) + volume);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(countItems(model, Types::Volume) == 2);
    CHECK(hasMessage(parser, "Unaligned volume") == reported);
}

TEST_CASE("Weak alignment is a fact of revision 2 volumes, as its bit is one of the alignments in revision 1")
{
    for (UINT8 revision = 1; revision <= 2; revision++) {
        CAPTURE((int)revision);
        std::string volume = ffsVolume(std::vector<std::string>(), 0x1000);
        volume[offsetof(EFI_FIRMWARE_VOLUME_HEADER, Revision)] = (char)revision;
        put(volume, offsetof(EFI_FIRMWARE_VOLUME_HEADER, Attributes), EFI_FVB2_WEAK_ALIGNMENT | 0xFEFF, 4);
        sumVolumeHeader(volume);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(volume)) == U_SUCCESS);
        VOLUME_RECORD volumeRecord = { };
        REQUIRE(model.record(firstItem(model, Types::Volume), volumeRecord));
        CHECK((volumeRecord.isWeakAligned != 0) == (revision == 2));
    }
}

TEST_CASE("Only valid files are reported for sharing a GUID")
{
    const struct {
        const char* name;
        int firstState;
        int secondState;
        bool reported;
    } cases[] = {
        { "both valid", 0xF8, 0xF8, true },
        { "the first is marked for update", 0xF0, 0xF8, false },
        { "the first is deleted", 0xE0, 0xF8, false },
        { "the second is deleted", 0xF8, 0xE0, false },
        { "the second isn't complete", 0xF8, 0xFC, false },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(cases[i].name);
        std::vector<std::string> files(2, ffsFile(0x51, EFI_FV_FILETYPE_RAW, "abc"));
        files[0][offsetof(EFI_FFS_FILE_HEADER, State)] = (char)cases[i].firstState;
        files[1][offsetof(EFI_FFS_FILE_HEADER, State)] = (char)cases[i].secondState;
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(ffsVolume(files, 0x1000))) == U_SUCCESS);
        CHECK(countItems(model, Types::File) == 2);
        CHECK(hasMessage(parser, "File with duplicate GUID") == cases[i].reported);
    }
}

// The info of an empty volume of 1000h bytes whose block map has the runs given, each a number of blocks and their
// length. The header can end before the map does
static std::string infoOfBlockMap(const std::vector<std::pair<UINT32, UINT32>> & runs, const size_t cutAfter = 0)
{
    std::string volume = ffsVolume(std::vector<std::string>(), 0x1000);
    const size_t map = sizeof(EFI_FIRMWARE_VOLUME_HEADER);
    const size_t mapSize = 8 * (runs.size() + 1);
    size_t headerSize = map + mapSize;
    if (cutAfter != 0)
        headerSize = map + 8 * cutAfter;
    put(volume, offsetof(EFI_FIRMWARE_VOLUME_HEADER, HeaderLength), headerSize, 2);
    volume.replace(map, mapSize, std::string(mapSize, '\0'));
    for (size_t i = 0; i < runs.size(); i++) {
        put(volume, map + 8 * i, runs[i].first, 4);
        put(volume, map + 8 * i + 4, runs[i].second, 4);
    }
    sumVolumeHeader(volume, headerSize);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(volume)) == U_SUCCESS);
    const UModelIndex index = firstItem(model, Types::Volume);
    REQUIRE(index.isValid());
    return str(model.info(index));
}

TEST_CASE("A block map of several runs is shown with all of them, and their sum is the size of the volume")
{
    std::vector<std::pair<UINT32, UINT32>> runs;
    runs.push_back(std::make_pair(1, 0x800));
    runs.push_back(std::make_pair(8, 0x100));
    const std::string shown = "Block map:\n1h (1) blocks of 800h (2048)\n8h (8) blocks of 100h (256)\n";
    CHECK(infoOfBlockMap(runs).find(shown + "Block map size: 1000h, valid") != std::string::npos);
    runs[1].first = 7;
    CHECK(infoOfBlockMap(runs).find("Block map size: F00h, invalid, should be 1000h") != std::string::npos);

    // The runs add up in 64 bits: these would make 1000h in 32
    runs[0] = std::make_pair(0x10000, 0x10000);
    runs[1] = std::make_pair(1, 0x1000);
    CHECK(infoOfBlockMap(runs).find("Block map size: 100001000h, invalid, should be 1000h") != std::string::npos);
}

TEST_CASE("A block map of one run is shown as its two fields, and one of many runs is cut short")
{
    std::vector<std::pair<UINT32, UINT32>> runs(1, std::make_pair(1, 0x1000));
    const std::string one = infoOfBlockMap(runs);
    CHECK(one.find("Number of blocks: 1h (1), valid\nBlock size: 1000h (4096), valid") != std::string::npos);
    CHECK(one.find("Block map") == std::string::npos);

    runs[0] = std::make_pair(0x30, 0x100);
    CHECK(infoOfBlockMap(runs).find("Number of blocks: 30h (48), invalid, should be 10h (16)\n"
                                    "Block size: 100h (256), valid")
          != std::string::npos);

    runs.assign(16, std::make_pair(1, 0x100));
    std::string rows = "Block map:\n";
    for (int i = 0; i < 8; i++)
        rows += "1h (1) blocks of 100h (256)\n";
    CHECK(infoOfBlockMap(runs).find(rows + "and 8 more\nBlock map size: 1000h, valid") != std::string::npos);
}

TEST_CASE("A block map with more bytes than 32 or 64 bits can count doesn't fit its volume")
{
    std::vector<std::pair<UINT32, UINT32>> runs(1, std::make_pair(0x100001, 0x1000));
    CHECK(infoOfBlockMap(runs).find("Number of blocks: 100001h (1048577)\n"
                                    "  invalid\n"
                                    "  should be 1h (1)\n"
                                    "Block size: 1000h (4096), valid")
          != std::string::npos);
    runs[0] = std::make_pair(0x1000, 0x100001);
    CHECK(infoOfBlockMap(runs).find("Number of blocks: 1000h (4096), valid\n"
                                    "Block size: 100001h (1048577), invalid, should be 1h (1)")
          != std::string::npos);

    // These make 1000h in 64 bits
    runs.assign(4, std::make_pair(0x80000000, 0x80000000));
    runs.push_back(std::make_pair(1, 0x1000));
    CHECK(infoOfBlockMap(runs).find("Block map size: FFFFFFFFFFFFFFFFh, invalid, should be 1000h")
          != std::string::npos);
}

TEST_CASE("A block map ends at a run without blocks or length, or with the header")
{
    std::vector<std::pair<UINT32, UINT32>> runs(2, std::make_pair(1, 0x800));
    size_t cutAfter = 0;
    SUBCASE("A run without blocks")
    {
        runs.push_back(std::make_pair(0, 0x100));
    }
    SUBCASE("A run without a length")
    {
        runs.push_back(std::make_pair(8, 0));
    }
    SUBCASE("The end of the header")
    {
        cutAfter = 2;
    }
    runs.push_back(std::make_pair(1, 0x800));
    CHECK(infoOfBlockMap(runs, cutAfter).find("Block map size: 1000h, valid") != std::string::npos);
}

TEST_CASE("A volume of revision 1 with an alignment needs the attribute that says it has one")
{
    const UINT32 others = 0xFEFF & ~EFI_FVB_ALIGNMENT_CAP;
    const struct {
        UINT8 revision;
        UINT32 attributes;
        bool isReported;
    } cases[] = {
        { 1, others | EFI_FVB_ALIGNMENT_2, true },
        { 1, others | EFI_FVB_ALIGNMENT_64K, true },
        { 1, others | EFI_FVB_ALIGNMENT_2 | EFI_FVB_ALIGNMENT_CAP, false },
        { 1, others, false },
        { 2, others | EFI_FVB_ALIGNMENT_2, false }, // Bit 15 isn't defined there
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string volume = ffsVolume({ ffsFile(0x51, EFI_FV_FILETYPE_FREEFORM, "") }, 0x1000);
        volume[offsetof(EFI_FIRMWARE_VOLUME_HEADER, Revision)] = (char)cases[i].revision;
        put(volume, offsetof(EFI_FIRMWARE_VOLUME_HEADER, Attributes), cases[i].attributes, 4);
        sumVolumeHeader(volume);
        const UByteArray image = toBytes(volume);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(itemsWithMessage(parser, VolumeMessages::AlignmentWithoutCapability)
              == std::vector<UModelIndex>((size_t)cases[i].isReported, firstItem(model, Types::Volume)));
        CHECK(countItems(model, Types::File) == 1);
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_SUITE_END();

}
