/* intel_cse_fs_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the parser of the CSE file system.
 */

#include <cstddef>
#include <map>
#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffsparser.h"
#include "../../parserinvariants.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "../../utility.h"
#include "intel_cpd.h"
#include "intel_cse_extension.h"
#include "intel_cse_fs.h"
#include "intel_me_manifest.h"

namespace {

TEST_SUITE_BEGIN("intel_cse_fs");

static const size_t PAGE = CSE_FS_PAGE_SIZE;
static const size_t CHUNK = CSE_FS_CHUNK_SIZE;
static const UINT32 FILE_COUNT = 100;
static const UINT32 SYSTEM_CHUNKS = 8; // Enough for the entries of the files and of the chunks of one data page
static const size_t PAGE_HEADER = sizeof(CSE_FS_PAGE_HEADER);
static const size_t DATA_CHUNKS = PAGE_HEADER + CSE_FS_DATA_CHUNKS;      // Where they start in a data page
static const size_t SYSTEM_DATA = PAGE_HEADER + CSE_FS_SYSTEM_LIST_SIZE; // And those of a system page
static const size_t REGION_FILE_SYSTEM = 0x2000;                         // Where the region has its partition
static const size_t FILE_SYSTEM_SIZE = 0x8000;

// The CRC one bit at a time, as its definition has it
static UINT32 crcOf(const std::string & data)
{
    UINT32 crc = 0xFFFF;
    for (size_t i = 0; i < data.size() * 8; i++) {
        const UINT32 bit = ((UINT8)data[i / 8] >> (7 - i % 8)) & 1;
        const UINT32 top = crc >> 15;
        crc = (crc << 1) & 0xFFFF;
        if (top != bit)
            crc ^= 0x1021;
    }
    return crc;
}

static std::string chunkOf(const std::string & data, const UINT32 number)
{
    std::string chunk = padTo(data, CHUNK, '\0');
    std::string covered = chunk + std::string(2, '\0');
    put(covered, CHUNK, number, 2);
    chunk.resize(CHUNK + 2);
    put(chunk, CHUNK, crcOf(covered), 2);
    return chunk;
}

// The checksum of a page header one bit at a time
static UINT32 headerChecksum(const std::string & page)
{
    const size_t size = offsetof(CSE_FS_PAGE_HEADER, Checksum);
    UINT32 crc = 1;
    for (size_t i = 0; i < size * 8; i++) {
        const UINT32 bit = ((UINT8)page[i / 8] >> (7 - i % 8)) & 1;
        const UINT32 top = crc >> 7;
        crc = (crc << 1) & 0xFF;
        if (top != bit)
            crc ^= 7;
    }
    return crc;
}

static std::string pageHeader(const UINT32 sequenceNumber, const UINT32 firstChunk)
{
    std::string page(PAGE, '\xFF');
    put(page, offsetof(CSE_FS_PAGE_HEADER, Signature), CSE_FS_PAGE_SIGNATURE, 4);
    put(page, offsetof(CSE_FS_PAGE_HEADER, SequenceNumber), sequenceNumber, 4);
    put(page, offsetof(CSE_FS_PAGE_HEADER, FirstChunk), firstChunk, 2);
    put(page, offsetof(CSE_FS_PAGE_HEADER, Checksum), headerChecksum(page), 1);
    return page;
}

// A system page with the first chunks of the area given, whose list has them in this order
static std::string systemPage(const UINT32 sequenceNumber, const std::string & area)
{
    // What the list of a page has for the chunks 0 to 7
    static const UINT16 hidden[SYSTEM_CHUNKS] = { 0x0B5B, 0x0B5A, 0x3868, 0x2D3A, 0x1E0C, 0x0F5E, 0x3C6C, 0x293E };
    std::string page = pageHeader(sequenceNumber, 0);
    for (UINT32 i = 0; i < SYSTEM_CHUNKS && i * CHUNK < area.size(); i++) {
        put(page, PAGE_HEADER + i * 2, hidden[i], 2);
        page.replace(SYSTEM_DATA + i * (CHUNK + 2), CHUNK + 2, chunkOf(area.substr(i * CHUNK, CHUNK), i));
    }
    return page;
}

typedef std::map<UINT32, std::string> Files;

// The header and the table of a file system whose files stand one behind the other
static std::string systemArea(const Files & files)
{
    std::string area(SYSTEM_CHUNKS * CHUNK, '\0');
    put(area, offsetof(CSE_FS_VOLUME_HEADER, Signature), CSE_FS_VOLUME_SIGNATURE, 4);
    put(area, offsetof(CSE_FS_VOLUME_HEADER, Version), 1, 4);
    put(area, offsetof(CSE_FS_VOLUME_HEADER, Size), 0x3C00, 4);
    put(area, offsetof(CSE_FS_VOLUME_HEADER, FileCount), FILE_COUNT, 2);
    const size_t table = sizeof(CSE_FS_VOLUME_HEADER);
    UINT32 entry = FILE_COUNT;
    for (Files::const_iterator it = files.begin(); it != files.end(); ++it) {
        const UINT32 firstEntry = it->second.empty() ? CSE_FS_ENTRY_EMPTY : entry;
        put(area, table + it->first * 2, firstEntry, 2);
        for (size_t offset = 0; offset < it->second.size(); offset += CHUNK, entry++) {
            const size_t left = it->second.size() - offset;
            const size_t next = left <= CHUNK ? left : entry + 1;
            put(area, table + entry * 2, next, 2);
        }
    }
    return area;
}

static std::string dataPage(const UINT32 sequenceNumber, const Files & files)
{
    std::string page = pageHeader(sequenceNumber, SYSTEM_CHUNKS);
    size_t chunk = 0;
    for (Files::const_iterator it = files.begin(); it != files.end(); ++it) {
        for (size_t offset = 0; offset < it->second.size(); offset += CHUNK, chunk++) {
            page[PAGE_HEADER + chunk] = '\0';
            page.replace(DATA_CHUNKS + chunk * (CHUNK + 2), CHUNK + 2,
                         chunkOf(it->second.substr(offset, CHUNK), SYSTEM_CHUNKS + (UINT32)chunk));
        }
    }
    return page;
}

static std::string fileSystem(const Files & files)
{
    return dataPage(5, files) + std::string(PAGE, '\xFF') + systemPage(6, systemArea(files));
}

// An ME region with a code partition and this file system in a data partition of 8000h bytes
static std::string regionWith(const std::string & volume, const std::string & code = std::string())
{
    std::string file = meRegionFile(std::string(0x10, '\xFF'), 0x20);
    file.replace(0x1000, 0x1000, padTo(code, 0x1000, '\xFF'));
    const size_t entry = 0x50;
    file.replace(entry, 0x20, std::string(0x20, '\0'));
    file.replace(entry, 3, "MFS");
    put(file, entry + 8, REGION_FILE_SYSTEM, 4);
    put(file, entry + 12, FILE_SYSTEM_SIZE, 4);
    file[entry + 0x1C] = 1;
    put(file, 0x14, 2, 4);
    file[0x1B] = '\0';
    file[0x1B] = (char)calculateChecksum8(reinterpret_cast<const UINT8*>(file.data() + 0x10), 0x20);
    return file + padTo(volume, FILE_SYSTEM_SIZE, '\xFF');
}

static std::string pattern(const size_t size, const char first)
{
    std::string data(size, '\0');
    for (size_t i = 0; i < size; i++)
        data[i] = (char)(first + i % 50);
    return data;
}

static Files someFiles()
{
    Files files;
    files[CSE_FS_DEFAULT_FILES] = pattern(150, 'A');
    files[CSE_FS_VENDOR_FILES] = pattern(64, 'a');
    files[8] = std::string();
    files[40] = pattern(1, 'z');
    return files;
}

// A code partition whose manifest has this default files hash, and no module
static std::string codeWithDefaultFilesHash(const std::string & hash)
{
    std::string code = codePartition("FTPR", 2, CPD_EXT_TYPE_PARTITION_INFO, 0, 0x800);
    std::string systemInfo(CpdExtSystemInfoSizeWithoutHash + hash.size(), '\0');
    put(systemInfo, 0, CPD_EXT_TYPE_SYSTEM_INFO, 4);
    put(systemInfo, 4, systemInfo.size(), 4);
    systemInfo.replace(CpdExtSystemInfoHashOffset, hash.size(), hash);
    const size_t manifest = 0x40;
    const size_t manifestSize = sizeof(CPD_MANIFEST_HEADER) + 0x10 + systemInfo.size();
    code.replace(manifest + sizeof(CPD_MANIFEST_HEADER) + 0x10, systemInfo.size(), systemInfo);
    put(code, manifest + offsetof(CPD_MANIFEST_HEADER, Size), manifestSize / 4, 4);
    put(code, 0x14 + offsetof(CPD_ENTRY, Length), manifestSize, 4);
    return code;
}

TEST_CASE("The files of a CSE file system are shown with their numbers and sizes")
{
    const std::string file = regionWith(fileSystem(someFiles()));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(file)) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(toBytes(file)).empty());
    const UModelIndex volume = firstItem(model, Types::CseFileSystem);
    REQUIRE(volume.isValid());
    CHECK(model.type(model.parent(volume)) == Types::FptPartition);
    CHECK(model.base(volume) == REGION_FILE_SYSTEM);
    CHECK(model.fullSize(volume) == FILE_SYSTEM_SIZE);
    CHECK(model.packing(volume) == COMPRESSION_ALGORITHM_CHUNKS);
    CHECK(str(model.info(volume))
              .find("Version: 1h\nVolume size: 3C00h (15360)\nPage count: 4\nSystem pages: 1\n"
                    "Data pages: 1\nFile count: 3")
          != std::string::npos);
    const std::vector<std::string> items = childItems(model, volume);
    REQUIRE(items.size() == 3);
    CHECK(items[0] == "File 6 0h 96h");
    CHECK(items[1] == "File 7 96h 40h");
    CHECK(items[2] == "File 40 D6h 1h");
    CHECK(str(model.text(model.index(0, 0, volume))) == "Default files");
    CHECK(str(model.text(model.index(1, 0, volume))) == "Vendor files");
    CHECK(model.body(model.index(0, 0, volume)) == toBytes(pattern(150, 'A')));
    CHECK(model.body(model.index(2, 0, volume)) == toBytes("z"));
    CHECK_FALSE(hasMessage(parser, "CSE file system"));
}

