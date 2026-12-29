/* intel_cse_fs.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of the CSE file system.
 */

#include "intel_cse_fs.h"

#include <algorithm>
#include <cstddef>
#include <string>
#include <vector>

#include "../../bytereader.h"
#include "../../iteminfo.h"
#include "../../parsercontext.h"
#include "../../types.h"
#include "../../utility.h"

static const UINT16 CRC16_POLYNOMIAL = 0x1021;
static const UINT16 CRC16_START = 0xFFFF;
static const UINT16 CRC14_MASK = 0x3FFF; // The numbers of chunks are hidden with a CRC of 14 bits
static const UINT16 CRC_TOP_BIT = 0x8000;
static const UINT32 BITS_PER_BYTE = 8;

static const UINT8 CRC8_POLYNOMIAL = 0x07;
static const UINT8 CRC8_START = 1;
static const UINT8 CRC8_TOP_BIT = 0x80;

// The checksum of a page header, over all fields in front of it
static UINT8 pageChecksum(const CSE_FS_PAGE_HEADER & header)
{
    const UINT8* bytes = reinterpret_cast<const UINT8*>(&header);
    UINT8 crc = CRC8_START;
    for (size_t i = 0; i < offsetof(CSE_FS_PAGE_HEADER, Checksum); i++) {
        crc ^= bytes[i];
        for (UINT32 bit = 0; bit < BITS_PER_BYTE; bit++) {
            const bool isSet = (crc & CRC8_TOP_BIT) != 0;
            crc = (UINT8)(crc << 1);
            if (isSet)
                crc ^= CRC8_POLYNOMIAL;
        }
    }
    return crc;
}

static UINT16 crc16Step(const UINT16 crc, const UINT8 value)
{
    UINT16 high = (UINT16)((value ^ (crc >> BITS_PER_BYTE)) << BITS_PER_BYTE);
    for (UINT32 bit = 0; bit < BITS_PER_BYTE; bit++) {
        const bool isSet = (high & CRC_TOP_BIT) != 0;
        high = (UINT16)(high << 1);
        if (isSet)
            high ^= CRC16_POLYNOMIAL;
    }
    return (UINT16)(high ^ (crc << BITS_PER_BYTE));
}

static UINT16 chunkChecksum(const CSE_FS_CHUNK & chunk, const UINT32 number)
{
    UINT16 crc = CRC16_START;
    for (size_t i = 0; i < sizeof(chunk.Data); i++)
        crc = crc16Step(crc, chunk.Data[i]);
    crc = crc16Step(crc, (UINT8)number);
    return crc16Step(crc, (UINT8)(number >> BITS_PER_BYTE));
}

// The list of a system page has each number combined with this value of the one before it
static UINT16 hidingValue(const UINT16 previousNumber)
{
    UINT16 crc = crc16Step(CRC14_MASK, (UINT8)previousNumber) & CRC14_MASK;
    crc = crc16Step(crc, (UINT8)(previousNumber >> BITS_PER_BYTE)) & CRC14_MASK;
    return crc;
}

// The places of the chunks in the partition, by their number. 0 stands for a chunk that isn't there
typedef std::vector<UINT32> ChunkPlaces;

struct CseFileSystem {
    CseFileSystem()
        : header(),
          pageCount(0),
          systemPages(0),
          dataPages(0),
          firstDataChunk(0),
          damagedChunks(0),
          damagedHeaders(0)
    { }

    CSE_FS_VOLUME_HEADER header;
    std::vector<UINT16> table;
    ChunkPlaces chunks;
    UINT32 pageCount;
    UINT32 systemPages;
    UINT32 dataPages;
    UINT32 firstDataChunk;
    UINT32 damagedChunks;
    UINT32 damagedHeaders;
};

// A page with its place, so that they can be read from the oldest to the newest
struct CsePage {
    UINT32 sequenceNumber;
    UINT32 offset;
    UINT32 firstChunk;

