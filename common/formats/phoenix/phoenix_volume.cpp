/* phoenix_volume.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of Phoenix SecureCore firmware from before its move to FFS volumes. The flash consists of ranges, which
 a file in one of them lists, and the ranges with files hold them without a volume header.
 */

#include "phoenix_volume.h"

#include <cstddef>
#include <string>
#include <vector>

#include "../../bytereader.h"
#include "../../iteminfo.h"
#include "../../messages.h"
#include "../../parsercontext.h"
#include "../../rawarea.h"
#include "../../records.h"
#include "../../types.h"
#include "../../utility.h"
#include "../uefi/uefi_vss.h"
#include "../uefi/uefi_file.h"
#include "../uefi/uefi_section.h"

#define ADDRESS_SPACE_SIZE 0x100000000ULL

// The end of the flash is looked for at every erase block, and the files are walked for each of them. The chipset
// maps at most 16 MB of flash below 4 GB, which bounds that search too
#define FLASH_BLOCK_SIZE   0x10000
#define MAX_FLASH_SIZE     0x1000000
#define MAX_DIRECTORIES    16
#define MAX_RANGES         64
#define MAX_ALIGNMENT_FILL 15 // Blank bytes between two files, which are no padding of their own

// The name field of the directory's file
static const UByteArray DIRECTORY_NAME("volumedi\xFFr.bin2", 16);

// The GUIDs of ranges with known contents
static const UByteArray FILES_GUID_A // FED91FBA-D37B-4EEA-8729-2EF29FB37A78
    ("\xBA\x1F\xD9\xFE\x7B\xD3\xEA\x4E\x87\x29\x2E\xF2\x9F\xB3\x7A\x78", 16);
static const UByteArray FILES_GUID_B // FED920BA-D37B-4EEA-8729-2EF29FB37A78
    ("\xBA\x20\xD9\xFE\x7B\xD3\xEA\x4E\x87\x29\x2E\xF2\x9F\xB3\x7A\x78", 16);
static const UByteArray VARIABLES_GUID_A // C02310D0-D754-4539-B0CF-9F9F2618D4A9
    ("\xD0\x10\x23\xC0\x54\xD7\x39\x45\xB0\xCF\x9F\x9F\x26\x18\xD4\xA9", 16);
static const UByteArray VARIABLES_GUID_B // 72F22B11-CEAB-42E2-958A-0DA1622D94E3
    ("\x11\x2B\xF2\x72\xAB\xCE\xE2\x42\x95\x8A\x0D\xA1\x62\x2D\x94\xE3", 16);
static const UByteArray BLOCKS_GUID // FD21E8FD-2525-4A95-BB90-47EC5763FF9E
    ("\xFD\xE8\x21\xFD\x25\x25\x95\x4A\xBB\x90\x47\xEC\x57\x63\xFF\x9E", 16);

enum RangeContents {
    Files,
    Variables,
    Blocks,
    OtherData,
};

// A range of the flash
struct PhoenixRange {
    RangeContents contents;
    UINT32 offset;
    UINT32 size;
    UINT32 address;
    EFI_GUID guid;
};

static RangeContents rangeContents(const EFI_GUID & rangeGuid)
{
    const UByteArray guid(reinterpret_cast<const char*>(&rangeGuid), sizeof(rangeGuid));
    if (guid == FILES_GUID_A || guid == FILES_GUID_B)
        return Files;
    if (guid == VARIABLES_GUID_A || guid == VARIABLES_GUID_B)
        return Variables;
    return guid == BLOCKS_GUID ? Blocks : OtherData;
}

// Reads the header of a file that ends before the given place, with a right checksum
static bool readFileHeader(const ByteReader & reader, const UINT32 offset, const UINT32 end,
                           PHOENIX_FILE_HEADER & header)
{
    if (!reader.read(offset, header) || header.State != PHOENIX_FILE_STATE)
        return false;
    const UINT32 size = uint24ToUint32(header.Size);
    if (size < sizeof(header) || (UINT64)offset + size > end)
        return false;
    const UINT8 sum = calculateSum8(reinterpret_cast<const UINT8*>(&header), sizeof(header));
    return (UINT8)(sum - header.State - header.DataChecksum) == 0;
}

static UINT32 skipBlankBytes(const UByteArray & data, UINT32 offset, const UINT32 end)
{
    while (offset < end && (UINT8)data.at((int)offset) == ERASED_BYTE)
        offset++;
    return offset;
}