TEST_CASE("The newest page with a chunk of a CSE file system counts")
{
    Files older = someFiles();
    older.erase(40);
    const struct {
        UINT32 sequenceNumber;
        int files;
    } cases[] = { { 8, 3 }, { 6, 2 } };
    for (size_t i = 0; i < 2; i++) {
        CAPTURE(i);
        const std::string current = systemPage(cases[i].sequenceNumber, systemArea(someFiles()));
        const std::string other = systemPage(7, systemArea(older));
        const std::string volume = dataPage(5, someFiles()) + current + other;
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(regionWith(volume))) == U_SUCCESS);
        const UModelIndex index = firstItem(model, Types::CseFileSystem);
        REQUIRE(index.isValid());
        CHECK(model.rowCount(index) == cases[i].files);
    }
}

TEST_CASE("Damaged chunks and files of a CSE file system are reported")
{
    const std::string good = fileSystem(someFiles());
    const char* const wrongChunks = "CSE file system chunks with a wrong checksum: 1";
    std::string damaged = good;
    damaged[DATA_CHUNKS + 3] ^= 1;
    std::string reserved = good; // Never written
    reserved.replace(DATA_CHUNKS, CHUNK + 2, std::string(CHUNK + 2, '\0'));
    std::string unmarked = good; // The second chunk of file 6 isn't there
    unmarked[PAGE_HEADER + 1] = '\xFF';
    const struct {
        const std::string & volume;
        bool wrongChunk;
        bool wrongFile;
        int files;
    } cases[] = { { damaged, true, false, 3 }, { reserved, false, false, 3 }, { unmarked, false, true, 2 } };
    for (size_t i = 0; i < 3; i++) {
        CAPTURE(i);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(regionWith(cases[i].volume))) == U_SUCCESS);
        CHECK(hasMessage(parser, wrongChunks) == cases[i].wrongChunk);
        CHECK(hasMessage(parser, "CSE file system files that can't be read: 1, the first has the number 6")
              == cases[i].wrongFile);
        CHECK(model.rowCount(firstItem(model, Types::CseFileSystem)) == cases[i].files);
    }
}

