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
#include "types.h"
#include "utility.h"

// The name field of the directory's file
static const UByteArray PHOENIX_DIRECTORY_NAME("volumedi\xFFr.bin2", 16);

// The ranges with files
static const UByteArray PHOENIX_FILES_GUID_A // FED91FBA-D37B-4EEA-8729-2EF29FB37A78
    ("\xBA\x1F\xD9\xFE\x7B\xD3\xEA\x4E\x87\x29\x2E\xF2\x9F\xB3\x7A\x78", 16);
static const UByteArray PHOENIX_FILES_GUID_B // FED920BA-D37B-4EEA-8729-2EF29FB37A78
    ("\xBA\x20\xD9\xFE\x7B\xD3\xEA\x4E\x87\x29\x2E\xF2\x9F\xB3\x7A\x78", 16);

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

// The ranges with files when the flash ends at the given offset, none when one of them holds anything else. Ranges
// outside the data don't count, as it can start behind the start of the flash
static std::vector<PHOENIX_VOLUME> phoenixVolumesBefore(const UByteArray & data, const UINT64 flashEnd,
                                                        const std::vector<PHOENIX_DIRECTORY_ENTRY> & entries)
{
    std::vector<PHOENIX_VOLUME> volumes;
    for (size_t i = 0; i < entries.size(); i++) {
        const UByteArray guid(reinterpret_cast<const char*>(&entries[i].Guid), sizeof(EFI_GUID));
        const UINT64 distance = 0x100000000ULL - entries[i].Address; // To the end of the flash
        if ((guid != PHOENIX_FILES_GUID_A && guid != PHOENIX_FILES_GUID_B)
            || distance > flashEnd
            || flashEnd - distance + entries[i].Size > (UINT64)data.size())
            continue;
        PHOENIX_VOLUME volume;
        volume.offset = (UINT32)(flashEnd - distance);
        volume.size = entries[i].Size;
        volume.address = entries[i].Address;
        volume.guid = entries[i].Guid;
        if (!holdsPhoenixFiles(data, volume.offset, volume.size))
            return std::vector<PHOENIX_VOLUME>();
        volumes.push_back(volume);
    }
    return volumes;
}

std::vector<PHOENIX_VOLUME> findPhoenixVolumes(const UByteArray & data, const UINT32 imageOffset)
{
    // An image has one directory, anything else of its name fails the checks
    const int nameOffset = offsetof(PHOENIX_FILE_HEADER, Name);
    std::vector<PHOENIX_DIRECTORY_ENTRY> entries;
    int found = data.indexOf(PHOENIX_DIRECTORY_NAME, nameOffset);
    for (int i = 1; found >= 0 && !readPhoenixDirectory(data, (UINT32)(found - nameOffset), entries); i++)
        found = i < MAX_PHOENIX_NAMES ? data.indexOf(PHOENIX_DIRECTORY_NAME, found + 1) : -1;
    if (found < 0)
        return std::vector<PHOENIX_VOLUME>();

    // It holds addresses only. It lies in one of the ranges itself, which leaves few places for the end of the
    // flash, and the files in all the ranges tell the right one of them
    const UINT32 directoryOffset = (UINT32)(found - nameOffset);
    const UINT64 firstEnd = (UINT64)imageOffset + directoryOffset + PHOENIX_FLASH_BLOCK_SIZE;
    const UINT64 lastEnd = (UINT64)imageOffset + directoryOffset + 0x100000000ULL - entries[0].Address;
    for (UINT64 end = firstEnd - firstEnd % PHOENIX_FLASH_BLOCK_SIZE; end <= lastEnd;
         end += PHOENIX_FLASH_BLOCK_SIZE) {
        const std::vector<PHOENIX_VOLUME> volumes = phoenixVolumesBefore(data, end - imageOffset, entries);
        for (size_t i = 0; i < volumes.size(); i++)
            if (directoryOffset >= volumes[i].offset && directoryOffset - volumes[i].offset < volumes[i].size)
                return volumes;
    }
    return std::vector<PHOENIX_VOLUME>();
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

// Adds the ranges with files as volumes. What is between them is searched like any raw area
bool FfsParser::parsePhoenixFlash(const UModelIndex & index)
{
    if (model->compressed(index))
        return false;
    const UINT32 headerSize = model->headerSize(index);
    const UByteArray data = model->body(index);
    const std::vector<PHOENIX_VOLUME> volumes = findPhoenixVolumes(data, model->base(index) + headerSize);
    for (size_t i = 0; i < volumes.size(); i++) {
        const UString info = UString("Volume GUID: ")
            + guidToUString(volumes[i].guid, false)
            + usprintf("\nAddress: %08Xh", volumes[i].address);
        const UModelIndex volumeIndex =
            model->addItem(headerSize + volumes[i].offset, Types::Volume, Subtypes::PhoenixVolume,
                           guidToUString(volumes[i].guid), UString(), info, UByteArray(),
                           data.mid(volumes[i].offset, volumes[i].size), UByteArray(), Fixed, index);
        parsePhoenixVolume(volumeIndex);
    }
    if (!volumes.empty())
        parseGaps(index, true, false);
    return !volumes.empty();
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
        if (model->type(child) == Types::File && model->subtype(child) != PHOENIX_FILETYPE_FLASH_CODE)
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