// Whether nothing but files and blank bytes is in a range
static bool holdsOnlyFiles(const UByteArray & data, const UINT32 offset, const UINT32 size)
{
    const ByteReader reader(data);
    const UINT32 end = offset + size;
    UINT32 next = skipBlankBytes(data, offset, end);
    while (next < end) {
        PHOENIX_FILE_HEADER header;
        if (!readFileHeader(reader, next, end, header))
            return false;
        next = skipBlankBytes(data, next + uint24ToUint32(header.Size), end);
    }
    return true;
}

static bool isDirectoryHeader(const PHOENIX_DIRECTORY_HEADER & header, const UINT32 bodySize)
{
    if (header.Revision != PHOENIX_DIRECTORY_REVISION
        || header.HeaderSize != sizeof(header)
        || header.Size <= sizeof(header)
        || header.Size > bodySize)
        return false;
    const UINT32 entriesSize = header.Size - (UINT32)sizeof(header);
    return entriesSize % sizeof(PHOENIX_DIRECTORY_ENTRY) == 0
        && entriesSize / sizeof(PHOENIX_DIRECTORY_ENTRY) <= MAX_RANGES;
}

// Reads the entries of a directory, whose ranges have to follow each other up to 4 GB
static bool readDirectory(const UByteArray & data, const UINT32 fileOffset,
                          std::vector<PHOENIX_DIRECTORY_ENTRY> & entries)
{
    const ByteReader reader(data);
    PHOENIX_FILE_HEADER file;
    PHOENIX_DIRECTORY_HEADER header;
    const UINT32 offset = fileOffset + (UINT32)sizeof(file);
    if (!readFileHeader(reader, fileOffset, (UINT32)data.size(), file)
        || uint24ToUint32(file.Size) < sizeof(file) + sizeof(header)
        || !reader.read(offset, header))
        return false;
    const UINT32 bodySize = uint24ToUint32(file.Size) - (UINT32)sizeof(file);
    if (!isDirectoryHeader(header, bodySize))
        return false;
    const UByteArray body = data.mid(offset, bodySize);
    if (calculateChecksum8(reinterpret_cast<const UINT8*>(body.constData()), bodySize) != file.DataChecksum)
        return false;

    entries.clear();
    UINT64 end = 0;
    for (UINT32 at = sizeof(header); at < header.Size; at += sizeof(PHOENIX_DIRECTORY_ENTRY)) {
        PHOENIX_DIRECTORY_ENTRY entry;
        if (!reader.read((UINT64)offset + at, entry) || entry.Size == 0)
            return false;
        if (!entries.empty() && entry.Address != end)
            return false;
        end = (UINT64)entry.Address + entry.Size;
        entries.push_back(entry);
    }
    return end == ADDRESS_SPACE_SIZE && end - entries[0].Address <= MAX_FLASH_SIZE;
}

// The ranges when the flash ends at the given offset, none when one that should hold files holds anything else.
// Ranges outside the data are left out, as it can start behind the start of the flash
static std::vector<PhoenixRange> rangesBefore(const UByteArray & data, const UINT64 flashEnd,
                                              const std::vector<PHOENIX_DIRECTORY_ENTRY> & entries)
{
    std::vector<PhoenixRange> ranges;
    for (size_t i = 0; i < entries.size(); i++) {
        const PHOENIX_DIRECTORY_ENTRY & entry = entries[i];
        const UINT64 distance = ADDRESS_SPACE_SIZE - entry.Address; // To the end of the flash
        if (distance > flashEnd || flashEnd - distance + entry.Size > (UINT64)data.size())
            continue;
        PhoenixRange range;
        range.contents = rangeContents(entry.Guid);
        range.offset = (UINT32)(flashEnd - distance);
        range.size = entry.Size;
        range.address = entry.Address;
        range.guid = entry.Guid;
        if (range.contents == Files && !holdsOnlyFiles(data, range.offset, range.size))
            return std::vector<PhoenixRange>();
        ranges.push_back(range);
    }
    return ranges;
}

static bool isInRangeOfFiles(const std::vector<PhoenixRange> & ranges, const UINT32 offset)
{
    for (size_t i = 0; i < ranges.size(); i++) {
        const PhoenixRange & range = ranges[i];
        if (range.contents == Files && offset >= range.offset && offset - range.offset < range.size)
            return true;
    }
    return false;
}