TEST_CASE("A wrong checksum in the header of a page is reported, and the page is read all the same")
{
    const std::string good = fileSystem(someFiles());
    const size_t erased = PAGE; // Its page has no header
    const struct {
        size_t offset;
        const char* message;
    } cases[] = {
        { offsetof(CSE_FS_PAGE_HEADER, EraseCount), "CSE file system pages with a wrong header checksum: 1" },
        { 2 * PAGE + offsetof(CSE_FS_PAGE_HEADER, Checksum),
          "CSE file system pages with a wrong header checksum: 1" },
        { offsetof(CSE_FS_PAGE_HEADER, Reserved), NULL },
        { erased, NULL },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string volume = good;
        volume[cases[i].offset] ^= 1;
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(regionWith(volume))) == U_SUCCESS);
        CHECK(model.rowCount(firstItem(model, Types::CseFileSystem)) == 3);
        CHECK(hasMessage(parser, "CSE file system pages") == (cases[i].message != NULL));
        if (cases[i].message != NULL)
            CHECK(hasMessage(parser, cases[i].message));
    }

    // A header with the checksum that the firmware computed for it
    std::string header(sizeof(CSE_FS_PAGE_HEADER), '\0');
    put(header, 0, CSE_FS_PAGE_SIGNATURE, 4);
    put(header, offsetof(CSE_FS_PAGE_HEADER, SequenceNumber), 5, 4);
    put(header, offsetof(CSE_FS_PAGE_HEADER, EraseCount), 0x12, 4);
    put(header, offsetof(CSE_FS_PAGE_HEADER, NextErasePage), 3, 2);
    put(header, offsetof(CSE_FS_PAGE_HEADER, FirstChunk), 0x2A, 2);
    CHECK(headerChecksum(header) == 0xC0);
}