    bool operator<(const CsePage & other) const { return sequenceNumber < other.sequenceNumber; }
};

static std::vector<CsePage> findPages(const ByteReader & reader, UINT32 & damagedHeaders)
{
    std::vector<CsePage> pages;
    CSE_FS_PAGE_HEADER header;
    for (UINT64 offset = 0; reader.fits(offset, CSE_FS_PAGE_SIZE) && reader.read(offset, header);
         offset += CSE_FS_PAGE_SIZE) {
        if (header.Signature != CSE_FS_PAGE_SIGNATURE)
            continue;
        if (header.Checksum != pageChecksum(header))
            damagedHeaders++;
        const CsePage page = { header.SequenceNumber, (UINT32)offset, header.FirstChunk };
        pages.push_back(page);
    }
    std::stable_sort(pages.begin(), pages.end());
    return pages;
}

static void placeChunk(CseFileSystem & fileSystem, const UINT32 number, const UINT32 offset)
{
    if (number >= fileSystem.chunks.size())
        fileSystem.chunks.resize((size_t)number + 1, 0);
    fileSystem.chunks[number] = offset;
}

static void readSystemPage(const ByteReader & reader, const CsePage & page, CseFileSystem & fileSystem)
{
    const UINT64 listOffset = (UINT64)page.offset + sizeof(CSE_FS_PAGE_HEADER);
    UINT16 number = 0;
    for (UINT32 i = 0; i < CSE_FS_SYSTEM_CHUNKS; i++) {
        LE_UINT16 hidden = { };
        if (!reader.read(listOffset + i * sizeof(hidden), hidden)
            || hidden == CSE_FS_SYSTEM_LIST_END
            || hidden == CSE_FS_SYSTEM_LIST_BLANK)
            return;
        number = (UINT16)(hidingValue(number) ^ hidden);
        placeChunk(fileSystem, number, (UINT32)(listOffset + CSE_FS_SYSTEM_LIST_SIZE + i * sizeof(CSE_FS_CHUNK)));
    }
}

static void readDataPage(const ByteReader & reader, const CsePage & page, CseFileSystem & fileSystem)
{
    const UINT64 listOffset = (UINT64)page.offset + sizeof(CSE_FS_PAGE_HEADER);
    for (UINT32 i = 0; i < CSE_FS_DATA_CHUNKS; i++) {
        UINT8 mark;
        if (reader.read(listOffset + i, mark) && mark == CSE_FS_DATA_CHUNK_USED)
            placeChunk(fileSystem, page.firstChunk + i,
                       (UINT32)(listOffset + CSE_FS_DATA_CHUNKS + i * sizeof(CSE_FS_CHUNK)));
    }
}

// Adds the data of a chunk, and returns false if there is no such chunk. Chunks that a file reserves without
// writing them are zeros with a zero checksum
static bool readChunk(const ByteReader & reader, CseFileSystem & fileSystem, const UINT32 number,
                      UByteArray & data)
{
    CSE_FS_CHUNK chunk;
    if (number >= fileSystem.chunks.size()
        || fileSystem.chunks[number] == 0
        || !reader.read(fileSystem.chunks[number], chunk))
        return false;
    const UByteArray bytes(reinterpret_cast<const char*>(chunk.Data), sizeof(chunk.Data));
    const bool isReserved = chunk.Checksum == 0 && isUniformByte(bytes, 0);
    if (!isReserved && chunk.Checksum != chunkChecksum(chunk, number))
        fileSystem.damagedChunks++;
    data += bytes;
    return true;
}