// An image has one directory, anything else of its name fails the checks
static bool findDirectory(const UByteArray & data, UINT32 & offset, std::vector<PHOENIX_DIRECTORY_ENTRY> & entries)
{
    const int nameOffset = offsetof(PHOENIX_FILE_HEADER, Name);
    int found = data.indexOf(DIRECTORY_NAME, nameOffset);
    for (int i = 0; found >= 0 && i < MAX_DIRECTORIES; i++) {
        offset = (UINT32)(found - nameOffset);
        if (readDirectory(data, offset, entries))
            return true;
        found = data.indexOf(DIRECTORY_NAME, found + 1);
    }
    return false;
}

// The directory holds addresses only. It lies in one of the ranges itself, which leaves few places for the end of
// the flash, and the files in all the ranges tell the right one of them
static std::vector<PhoenixRange> findRanges(const UByteArray & data, const UINT32 imageOffset)
{
    UINT32 directoryOffset = 0;
    std::vector<PHOENIX_DIRECTORY_ENTRY> entries;
    if (!findDirectory(data, directoryOffset, entries))
        return std::vector<PhoenixRange>();
    const UINT64 directoryInImage = (UINT64)imageOffset + directoryOffset;
    const UINT64 firstEnd = directoryInImage + FLASH_BLOCK_SIZE;
    const UINT64 lastEnd = directoryInImage + ADDRESS_SPACE_SIZE - entries[0].Address;
    for (UINT64 end = firstEnd - firstEnd % FLASH_BLOCK_SIZE; end <= lastEnd; end += FLASH_BLOCK_SIZE) {
        const std::vector<PhoenixRange> ranges = rangesBefore(data, end - imageOffset, entries);
        if (isInRangeOfFiles(ranges, directoryOffset))
            return ranges;
    }
    return std::vector<PhoenixRange>();
}

// The name of a file, empty when it has a GUID. Some names have no FFh byte, but zeros behind them
static UString fileNameText(const EFI_GUID & name)
{
    static const size_t markOffset = 8;
    std::string field(reinterpret_cast<const char*>(&name), sizeof(name));
    const bool isMarked = field[markOffset] == '\xFF';
    if (isMarked)
        field.erase(markOffset, 1);
    const size_t length = field.find('\0');
    const bool isEnded = length != std::string::npos;
    if (length == 0 || (!isEnded && !isMarked))
        return UString();
    if (isEnded && field.find_first_not_of('\0', length) != std::string::npos)
        return UString();
    const std::string text = field.substr(0, length);
    for (size_t i = 0; i < text.size(); i++) {
        if (text[i] < ' ' || text[i] > '~')
            return UString();
    }
    return UString(text.c_str());
}

bool isPhoenixFile(const TreeModel* model, const UModelIndex & index)
{
    const UModelIndex parent = model->parent(index);
    return model->type(index) == Types::File
        && parent.isValid()
        && model->type(parent) == Types::Volume
        && model->subtype(parent) == Subtypes::PhoenixVolume;
}

// The sum of the bytes in front of the checksum and behind it, as the value that makes all of them add up to 0
static UINT8 computedChecksum(const UByteArray & data, const UINT8 stored)
{
    const UINT8 sum = calculateSum8(reinterpret_cast<const UINT8*>(data.constData()), (UINT32)data.size());
    return (UINT8)(stored - sum);
}

static UModelIndex addFile(ParserContext & context, const UByteArray & volume, const UINT32 offset,
                           const UModelIndex & parent)
{
    TreeModel* model = context.model;
    PHOENIX_FILE_HEADER header = { };
    (void)ByteReader(volume).read(offset, header);
    const UINT32 headerSize = sizeof(header);
    const UByteArray body = volume.mid(offset + headerSize, uint24ToUint32(header.Size) - headerSize);
    const bool isPadding = header.Type == EFI_FV_FILETYPE_PAD;
    const UString fileName = fileNameText(header.Name);

    bool isValid = true;
    ItemInfo info;
    if (fileName.isEmpty())
        info.text("File GUID", guidToUString(header.Name, false));
    else
        info.text("File name", fileName);
    info.hex("Type", header.Type, 2);
    info.hex("Attributes", header.Attributes, 2);
    info.hex("State", header.State, 2);
    info.checksum("Header checksum", header.HeaderChecksum, header.HeaderChecksum, 2);
    if (isPadding) {
        info.hex("Data checksum", header.DataChecksum, 2); // It isn't one of the data
    }
    else {
        const UINT8 computed =
            calculateChecksum8(reinterpret_cast<const UINT8*>(body.constData()), (UINT32)body.size());
        isValid = info.checksum("Data checksum", header.DataChecksum, computed, 2);
    }

    UString name = fileName;
    if (isPadding)
        name = UString("Padding file");
    else if (fileName.isEmpty())
        name = guidToUString(header.Name);
    const UModelIndex index = model->addItem(offset, Types::File, header.Type, name, UString(), info.toString(),
                                             volume.mid(offset, headerSize), body, UByteArray(), parent);
    FILE_RECORD fileRecord = { };
    fileRecord.emptyByte = ERASED_BYTE;
    fileRecord.guid = header.Name;
    model->addRecord(index, fileRecord);
    if (!isValid)
        context.msgError(PhoenixMessages::FileChecksumInvalid,
                         UString("Data checksum of the Phoenix file is invalid"), index);
    return index;
}