static const UINT32 FOLDER_MODE = 0x13F9;
static const UINT32 FILE_MODE = 0x1A0;

static std::string namedRecord(const std::string & name, const UINT32 mode, const UINT32 size, const UINT32 offset)
{
    std::string record(sizeof(CSE_FS_NAMED_RECORD), '\0');
    record.replace(0, name.size(), name);
    put(record, offsetof(CSE_FS_NAMED_RECORD, Mode), mode, 2);
    put(record, offsetof(CSE_FS_NAMED_RECORD, Options), 9, 2);
    put(record, offsetof(CSE_FS_NAMED_RECORD, Size), size, 2);
    put(record, offsetof(CSE_FS_NAMED_RECORD, Owner), 3, 2);
    put(record, offsetof(CSE_FS_NAMED_RECORD, Group), 0x15F, 2);
    put(record, offsetof(CSE_FS_NAMED_RECORD, Offset), offset, 4);
    return record;
}

static std::string numberedRecord(const UINT32 number, const UINT32 size, const UINT32 options,
                                  const UINT32 offset)
{
    std::string record(sizeof(CSE_FS_NUMBERED_RECORD), '\0');
    put(record, offsetof(CSE_FS_NUMBERED_RECORD, Number), number, 4);
    put(record, offsetof(CSE_FS_NUMBERED_RECORD, Offset), offset, 4);
    put(record, offsetof(CSE_FS_NUMBERED_RECORD, Size), size, 2);
    put(record, offsetof(CSE_FS_NUMBERED_RECORD, Options), options, 2);
    return record;
}

static std::string fileList(const std::vector<std::string> & records, const std::string & data)
{
    std::string list(4, '\0');
    put(list, 0, records.size(), 4);
    for (size_t i = 0; i < records.size(); i++)
        list += records[i];
    return list + data;
}

// Two files with data in two folders, one inside the other, and an empty one
static const UINT32 NAMED_DATA = 4 + 7 * sizeof(CSE_FS_NAMED_RECORD);
static std::string namedFiles()
{
    return fileList(
        { namedRecord("folder", FOLDER_MODE, 0, NAMED_DATA), namedRecord("bup", FOLDER_MODE, 0, NAMED_DATA),
          namedRecord("fuse", FILE_MODE, 5, NAMED_DATA), namedRecord("none", FILE_MODE, 0, NAMED_DATA + 5),
          namedRecord("..", FOLDER_MODE, 0, NAMED_DATA + 5),
          namedRecord("twelve_chars", FILE_MODE, 3, NAMED_DATA + 5),
          namedRecord("..", FOLDER_MODE, 0, NAMED_DATA + 8) },
        "12345abc");
}

