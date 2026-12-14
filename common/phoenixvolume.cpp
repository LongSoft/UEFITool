/* phoenixvolume.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of older Phoenix SecureCore firmware, which FfsParser calls for raw areas.
 */

#include "phoenixvolume.h"

#include <string>

#include "ffsparser.h"
#include "nvram.h"
#include "types.h"
#include "utility.h"

// The name field of the directory's file
static const UByteArray PHOENIX_DIRECTORY_NAME("volumedi\xFFr.bin2", 16);

// The GUIDs of ranges with known contents
static const UByteArray PHOENIX_FILES_GUID_A // FED91FBA-D37B-4EEA-8729-2EF29FB37A78
    ("\xBA\x1F\xD9\xFE\x7B\xD3\xEA\x4E\x87\x29\x2E\xF2\x9F\xB3\x7A\x78", 16);
static const UByteArray PHOENIX_FILES_GUID_B // FED920BA-D37B-4EEA-8729-2EF29FB37A78
    ("\xBA\x20\xD9\xFE\x7B\xD3\xEA\x4E\x87\x29\x2E\xF2\x9F\xB3\x7A\x78", 16);
static const UByteArray PHOENIX_VARIABLES_GUID_A // C02310D0-D754-4539-B0CF-9F9F2618D4A9
    ("\xD0\x10\x23\xC0\x54\xD7\x39\x45\xB0\xCF\x9F\x9F\x26\x18\xD4\xA9", 16);
static const UByteArray PHOENIX_VARIABLES_GUID_B // 72F22B11-CEAB-42E2-958A-0DA1622D94E3
    ("\x11\x2B\xF2\x72\xAB\xCE\xE2\x42\x95\x8A\x0D\xA1\x62\x2D\x94\xE3", 16);
static const UByteArray PHOENIX_BLOCKS_GUID // FD21E8FD-2525-4A95-BB90-47EC5763FF9E
    ("\xFD\xE8\x21\xFD\x25\x25\x95\x4A\xBB\x90\x47\xEC\x57\x63\xFF\x9E", 16);

static UINT8 phoenixRangeContents(const EFI_GUID & rangeGuid)
{
    const UByteArray guid(reinterpret_cast<const char*>(&rangeGuid), sizeof(rangeGuid));
    if (guid == PHOENIX_FILES_GUID_A || guid == PHOENIX_FILES_GUID_B)
        return PhoenixFiles;
    if (guid == PHOENIX_VARIABLES_GUID_A || guid == PHOENIX_VARIABLES_GUID_B)
        return PhoenixVariables;
    return guid == PHOENIX_BLOCKS_GUID ? PhoenixBlocks : PhoenixOtherData;
}

bool readPhoenixFileHeader(const ByteReader & reader, const UINT32 offset, const UINT32 end,
                           PHOENIX_FILE_HEADER & header)
{
    if (!reader.read(offset, header)
        || header.State != PHOENIX_FILE_STATE
        || uint24ToUint32(header.Size) < sizeof(header)
        || (UINT64)offset + uint24ToUint32(header.Size) > end)
        return false;
    const UINT8 sum = calculateSum8(reinterpret_cast<const UINT8*>(&header), sizeof(header));
    return (UINT8)(sum - header.State - header.DataChecksum) == 0;
}

static UINT32 skipBlankBytes(const UByteArray & data, UINT32 offset, const UINT32 end)
{
    while (offset < end && data.at((int)offset) == '\xFF')
        offset++;
    return offset;
}

// Whether nothing but files and FFh bytes is in a range
static bool holdsPhoenixFiles(const UByteArray & data, const UINT32 offset, const UINT32 size)
{
    const ByteReader reader(data);
    const UINT32 end = offset + size;
    UINT32 next = skipBlankBytes(data, offset, end);
    while (next < end) {
        PHOENIX_FILE_HEADER header;
        if (!readPhoenixFileHeader(reader, next, end, header))
            return false;
        next = skipBlankBytes(data, next + uint24ToUint32(header.Size), end);
    }
    return true;
}