static bool readFileSystem(const ByteReader & reader, CseFileSystem & fileSystem)
{
    const std::vector<CsePage> pages = findPages(reader, fileSystem.damagedHeaders);
    fileSystem.pageCount = (UINT32)(reader.size() / CSE_FS_PAGE_SIZE);
    for (size_t i = 0; i < pages.size(); i++) {
        if (pages[i].firstChunk == 0) {
            fileSystem.systemPages++;
            readSystemPage(reader, pages[i], fileSystem);
            continue;
        }
        if (fileSystem.dataPages == 0 || pages[i].firstChunk < fileSystem.firstDataChunk)
            fileSystem.firstDataChunk = pages[i].firstChunk;
        fileSystem.dataPages++;
        readDataPage(reader, pages[i], fileSystem);
    }

    // All system chunks stand in the pages, so a higher number is one of a malformed page
    if ((UINT64)fileSystem.firstDataChunk * sizeof(CSE_FS_CHUNK) > reader.size())
        return false;
    UByteArray system;
    for (UINT32 number = 0; number < fileSystem.firstDataChunk; number++) {
        // The table ends with entries of chunks that were never used
        if (!readChunk(reader, fileSystem, number, system))
            system += UByteArray(CSE_FS_CHUNK_SIZE, '\x00');
    }
    const ByteReader systemReader(system);
    if (!systemReader.read(0, fileSystem.header) || fileSystem.header.Signature != CSE_FS_VOLUME_SIGNATURE)
        return false;
    std::vector<LE_UINT16> table;
    const UINT64 tableOffset = sizeof(CSE_FS_VOLUME_HEADER);
    if (!systemReader.readArray(tableOffset, (systemReader.size() - tableOffset) / sizeof(UINT16), table))
        return false;
    fileSystem.table.assign(table.begin(), table.end());
    // Entries up to the size of a chunk are numbers of bytes, so no chunk can have one of them
    return fileSystem.header.FileCount > CSE_FS_CHUNK_SIZE && fileSystem.header.FileCount <= table.size();
}

// Reads the chunks of a file, and returns false when one isn't there or belongs to another file
static bool readFile(const ByteReader & reader, CseFileSystem & fileSystem, const UINT32 firstEntry,
                     std::vector<bool> & readEntries, UByteArray & data)
{
    const UINT32 fileCount = fileSystem.header.FileCount;
    UINT32 entry = firstEntry;
    while (entry >= fileCount && entry < fileSystem.table.size() && !readEntries[entry]) {
        readEntries[entry] = true;
        if (!readChunk(reader, fileSystem, entry - fileCount + fileSystem.firstDataChunk, data))
            return false;
        const UINT32 next = fileSystem.table[entry];
        if (next != 0 && next <= CSE_FS_CHUNK_SIZE) {
            data = data.left(data.size() - (int)(CSE_FS_CHUNK_SIZE - next));
            return true;
        }
        entry = next;
    }
    return false;
}

// A file with its bytes in the data of all files
struct CseFile {
    UINT32 number;
    UINT32 offset;
    UINT32 size;
};

// A file of the default or the vendor files
struct ListedFile {
    UString name;
    UString path;
    UINT32 offset;
    UINT32 size;
    UString info;
};

// Those that aren't empty, and the size of the table in front of their data
struct FileList {
    FileList() : tableSize(0), emptyFiles(0) { }

    std::vector<ListedFile> files;
    UINT32 tableSize;
    UINT32 emptyFiles;
};

static void addOptions(const UINT16 options, ItemInfo & info)
{
    // Every record of the vendor files has this bit
    static const char* const names[] = { "set by the vendor" };
    info.bits("Options", options, std::vector<const char*>(names, names + sizeof(names) / sizeof(names[0])), 4);
}

// Takes a file into the list, and returns false if its data don't start where those of the one before it end
static bool addListedFile(const ListedFile & file, UINT64 & dataEnd, FileList & list)
{
    if (file.size == 0) {
        list.emptyFiles++;
        return true;
    }
    if (file.offset != dataEnd)
        return false;
    dataEnd += file.size;
    list.files.push_back(file);
    return true;
}

template <typename Record> static bool readRecords(const ByteReader & reader, std::vector<Record> & records)
{
    LE_UINT32 count = { };
    return reader.read(0, count) && count != 0 && reader.readArray(sizeof(count), count, records);
}