TEST_CASE("The default files are shown with their names and folders")
{
    Files files = someFiles();
    files[CSE_FS_DEFAULT_FILES] = namedFiles();
    const UByteArray image = toBytes(
        regionWith(fileSystem(files), codeWithDefaultFilesHash(reversedHash(namedFiles(), SHA256_HASH_SIZE))));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(image).empty());
    const UModelIndex list = itemNamed(model, UString("File 6"));
    REQUIRE(list.isValid());
    CHECK(model.headerSize(list) == (int)NAMED_DATA);
    CHECK(model.body(list) == toBytes("12345abc"));
    CHECK(str(model.info(list))
              .find("Contents: Default files\nFile count: 2\nEmpty files: 1\nDefault files hash: valid")
          != std::string::npos);
    REQUIRE(model.rowCount(list) == 2);
    const UModelIndex fuse = model.index(0, 0, list);
    CHECK(model.type(fuse) == Types::CseFile);
    CHECK(str(model.name(fuse)) == "fuse");
    CHECK(str(model.text(fuse)) == "/folder/bup/fuse");
    CHECK(model.offset(fuse) == NAMED_DATA);
    CHECK(model.body(fuse) == toBytes("12345"));
    CHECK(str(model.info(fuse)).find("Path: /folder/bup/fuse\nMode: 1A0h\nOwner: 3h\nGroup: 15Fh\nOptions: 0009h")
          != std::string::npos);
    const UModelIndex last = model.index(1, 0, list);
    CHECK(str(model.text(last)) == "/folder/twelve_chars");
    CHECK(model.body(last) == toBytes("abc"));
    CHECK(model.rowCount(itemNamed(model, UString("File 7"))) == 0);
}

TEST_CASE("Vendor files without names are shown with their numbers")
{
    const UINT32 dataAt = 4 + 3 * sizeof(CSE_FS_NUMBERED_RECORD);
    Files files = someFiles();
    files[CSE_FS_VENDOR_FILES] =
        fileList({ numberedRecord(0x1003A200, 1, 1, dataAt), numberedRecord(0x10059200, 0, 1, dataAt + 1),
                   numberedRecord(0x100389FF, 4, 0, dataAt + 1) },
                 "xabcd");
    const UByteArray image = toBytes(regionWith(fileSystem(files)));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(image).empty());
    const UModelIndex list = itemNamed(model, UString("File 7"));
    REQUIRE(model.rowCount(list) == 2);
    CHECK(model.headerSize(list) == (int)dataAt);
    const UModelIndex first = model.index(0, 0, list);
    const UModelIndex last = model.index(1, 0, list);
    CHECK(str(model.name(first)) == "File 1003A200h");
    CHECK(str(model.text(first)).empty());
    CHECK(model.body(first) == toBytes("x"));
    CHECK(str(model.info(first)).find("File number: 1003A200h\nOptions: 0001h (set by the vendor)")
          != std::string::npos);
    CHECK(str(model.info(last)).find("File number: 100389FFh\nOptions: 0000h (none)") != std::string::npos);
    CHECK(model.body(last) == toBytes("abcd"));
}

// A file in so many folders, each in the one before it
static std::string deepFolders(const UINT32 depth)
{
    std::vector<std::string> records(depth, namedRecord("d", FOLDER_MODE, 0, 0));
    records.push_back(namedRecord("f", FILE_MODE, 1, 4 + (2 * depth + 1) * sizeof(CSE_FS_NAMED_RECORD)));
    records.insert(records.end(), depth, namedRecord("..", FOLDER_MODE, 0, 0));
    return fileList(records, "x");
}

TEST_CASE("Default files whose table has a mistake are shown as a whole")
{
    static const UINT32 RECORD = sizeof(CSE_FS_NAMED_RECORD);
    const std::string good = namedFiles();
    const struct {
        size_t offset;
        std::string bytes;
    } changes[] = {
        { 0, std::string(4, '\0') },
        { 0, std::string(4, '\xFF') },
        { 0, std::string("\x06", 1) },
        { 4 + 2 * RECORD, std::string(12, '\0') }, // No name
        { 4 + 2 * RECORD + 1, "\x07" },            // Not printable
        { 4 + 2 * RECORD + 1, "\x7F" },            // Not printable either
        { 4 + 2 * RECORD + 6, "x" },               // Something behind the end of the name
        { 4 + 2 * RECORD + 1, "/" },
        { 4 + RECORD, std::string("..\0", 3) }, // One folder is left more often than entered
        { 4 + 4 * RECORD, "up" },               // One is never left
        { 4 + 3 * RECORD - 4, "\x01" },         // The data aren't where the last file ends
        { 4 + 5 * RECORD + offsetof(CSE_FS_NAMED_RECORD, Size), "\x02" }, // Bytes are left over
        { 4 + 5 * RECORD + offsetof(CSE_FS_NAMED_RECORD, Size), "\x04" }, // Behind the end
    };
    std::vector<std::string> lists;
    for (size_t i = 0; i < sizeof(changes) / sizeof(changes[0]); i++)
        lists.push_back(std::string(good).replace(changes[i].offset, changes[i].bytes.size(), changes[i].bytes));
    lists.push_back(deepFolders(CSE_FS_MAX_FOLDERS + 1));
    lists.push_back(std::string(3, '\0'));
    for (size_t i = 0; i <= lists.size(); i++) {
        CAPTURE(i);
        const bool isGood = i == lists.size();
        const std::string list = isGood ? deepFolders(CSE_FS_MAX_FOLDERS) : lists[i];
        Files files = someFiles();
        files[CSE_FS_DEFAULT_FILES] = list;
        const UByteArray image = toBytes(regionWith(fileSystem(files)));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        const UModelIndex index = itemNamed(model, UString("File 6"));
        REQUIRE(index.isValid());
        const int children = isGood ? 1 : 0;
        CHECK(model.rowCount(index) == children);
        CHECK(model.header(index) + model.body(index) == toBytes(list));
        CHECK((model.headerSize(index) != 0) == isGood);
    }
}