// Reads the entries of a directory, whose ranges have to follow each other up to 4 GB
static bool readPhoenixDirectory(const UByteArray & data, const UINT32 fileOffset,
                                 std::vector<PHOENIX_DIRECTORY_ENTRY> & entries)
{
    const ByteReader reader(data);
    PHOENIX_FILE_HEADER file;
    PHOENIX_DIRECTORY_HEADER directory;
    const UINT32 offset = fileOffset + (UINT32)sizeof(file);
    if (!readPhoenixFileHeader(reader, fileOffset, (UINT32)data.size(), file)
        || uint24ToUint32(file.Size) < sizeof(file) + sizeof(directory)
        || !reader.read(offset, directory))
        return false;
    const UINT32 bodySize = uint24ToUint32(file.Size) - (UINT32)sizeof(file);
    if (directory.Revision != PHOENIX_DIRECTORY_REVISION
        || directory.HeaderSize != sizeof(directory)
        || directory.Size <= sizeof(directory)
        || directory.Size > bodySize
        || (directory.Size - sizeof(directory)) % sizeof(PHOENIX_DIRECTORY_ENTRY) != 0
        || (directory.Size - sizeof(directory)) / sizeof(PHOENIX_DIRECTORY_ENTRY) > MAX_PHOENIX_RANGES)
        return false;
    const UByteArray body = data.mid(offset, bodySize);
    if (calculateChecksum8(reinterpret_cast<const UINT8*>(body.constData()), bodySize) != file.DataChecksum)
        return false;

    entries.clear();
    UINT64 end = 0;
    for (UINT32 at = sizeof(directory); at < directory.Size; at += sizeof(PHOENIX_DIRECTORY_ENTRY)) {
        PHOENIX_DIRECTORY_ENTRY entry;
        if (!reader.read((UINT64)offset + at, entry)
            || entry.Size == 0
            || (!entries.empty() && entry.Address != end))
            return false;
        end = (UINT64)entry.Address + entry.Size;
        entries.push_back(entry);
    }
    return end == 0x100000000ULL && end - entries[0].Address <= MAX_PHOENIX_FLASH_SIZE;
}

// The ranges when the flash ends at the given offset, none when one that should hold files holds anything else.
// Ranges outside the data are left out, as it can start behind the start of the flash
static std::vector<PHOENIX_RANGE> phoenixRangesBefore(const UByteArray & data, const UINT64 flashEnd,
                                                      const std::vector<PHOENIX_DIRECTORY_ENTRY> & entries)
{
    std::vector<PHOENIX_RANGE> ranges;
    for (size_t i = 0; i < entries.size(); i++) {
        const UINT64 distance = 0x100000000ULL - entries[i].Address; // To the end of the flash
        if (distance > flashEnd || flashEnd - distance + entries[i].Size > (UINT64)data.size())
            continue;
        PHOENIX_RANGE range;
        range.contents = phoenixRangeContents(entries[i].Guid);
        range.offset = (UINT32)(flashEnd - distance);
        range.size = entries[i].Size;
        range.address = entries[i].Address;
        range.guid = entries[i].Guid;
        if (range.contents == PhoenixFiles && !holdsPhoenixFiles(data, range.offset, range.size))
            return std::vector<PHOENIX_RANGE>();
        ranges.push_back(range);
    }
    return ranges;
}