static void addFiles(ParserContext & context, const UByteArray & volume, const UModelIndex & index)
{
    TreeModel* model = context.model;
    const UINT32 size = (UINT32)volume.size();
    UModelIndex file;
    UINT32 offset = 0;
    while (offset < size) {
        if (context.hasMaxItems(index)) {
            addPadding(model, offset, volume.mid(offset), index);
            return;
        }
        const UINT32 next = skipBlankBytes(volume, offset, size);
        const UByteArray blank = volume.mid(offset, next - offset);
        if (next == size) {
            model->addItem(offset, Types::FreeSpace, 0, UString("Volume free space"), UString(), UString(),
                           UByteArray(), blank, UByteArray(), index);
            return;
        }
        // A few blank bytes align the data of the next file
        if (file.isValid() && blank.size() <= MAX_ALIGNMENT_FILL)
            model->setAlignmentBytes(file, blank);
        else if (!blank.isEmpty())
            addPadding(model, offset, blank, index);
        file = addFile(context, volume, next, index);
        offset = next + model->fullSize(file);
    }
}

// The list of ranges in the directory's file
static void parseDirectory(TreeModel* model, const UModelIndex & file,
                           const std::vector<PHOENIX_DIRECTORY_ENTRY> & entries)
{
    const UByteArray body = model->body(file);
    const UINT32 entrySize = sizeof(PHOENIX_DIRECTORY_ENTRY);
    PHOENIX_DIRECTORY_HEADER header;
    if (!ByteReader(body).read(0, header))
        return;
    const UINT32 tableSize = header.Size;
    const UINT32 fileHeaderSize = model->headerSize(file);
    ItemInfo info;
    info.number("Revision", header.Revision);
    info.number("Ranges", entries.size());
    const UModelIndex index =
        model->addItem(fileHeaderSize, Types::PhoenixFlashDirectory, 0, UString("Phoenix flash directory"),
                       UString(), info.toString(), body.left(sizeof(header)),
                       body.mid(sizeof(header), tableSize - (int)sizeof(header)), UByteArray(), file);
    for (size_t i = 0; i < entries.size(); i++) {
        const UINT32 offset = (UINT32)(sizeof(header) + i * entrySize);
        ItemInfo entryInfo;
        entryInfo.hex("Address", entries[i].Address, 8);
        entryInfo.size("Size", entries[i].Size);
        model->addItem(offset, Types::PhoenixFlashDirectoryEntry, 0, guidToUString(entries[i].Guid), UString(),
                       entryInfo.toString(), body.mid(offset, entrySize), UByteArray(), UByteArray(), index);
    }
    if (tableSize < (UINT32)body.size())
        addPadding(model, fileHeaderSize + tableSize, body.mid(tableSize), file);
}

static void parseVolume(ParserContext & context, const UByteArray & volume, const PhoenixRange & range,
                        const UINT32 localOffset, const UModelIndex & parent)
{
    TreeModel* model = context.model;
    ItemInfo info;
    info.text("Volume GUID", guidToUString(range.guid, false));
    info.hex("Address", range.address, 8);
    const UModelIndex index =
        model->addItem(localOffset, Types::Volume, Subtypes::PhoenixVolume, guidToUString(range.guid), UString(),
                       info.toString(), UByteArray(), volume, UByteArray(), parent);
    addFiles(context, volume, index);
    for (int i = 0; i < model->rowCount(index); i++) {
        const UModelIndex child = model->index(i, 0, index);
        std::vector<PHOENIX_DIRECTORY_ENTRY> entries;
        const bool isDirectory = readDirectory(volume, model->offset(child), entries);
        if (isDirectory && context.hasRoomForItems(entries.size(), child))
            parseDirectory(model, child, entries);
        else if (!isDirectory
                 && model->type(child) == Types::File
                 && model->subtype(child) != PHOENIX_FILETYPE_FLASH_CODE)
            (void)parseFileBody(context, child);
    }
}