template <typename Record> static UINT32 tableSizeOf(const std::vector<Record> & records)
{
    return (UINT32)(sizeof(LE_UINT32) + records.size() * sizeof(Record));
}

// The name of a record, or an empty string if it can't be one
static UString recordName(const CSE_FS_NAMED_RECORD & record)
{
    const std::string field(record.Name, sizeof(record.Name));
    const std::string name = field.substr(0, field.find('\0'));
    if (field.find_first_not_of('\0', name.size()) != std::string::npos)
        return UString();
    for (size_t i = 0; i < name.size(); i++) {
        if (name[i] <= ' ' || name[i] > '~' || name[i] == '/')
            return UString();
    }
    return UString(name.c_str());
}

static bool readNamedFiles(const ByteReader & reader, FileList & list)
{
    std::vector<CSE_FS_NAMED_RECORD> records;
    if (!readRecords(reader, records))
        return false;
    list.tableSize = tableSizeOf(records);
    UINT64 dataEnd = list.tableSize;
    std::vector<UString> folders(1); // The paths of the open ones, the outermost has no name
    for (size_t i = 0; i < records.size(); i++) {
        const CSE_FS_NAMED_RECORD & record = records[i];
        const UString name = recordName(record);
        if (name.isEmpty())
            return false;
        const UString path = folders.back() + UString("/") + name;
        if ((record.Mode & CSE_FS_FOLDER_MODE) == 0) {
            ItemInfo info;
            info.text("Path", path);
            info.hex("Mode", record.Mode);
            info.hex("Owner", record.Owner);
            info.hex("Group", record.Group);
            addOptions(record.Options, info);
            const ListedFile file = { name, path, record.Offset, record.Size, info.lines() };
            if (!addListedFile(file, dataEnd, list))
                return false;
        }
        else if (name != UString(CSE_FS_FOLDER_END)) {
            if (folders.size() > CSE_FS_MAX_FOLDERS)
                return false;
            folders.push_back(path);
        }
        else {
            folders.pop_back();
            if (folders.empty())
                return false;
        }
    }
    return folders.size() == 1 && dataEnd == reader.size();
}

static bool readNumberedFiles(const ByteReader & reader, FileList & list)
{
    std::vector<CSE_FS_NUMBERED_RECORD> records;
    if (!readRecords(reader, records))
        return false;
    list.tableSize = tableSizeOf(records);
    UINT64 dataEnd = list.tableSize;
    for (size_t i = 0; i < records.size(); i++) {
        const CSE_FS_NUMBERED_RECORD & record = records[i];
        ItemInfo info;
        info.hex("File number", record.Number, 8);
        addOptions(record.Options, info);
        const ListedFile file = { usprintf("File %Xh", (UINT32)record.Number), UString(), record.Offset,
                                  record.Size, info.lines() };
        if (!addListedFile(file, dataEnd, list))
            return false;
    }
    return dataEnd == reader.size();
}

// The files in the default or the vendor files. Nothing says which kind of records a list has. But all data have
// to be in the order of the records and without gaps, which only one kind can give. Of a list with a mistake,
// nothing is shown
static FileList readFileList(const UByteArray & data)
{
    const ByteReader reader(data);
    FileList named;
    if (readNamedFiles(reader, named))
        return named;
    FileList numbered;
    if (readNumberedFiles(reader, numbered))
        return numbered;
    return FileList();
}