TEST_CASE("Files of a CSE file system that share chunks or run in circles are read once")
{
    std::string area = systemArea(someFiles());
    const size_t table = sizeof(CSE_FS_VOLUME_HEADER);
    put(area, table + 40 * 2, FILE_COUNT + 1, 2);               // Into file 6
    put(area, table + (FILE_COUNT + 3) * 2, FILE_COUNT + 3, 2); // File 7 goes on with itself
    const std::string volume = dataPage(5, someFiles()) + std::string(PAGE, '\xFF') + systemPage(6, area);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(regionWith(volume))) == U_SUCCESS);
    CHECK(model.rowCount(firstItem(model, Types::CseFileSystem)) == 1);
    CHECK(hasMessage(parser, "CSE file system files that can't be read: 2, the first has the number 7"));
}

TEST_CASE("A data partition without a whole CSE file system stays as it is")
{
    const std::string good = fileSystem(someFiles());
    std::string signature = good;
    signature[2 * PAGE + SYSTEM_DATA] ^= 1;
    std::string count = systemArea(someFiles());
    put(count, offsetof(CSE_FS_VOLUME_HEADER, FileCount), 0xFFFF, 2);
    std::string farChunk = good;
    put(farChunk, offsetof(CSE_FS_PAGE_HEADER, FirstChunk), 0xFFFF, 2);
    const std::string volumes[] = { good.substr(0, PAGE), good.substr(2 * PAGE), signature,
                                    dataPage(5, someFiles()) + systemPage(6, count), farChunk };
    for (size_t i = 0; i < 5; i++) {
        CAPTURE(i);
        const std::string file = regionWith(volumes[i]);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(file)) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(toBytes(file)).empty());
        CHECK_FALSE(firstItem(model, Types::CseFileSystem).isValid());
    }
}

TEST_CASE("The default files hash in the manifest of a CSE partition covers file 6 of the file system")
{
    const std::string data = someFiles()[CSE_FS_DEFAULT_FILES];
    const struct {
        std::string hash;
        const char* end; // Of the info
    } cases[] = {
        { reversedHash(data, SHA256_HASH_SIZE), "\nContents: Default files\nDefault files hash: valid" },
        { reversedHash(data, SHA384_HASH_SIZE), "\nContents: Default files\nDefault files hash: valid" },
        { reversedHash("others", SHA256_HASH_SIZE),
          "\nContents: Default files\nDefault files hash: not verified, no manifest has this one" },
        { std::string(SHA256_HASH_SIZE, '\0'), "\nContents: Default files" },
    };
    for (size_t i = 0; i < 4; i++) {
        CAPTURE(i);
        TreeModel model;
        FfsParser parser(&model);
        const std::string code = codeWithDefaultFilesHash(cases[i].hash);
        REQUIRE(parser.parse(toBytes(regionWith(fileSystem(someFiles()), code))) == U_SUCCESS);
        REQUIRE(itemNamed(model, UString("System Info")).isValid());
        const UModelIndex file = itemNamed(model, UString("File 6"));
        REQUIRE(file.isValid());
        const std::string info = str(model.info(file));
        CAPTURE(info);
        const size_t end = info.find("\nContents: ");
        REQUIRE(end != std::string::npos);
        CHECK(info.substr(end) == cases[i].end);
        CHECK(str(model.info(itemNamed(model, UString("File 7")))).find("hash") == std::string::npos);
    }
}

TEST_SUITE_END();

}