// The headers of the variables in a range, or false for one that is blank or holds anything that doesn't fit
static bool readVariables(const ByteReader & reader, UINT16 & listSize,
                          std::vector<PHOENIX_VARIABLE_HEADER> & headers)
{
    UINT16 count = 0;
    if (!reader.read(0, listSize) || listSize < sizeof(listSize) + sizeof(EFI_GUID))
        return false;
    const UINT32 guidsSize = listSize - (UINT32)sizeof(listSize);
    if (guidsSize % sizeof(EFI_GUID) != 0 || !reader.read(listSize, count))
        return false;
    UINT32 offset = listSize + (UINT32)sizeof(count);
    for (UINT32 i = 0; i < count; i++) {
        PHOENIX_VARIABLE_HEADER header;
        if (!reader.read(offset, header) || header.DataOffset < sizeof(header) + sizeof(UINT16))
            return false;
        if (header.Size < header.DataOffset || !reader.fits(offset, header.Size))
            return false;
        if (header.Guid == 0 || header.Guid > guidsSize / sizeof(EFI_GUID))
            return false;
        headers.push_back(header);
        offset += header.Size;
    }
    return true;
}

static void parseVariables(ParserContext & context, const UByteArray & data, const PhoenixRange & range,
                           const UINT32 localOffset, const UModelIndex & parent)
{
    const ByteReader reader(data);
    UINT16 listSize = 0;
    std::vector<PHOENIX_VARIABLE_HEADER> headers;
    if (!readVariables(reader, listSize, headers))
        return;
    TreeModel* model = context.model;
    const UINT32 start = listSize + (UINT32)sizeof(UINT16);
    ItemInfo info;
    info.hex("Address", range.address, 8);
    info.number("Vendor GUIDs", (listSize - sizeof(listSize)) / sizeof(EFI_GUID));
    info.number("Variables", headers.size());
    const bool isStoreValid = computedChecksum(data, 0) == 0;
    info.result("Checksum", isStoreValid);
    const UModelIndex index =
        model->addItem(localOffset, Types::PhoenixVariableStore, 0, UString("Phoenix variable store"), UString(),
                       info.toString(), data.left(start), data.mid(start), UByteArray(), parent);
    if (!isStoreValid)
        context.msgError(PhoenixMessages::VariableStoreChecksumInvalid,
                         UString("Phoenix variable store checksum is invalid"), index);
    if (!context.hasRoomForItems(headers.size(), index))
        return;
    UINT32 offset = start;
    for (size_t i = 0; i < headers.size(); i++) {
        const PHOENIX_VARIABLE_HEADER & header = headers[i];
        const UByteArray variable = data.mid(offset, header.Size);
        const UByteArray name = variable.mid(sizeof(header), header.DataOffset - (int)sizeof(header));
        EFI_GUID guid = { };
        (void)reader.read(sizeof(listSize) + (header.Guid - 1) * sizeof(EFI_GUID), guid);
        ItemInfo variableInfo;
        variableInfo.text("Vendor GUID", guidToUString(guid, false));
        variableInfo.add(vssAttributesInfo(header.Attributes));
        variableInfo.hex("Unknown", header.Unknown, 2);
        const bool isValid =
            variableInfo.checksum("Checksum", header.Checksum, computedChecksum(variable, header.Checksum), 2);
        const UModelIndex item =
            model->addItem(offset, Types::PhoenixVariableEntry, 0,
                           uFromUcs2(name.constData(), (size_t)name.size()), UString(), variableInfo.toString(),
                           variable.left(header.DataOffset), variable.mid(header.DataOffset), UByteArray(), index);
        if (!isValid)
            context.msgError(PhoenixMessages::VariableChecksumInvalid,
                             UString("Phoenix variable checksum is invalid"), item);
        offset += header.Size;
    }
    if (offset < (UINT32)data.size())
        addPadding(model, offset, data.mid(offset), index);
}