std::vector<PHOENIX_RANGE> findPhoenixRanges(const UByteArray & data, const UINT32 imageOffset)
{
    // An image has one directory, anything else of its name fails the checks
    const int nameOffset = offsetof(PHOENIX_FILE_HEADER, Name);
    std::vector<PHOENIX_DIRECTORY_ENTRY> entries;
    int found = data.indexOf(PHOENIX_DIRECTORY_NAME, nameOffset);
    for (int i = 1; found >= 0 && !readPhoenixDirectory(data, (UINT32)(found - nameOffset), entries); i++)
        found = i < MAX_PHOENIX_NAMES ? data.indexOf(PHOENIX_DIRECTORY_NAME, found + 1) : -1;
    if (found < 0)
        return std::vector<PHOENIX_RANGE>();

    // It holds addresses only. It lies in one of the ranges itself, which leaves few places for the end of the
    // flash, and the files in all the ranges tell the right one of them
    const UINT32 directoryOffset = (UINT32)(found - nameOffset);
    const UINT64 firstEnd = (UINT64)imageOffset + directoryOffset + PHOENIX_FLASH_BLOCK_SIZE;
    const UINT64 lastEnd = (UINT64)imageOffset + directoryOffset + 0x100000000ULL - entries[0].Address;
    for (UINT64 end = firstEnd - firstEnd % PHOENIX_FLASH_BLOCK_SIZE; end <= lastEnd;
         end += PHOENIX_FLASH_BLOCK_SIZE) {
        const std::vector<PHOENIX_RANGE> ranges = phoenixRangesBefore(data, end - imageOffset, entries);
        for (size_t i = 0; i < ranges.size(); i++)
            if (ranges[i].contents == PhoenixFiles
                && directoryOffset >= ranges[i].offset
                && directoryOffset - ranges[i].offset < ranges[i].size)
                return ranges;
    }
    return std::vector<PHOENIX_RANGE>();
}