static void addFile(ParserContext & context, const CseFile & file, const UByteArray & data,
                    const UModelIndex & parent)
{
    const UByteArray bytes = data.mid((int)file.offset, (int)file.size);
    FileList list;
    UString text;
    if (file.number == CSE_FS_DEFAULT_FILES)
        text = UString("Default files");
    else if (file.number == CSE_FS_VENDOR_FILES)
        text = UString("Vendor files");
    ItemInfo info;
    info.number("File number", file.number);
    if (!text.isEmpty()) {
        info.text("Contents", text);
        list = readFileList(bytes);
    }
    if (list.tableSize != 0) {
        info.number("File count", list.files.size());
        info.number("Empty files", list.emptyFiles);
    }
    const UModelIndex index = context.model->addItem(
        file.offset, Types::CseFile, 0, usprintf("File %u", file.number), text, info.lines(),
        bytes.left((int)list.tableSize), bytes.mid((int)list.tableSize), UByteArray(), parent);
    if (!context.hasRoomForItems(list.files.size(), index))
        return;
    for (size_t i = 0; i < list.files.size(); i++) {
        const ListedFile & listed = list.files[i];
        context.model->addItem(listed.offset, Types::CseFile, 0, listed.name, listed.path, listed.info,
                               UByteArray(), bytes.mid((int)listed.offset, (int)listed.size), UByteArray(), index);
    }
    if (file.number == CSE_FS_DEFAULT_FILES)
        context.verifyLater(ItemLists::CseDefaultFiles, index);
}

void parseCseFileSystem(ParserContext & context, const UByteArray & partition, const UModelIndex & parent)
{
    const ByteReader reader(partition);
    CseFileSystem fileSystem;
    if (!readFileSystem(reader, fileSystem))
        return;

    std::vector<CseFile> files;
    UByteArray data;
    std::vector<bool> readEntries(fileSystem.table.size(), false);
    UINT32 damagedFiles = 0;
    UINT32 firstDamaged = 0;
    for (UINT32 number = 0; number < fileSystem.header.FileCount; number++) {
        const UINT16 entry = fileSystem.table[number];
        if (entry == 0 || entry == CSE_FS_ENTRY_UNUSED || entry == CSE_FS_ENTRY_EMPTY)
            continue;
        UByteArray fileData;
        if (!readFile(reader, fileSystem, entry, readEntries, fileData)) {
            if (damagedFiles == 0)
                firstDamaged = number;
            damagedFiles++;
            continue;
        }
        const CseFile file = { number, (UINT32)data.size(), (UINT32)fileData.size() };
        files.push_back(file);
        data += fileData;
    }

    ItemInfo info;
    info.hex("Version", fileSystem.header.Version);
    info.size("Volume size", fileSystem.header.Size);
    info.number("Page count", fileSystem.pageCount);
    info.number("System pages", fileSystem.systemPages);
    info.number("Data pages", fileSystem.dataPages);
    info.number("File count", files.size());
    const UINT32 size = fileSystem.pageCount * CSE_FS_PAGE_SIZE;
    const UModelIndex index =
        context.model->addItem(0, Types::CseFileSystem, 0, UString("CSE file system"), UString(), info.lines(),
                               UByteArray(), partition.left((int)size), UByteArray(), parent);
    if ((UINT32)partition.size() > size)
        addPadding(context.model, size, partition.mid((int)size), parent);
    if (fileSystem.damagedChunks > 0)
        context.msgWarning(CseFsMessages::ChunksDamaged,
                           usprintf("CSE file system chunks with a wrong checksum: %u", fileSystem.damagedChunks),
                           index);
    if (fileSystem.damagedHeaders > 0)
        context.msgWarning(
            CseFsMessages::PageHeadersDamaged,
            usprintf("CSE file system pages with a wrong header checksum: %u", fileSystem.damagedHeaders), index);
    if (damagedFiles > 0)
        context.msgWarning(CseFsMessages::FilesDamaged,
                           usprintf("CSE file system files that can't be read: %u, ", damagedFiles)
                               + usprintf("the first has the number %u", firstDamaged),
                           index);
    if (files.empty())
        return;
    context.setUnpackedData(index, data, COMPRESSION_ALGORITHM_CHUNKS);
    for (size_t i = 0; i < files.size(); i++)
        addFile(context, files[i], data, index);
}