// The names of the blocks in a range, whose data has to follow the directory without gaps
static bool readBlocks(const ByteReader & reader, PHOENIX_BLOCKS_HEADER & header, std::vector<UString> & names)
{
    if (!reader.read(0, header)
        || header.Signature != PHOENIX_BLOCKS_SIGNATURE
        || header.Size < sizeof(header) + sizeof(PHOENIX_BLOCK_ENTRY)
        || !reader.fits(0, header.Size))
        return false;
    const UINT32 entriesSize = header.Size - (UINT32)sizeof(header);
    if (entriesSize % sizeof(PHOENIX_BLOCK_ENTRY) != 0)
        return false;
    UINT32 end = header.Size;
    for (UINT32 at = sizeof(header); at < header.Size; at += sizeof(PHOENIX_BLOCK_ENTRY)) {
        PHOENIX_BLOCK_ENTRY entry = { };
        (void)reader.read(at, entry);
        const std::string name(entry.Name, sizeof(entry.Name));
        if (entry.Offset != end || !reader.fits(end, entry.Size))
            return false;
        if (name.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ") != std::string::npos)
            return false;
        names.push_back(UString(name.c_str()));
        end += entry.Size;
    }
    return true;
}

// The range stays one item, as most hold a single block of a few bytes, so its info names the blocks
static void parseBlocks(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                        const UModelIndex & parent)
{
    PHOENIX_BLOCKS_HEADER header;
    std::vector<UString> names;
    if (!readBlocks(ByteReader(data), header, names))
        return;
    const UByteArray directory = data.left(header.Size);
    const UINT8 checksum = (UINT8)data.at(data.size() - 1); // Makes the whole range add up to 0
    ItemInfo info;
    info.names("Blocks", names);
    const bool isDirectoryValid =
        info.checksum("Directory checksum", header.Checksum, computedChecksum(directory, header.Checksum), 2);
    const bool isRangeValid = info.checksum("Checksum", checksum, computedChecksum(data, checksum), 2);
    const UModelIndex index =
        context.model->addItem(localOffset, Types::PhoenixBlockDirectory, 0, UString("Phoenix block directory"),
                               UString(), info.toString(), directory, data.mid(header.Size), UByteArray(), parent);
    if (!isDirectoryValid)
        context.msgError(PhoenixMessages::BlockDirectoryChecksumInvalid,
                         UString("Phoenix block directory checksum is invalid"), index);
    if (!isRangeValid)
        context.msgError(PhoenixMessages::BlocksChecksumInvalid,
                         UString("Checksum of the range with Phoenix blocks is invalid"), index);
}

// Adds the ranges with files as volumes, and those with variables and named blocks as tables. The others are
// searched like any raw area
bool parsePhoenixFlash(ParserContext & context, const UModelIndex & index)
{
    TreeModel* model = context.model;
    if (model->compressed(index))
        return false;
    const UINT32 headerSize = model->headerSize(index);
    const UByteArray data = model->body(index);
    const std::vector<PhoenixRange> ranges = findRanges(data, model->base(index) + headerSize);
    if (ranges.empty())
        return false;
    for (size_t i = 0; i < ranges.size(); i++) {
        const PhoenixRange & range = ranges[i];
        const UByteArray rangeData = data.mid(range.offset, range.size);
        const UINT32 localOffset = headerSize + range.offset;
        if (range.contents == Files)
            parseVolume(context, rangeData, range, localOffset, index);
        else if (range.contents == Variables)
            parseVariables(context, rangeData, range, localOffset, index);
        else if (range.contents == Blocks)
            parseBlocks(context, rangeData, localOffset, index);
    }
    parseGaps(context, index);
    return true;
}

USTATUS parsePhoenixCodeReference(ParserContext & context, const UByteArray & section, const UINT32 localOffset,
                                  const UModelIndex & parent, UModelIndex & index, const bool probe)
{
    PHOENIX_CODE_REFERENCE_SECTION reference;
    if (!ByteReader(section).read(sizeof(EFI_COMMON_SECTION_HEADER), reference))
        return U_INVALID_SECTION;
    if (probe)
        return U_SUCCESS;

    UString codeFile = fileNameText(reference.File);
    if (codeFile.isEmpty())
        codeFile = guidToUString(reference.File, false);
    ItemInfo info;
    info.hex("Type", PHOENIX_SECTION_CODE_REFERENCE, 2);
    info.text("Code file", codeFile);
    info.hex("Code address", reference.Address, 8);
    info.hex("Unknown", reference.Unknown, 4);
    const UINT32 headerSize = sizeof(EFI_COMMON_SECTION_HEADER) + sizeof(reference);
    index = context.model->addItem(localOffset, Types::Section, PHOENIX_SECTION_CODE_REFERENCE,
                                   sectionTypeToUString(PHOENIX_SECTION_CODE_REFERENCE) + UString(" section"),
                                   UString(), info.toString(), section.left(headerSize), section.mid(headerSize),
                                   UByteArray(), parent);
    return U_SUCCESS;
}