UString phoenixFileName(const EFI_GUID & name)
{
    std::string field(reinterpret_cast<const char*>(&name), sizeof(name));
    if (field[8] == '\xFF')
        field.erase(8, 1);
    const size_t length = field.find('\0');
    if (length == 0 || (length == std::string::npos && field.size() == sizeof(name)))
        return UString();
    const std::string text = field.substr(0, length);
    for (size_t i = 0; i < text.size(); i++)
        if (text[i] < ' ' || text[i] > '~')
            return UString();
    if (length != std::string::npos && field.find_first_not_of('\0', length) != std::string::npos)
        return UString();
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

// Adds the ranges with files as volumes, and those with variables and named blocks as tables. The others are
// searched like any raw area
bool FfsParser::parsePhoenixFlash(const UModelIndex & index)
{
    if (model->compressed(index))
        return false;
    const UINT32 headerSize = model->headerSize(index);
    const UByteArray data = model->body(index);
    const std::vector<PHOENIX_RANGE> ranges = findPhoenixRanges(data, model->base(index) + headerSize);
    for (size_t i = 0; i < ranges.size(); i++) {
        const UByteArray range = data.mid(ranges[i].offset, ranges[i].size);
        const UINT32 localOffset = headerSize + ranges[i].offset;
        if (ranges[i].contents == PhoenixFiles) {
            const UString info = UString("Volume GUID: ")
                + guidToUString(ranges[i].guid, false)
                + usprintf("\nAddress: %08Xh", ranges[i].address);
            parsePhoenixVolume(model->addItem(localOffset, Types::Volume, Subtypes::PhoenixVolume,
                                              guidToUString(ranges[i].guid), UString(), info, UByteArray(), range,
                                              UByteArray(), Fixed, index));
        }
        else if (ranges[i].contents == PhoenixVariables)
            parsePhoenixVariables(range, ranges[i].address, localOffset, index);
        else if (ranges[i].contents == PhoenixBlocks)
            parsePhoenixBlocks(range, localOffset, index);
    }
    if (!ranges.empty())
        parseGaps(index, true, false);
    return !ranges.empty();
}

// ", valid" or what the checksum should be, for data that adds up to 0 with it
static UString checksum8Verdict(const UByteArray & data, const UINT8 checksum)
{
    const UINT8 sum = calculateSum8(reinterpret_cast<const UINT8*>(data.constData()), (UINT32)data.size());
    return sum == 0 ? UString(", valid") : usprintf(", invalid, should be %02Xh", (UINT8)(checksum - sum));
}

// A range with variables. One that is blank, or holds anything that doesn't fit, stays data
void FfsParser::parsePhoenixVariables(const UByteArray & range, const UINT32 address, const UINT32 localOffset,
                                      const UModelIndex & parent)
{
    const ByteReader reader(range);
    UINT16 listSize = 0;
    UINT16 count = 0;
    if (!reader.read(0, listSize)
        || listSize < sizeof(listSize) + sizeof(EFI_GUID)
        || (listSize - sizeof(listSize)) % sizeof(EFI_GUID) != 0
        || !reader.read(listSize, count))
        return;
    const UINT32 guids = (listSize - (UINT32)sizeof(listSize)) / (UINT32)sizeof(EFI_GUID);
    const UINT32 start = listSize + (UINT32)sizeof(count);
    std::vector<PHOENIX_VARIABLE_HEADER> headers;
    UINT32 offset = start;
    for (UINT32 i = 0; i < count; i++) {
        PHOENIX_VARIABLE_HEADER header;
        if (!reader.read(offset, header)
            || header.DataOffset < sizeof(header) + sizeof(UINT16)
            || header.Size < header.DataOffset
            || !reader.fits(offset, header.Size)
            || header.Guid == 0
            || header.Guid > guids)
            return;
        headers.push_back(header);
        offset += header.Size;
    }

    const UINT8 sum = calculateSum8(reinterpret_cast<const UINT8*>(range.constData()), (UINT32)range.size());
    const UString info =
        usprintf("Address: %08Xh\nVendor GUIDs: %u\nVariables: %u\nChecksum: ", address, guids, (UINT32)count)
        + (sum == 0 ? UString("valid") : UString("invalid"));
    const UModelIndex index = model->addItem(localOffset, Types::DirectoryTable, Subtypes::PhoenixVariableStore,
                                             UString("Phoenix variable store"), UString(), info, range.left(start),
                                             range.mid(start), UByteArray(), Fixed, parent);
    offset = start;
    for (size_t i = 0; i < headers.size(); i++) {
        const PHOENIX_VARIABLE_HEADER & header = headers[i];
        const UByteArray variable = range.mid(offset, header.Size);
        const UByteArray name = variable.mid(sizeof(header), header.DataOffset - (int)sizeof(header));
        EFI_GUID guid;
        (void)reader.read(sizeof(listSize) + (header.Guid - 1) * sizeof(EFI_GUID), guid);
        UString variableInfo = UString("Vendor GUID: ")
            + guidToUString(guid, false)
            + usprintf("\nAttributes: %08Xh", header.Attributes);
        const UString attributesText = vssAttributesToUString(header.Attributes);
        if (!attributesText.isEmpty())
            variableInfo += UString(" (") + attributesText + UString(")");
        variableInfo += usprintf("\nUnknown: %02Xh\nChecksum: %02Xh", header.Unknown, header.Checksum);
        variableInfo += checksum8Verdict(variable, header.Checksum);
        model->addItem(offset, Types::DirectoryTableEntry, Subtypes::PhoenixVariableStore,
                       uFromUcs2(name.constData(), (size_t)name.size()), UString(), variableInfo,
                       variable.left(header.DataOffset), variable.mid(header.DataOffset), UByteArray(), Fixed,
                       index);
        offset += header.Size;
    }
    if (offset < (UINT32)range.size())
        addPadding(model, offset, range.mid(offset), index);
}

// A range with named blocks of data, each an entry of the directory in front of them
void FfsParser::parsePhoenixBlocks(const UByteArray & range, const UINT32 localOffset, const UModelIndex & parent)
{
    const ByteReader reader(range);
    PHOENIX_BLOCKS_HEADER header;
    if (!reader.read(0, header)
        || header.Signature != PHOENIX_BLOCKS_SIGNATURE
        || header.Size < sizeof(header) + sizeof(PHOENIX_BLOCK_ENTRY)
        || (header.Size - sizeof(header)) % sizeof(PHOENIX_BLOCK_ENTRY) != 0
        || !reader.fits(0, header.Size))
        return;
    std::vector<PHOENIX_BLOCK_ENTRY> entries((header.Size - sizeof(header)) / sizeof(PHOENIX_BLOCK_ENTRY));
    std::vector<UString> names;
    UINT32 end = header.Size;
    for (size_t i = 0; i < entries.size(); i++) {
        (void)reader.read(sizeof(header) + i * sizeof(PHOENIX_BLOCK_ENTRY), entries[i]);
        const std::string name(entries[i].Name, sizeof(entries[i].Name));
        if (entries[i].Offset != end
            || !reader.fits(end, entries[i].Size)
            || name.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ") != std::string::npos)
            return;
        names.push_back(UString(name.c_str()));
        end += entries[i].Size;
    }

    const UString info = usprintf("Blocks: %u\nChecksum: %02Xh", (UINT32)entries.size(), header.Checksum)
        + checksum8Verdict(range.left(header.Size), header.Checksum);
    const UModelIndex index = model->addItem(
        localOffset, Types::DirectoryTable, Subtypes::PhoenixBlockDirectory, UString("Phoenix block directory"),
        UString(), info, range.left(sizeof(header)), range.mid(sizeof(header)), UByteArray(), Fixed, parent);
    for (size_t i = 0; i < entries.size(); i++) {
        const UINT32 offset = (UINT32)(sizeof(header) + i * sizeof(PHOENIX_BLOCK_ENTRY));
        const UString blockInfo = usprintf("Block offset: %Xh\nBlock size: %Xh (%u)", entries[i].Offset,
                                           entries[i].Size, entries[i].Size);
        model->addItem(offset, Types::DirectoryTableEntry, Subtypes::PhoenixBlockDirectory, names[i], UString(),
                       blockInfo, range.mid(offset, sizeof(PHOENIX_BLOCK_ENTRY)), UByteArray(), UByteArray(),
                       Fixed, index);
    }
    for (size_t i = 0; i < entries.size(); i++)
        if (entries[i].Size > 0)
            model->addItem(entries[i].Offset, Types::VendorData, Subtypes::PhoenixVendorData,
                           names[i] + UString(" data"), UString(), UString(), UByteArray(),
                           range.mid(entries[i].Offset, entries[i].Size), UByteArray(), Fixed, index);
    if (end < (UINT32)range.size())
        addPadding(model, end, range.mid(end), index);
}

// The list of ranges in the directory's file
void FfsParser::parsePhoenixDirectory(const UModelIndex & file)
{
    const UByteArray body = model->body(file);
    const ByteReader reader(body);
    PHOENIX_DIRECTORY_HEADER header;
    if (!reader.read(0, header) || header.Size < sizeof(header) || !reader.fits(0, header.Size))
        return;
    const UINT32 count = (header.Size - (UINT32)sizeof(header)) / (UINT32)sizeof(PHOENIX_DIRECTORY_ENTRY);
    const UINT32 fileHeaderSize = model->headerSize(file);
    const UModelIndex index = model->addItem(
        fileHeaderSize, Types::DirectoryTable, Subtypes::PhoenixFlashDirectory, UString("Phoenix flash directory"),
        UString(), usprintf("Revision: %u\nRanges: %u", header.Revision, count), body.left(sizeof(header)),
        body.mid(sizeof(header), header.Size - (int)sizeof(header)), UByteArray(), Movable, file);
    for (UINT32 i = 0; i < count; i++) {
        const UINT32 offset = (UINT32)(sizeof(header) + i * sizeof(PHOENIX_DIRECTORY_ENTRY));
        PHOENIX_DIRECTORY_ENTRY entry;
        (void)reader.read(offset, entry);
        model->addItem(offset, Types::DirectoryTableEntry, Subtypes::PhoenixFlashDirectory,
                       guidToUString(entry.Guid), UString(),
                       usprintf("Address: %08Xh\nSize: %Xh (%u)", entry.Address, entry.Size, entry.Size),
                       body.mid(offset, sizeof(entry)), UByteArray(), UByteArray(), Movable, index);
    }
    if (header.Size < (UINT32)body.size())
        addPadding(model, fileHeaderSize + header.Size, body.mid(header.Size), file);
}

void FfsParser::parsePhoenixVolume(const UModelIndex & index)
{
    const UByteArray volume = model->body(index);
    const UINT32 size = (UINT32)volume.size();
    UModelIndex fileIndex;
    UINT32 offset = 0;
    while (offset < size) {
        // A few blank bytes align the data of the next file
        const UINT32 next = skipBlankBytes(volume, offset, size);
        const UByteArray blank = volume.mid(offset, next - offset);
        if (next == size)
            model->addItem(offset, Types::FreeSpace, 0, UString("Volume free space"), UString(), UString(),
                           UByteArray(), blank, UByteArray(), Movable, index);
        else if (fileIndex.isValid() && blank.size() < 16)
            model->setAlignmentBytes(fileIndex, blank);
        else if (!blank.isEmpty())
            addPadding(model, offset, blank, index);
        if (next == size)
            break;
        fileIndex = parsePhoenixFileHeader(volume, next, index);
        offset = next + model->fullSize(fileIndex);
    }

    for (int i = 0; i < model->rowCount(index); i++) {
        const UModelIndex child = model->index(i, 0, index);
        std::vector<PHOENIX_DIRECTORY_ENTRY> entries;
        if (readPhoenixDirectory(volume, model->offset(child), entries))
            parsePhoenixDirectory(child);
        else if (model->type(child) == Types::File && model->subtype(child) != PHOENIX_FILETYPE_FLASH_CODE)
            (void)parseFileBody(child);
    }
}

UModelIndex FfsParser::parsePhoenixFileHeader(const UByteArray & volume, const UINT32 offset,
                                              const UModelIndex & parent)
{
    PHOENIX_FILE_HEADER header;
    (void)ByteReader(volume).read(offset, header);
    const UByteArray body =
        volume.mid(offset + (UINT32)sizeof(header), uint24ToUint32(header.Size) - (UINT32)sizeof(header));

    const bool pad = header.Type == EFI_FV_FILETYPE_PAD;
    const UString fileName = phoenixFileName(header.Name);
    const UString guid = guidToUString(header.Name, false);
    const UString name = pad ? UString("Padding file")
        : fileName.isEmpty() ? guidToUString(header.Name)
                             : fileName;
    UString info = (fileName.isEmpty() ? UString("File GUID: ") + guid : UString("File name: ") + fileName)
        + usprintf("\nType: %02Xh\nAttributes: %02Xh\nState: %02Xh", header.Type, header.Attributes, header.State)
        + usprintf("\nHeader checksum: %02Xh, valid\nData checksum: %02Xh", header.HeaderChecksum,
                   header.DataChecksum);
    // Padding files have none
    const UINT8 calculated =
        calculateChecksum8(reinterpret_cast<const UINT8*>(body.constData()), (UINT32)body.size());
    if (!pad)
        info += calculated == header.DataChecksum ? UString(", valid")
                                                  : usprintf(", invalid, should be %02Xh", calculated);

    const UModelIndex index =
        model->addItem(offset, Types::File, header.Type, name, UString(), info,
                       UByteArray(reinterpret_cast<const char*>(&header), sizeof(header)), body, UByteArray(),
                       header.Type == PHOENIX_FILETYPE_FLASH_CODE ? Fixed : Movable, parent);
    FILE_RECORD fileRecord = { };
    fileRecord.emptyByte = 0xFF;
    fileRecord.guid = header.Name;
    model->addRecord(index, fileRecord);
    return index;
}

USTATUS FfsParser::parsePhoenixCodeReferenceHeader(const UByteArray & section, const UINT32 localOffset,
                                                   const UModelIndex & parent, UModelIndex & index,
                                                   const bool probe)
{
    PHOENIX_CODE_REFERENCE_SECTION reference;
    if (!ByteReader(section).read(sizeof(EFI_COMMON_SECTION_HEADER), reference))
        return U_INVALID_SECTION;
    if (probe)
        return U_SUCCESS;

    const UString fileName = phoenixFileName(reference.File);
    const UString info = usprintf("Type: %02Xh\nCode file: ", PHOENIX_SECTION_CODE_REFERENCE)
        + (fileName.isEmpty() ? guidToUString(reference.File, false) : fileName)
        + usprintf("\nCode address: %08Xh\nUnknown: %04Xh", reference.Address, reference.Unknown);
    const UINT32 headerSize = sizeof(EFI_COMMON_SECTION_HEADER) + sizeof(reference);
    index = model->addItem(localOffset, Types::Section, PHOENIX_SECTION_CODE_REFERENCE,
                           sectionTypeToUString(PHOENIX_SECTION_CODE_REFERENCE) + UString(" section"), UString(),
                           info, section.left(headerSize), section.mid(headerSize), UByteArray(), Movable, parent);
    return U_SUCCESS;
}
