/* parsed_image.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Images that tests parse, change and build, for the tests of the builder.
 */

#include "parsed_image.h"

#include "../../common/compression/packing.h"
#include "../../common/compression/tiano.h"
#include "../../common/formats/uefi/uefi_file.h"
#include "../../common/formats/uefi/uefi_pe.h"
#include "../../common/formats/uefi/uefi_section.h"
#include "../../common/formats/uefi/uefi_volume.h"
#include "../../common/types.h"

static const size_t VOLUME_HEADER_SIZE = 0x48; // With a block map of two entries

std::string textOf(const UByteArray & bytes)
{
    return std::string(bytes.constData(), (size_t)bytes.size());
}

std::string guidOf(const char letter)
{
    const std::string byte = str(usprintf("%02X", (UINT8)letter));
    std::string text = "xxxxxxxx-xxxx-xxxx-xxxx-xxxxxxxxxxxx";
    size_t digit = 0;
    for (size_t i = 0; i < text.size(); i++) {
        if (text[i] != 'x')
            continue;
        text[i] = byte[digit % 2];
        digit++;
    }
    return text;
}

std::string fileWith(const char letter, const size_t size, const UINT8 attributes)
{
    return ffsFile((UINT8)letter, EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, std::string(size, letter)),
                   attributes);
}

std::string typedFile(const char letter, const UINT8 type, const size_t size)
{
    return ffsFile((UINT8)letter, type, ffsSection(EFI_SECTION_RAW, std::string(size, letter)));
}

std::string padFile(const size_t size, const UINT8 guidByte)
{
    return ffsFile(guidByte, EFI_FV_FILETYPE_PAD, std::string(size - sizeof(EFI_FFS_FILE_HEADER), '\xFF'));
}

std::string volumeOf(const std::string & first, const std::string & second, const std::string & third,
                     const std::string & fourth)
{
    std::vector<std::string> files;
    const std::string all[] = { first, second, third, fourth };
    for (size_t i = 0; i < 4; i++) {
        if (!all[i].empty())
            files.push_back(all[i]);
    }
    return ffsVolume(files);
}

std::string volumeInOrder(const std::string & letters)
{
    std::vector<std::string> files;
    for (size_t i = 0; i < letters.size(); i++) {
        const bool isDriver = letters[i] <= 'Z';
        const char letter = isDriver ? letters[i] : (char)(letters[i] - 'a' + 'A');
        const UINT8 type = isDriver ? EFI_FV_FILETYPE_DRIVER : EFI_FV_FILETYPE_FREEFORM;
        std::string file = typedFile(letter, type, 0x20);
        if (letters[i] == '_')
            file = padFile(0x40);
        files.push_back(file);
    }
    return ffsVolume(files, 0x1000);
}

static void correctVolumeChecksum(std::string & volume)
{
    const size_t checksum = offsetof(EFI_FIRMWARE_VOLUME_HEADER, Checksum);
    put(volume, checksum, 0, sizeof(UINT16));
    UINT16 sum = 0;
    for (size_t i = 0; i < VOLUME_HEADER_SIZE; i += sizeof(UINT16))
        sum = (UINT16)(sum + (UINT8)volume[i] + ((UINT8)volume[i + 1] << 8));
    put(volume, checksum, (UINT16)(0U - sum), sizeof(UINT16));
}

std::string withSmallBlocks(std::string volume)
{
    static const size_t BLOCK_SIZE = 0x100;
    const size_t map = sizeof(EFI_FIRMWARE_VOLUME_HEADER);
    put(volume, map + offsetof(EFI_FV_BLOCK_MAP_ENTRY, NumBlocks), volume.size() / BLOCK_SIZE, sizeof(UINT32));
    put(volume, map + offsetof(EFI_FV_BLOCK_MAP_ENTRY, Length), BLOCK_SIZE, sizeof(UINT32));
    correctVolumeChecksum(volume);
    return volume;
}

std::string withFileSystem(std::string volume, const UByteArray & guid)
{
    volume.replace(offsetof(EFI_FIRMWARE_VOLUME_HEADER, FileSystemGuid), sizeof(EFI_GUID), textOf(guid));
    correctVolumeChecksum(volume);
    return volume;
}

std::string coreCode(const bool knowsVersion3)
{
    const UByteArray guid = knowsVersion3 ? EFI_FIRMWARE_FILE_SYSTEM3_GUID : EFI_FIRMWARE_FILE_SYSTEM2_GUID;
    return "code " + textOf(guid) + " code";
}

std::string coreFile(const char letter, const UINT8 type, const bool knowsVersion3)
{
    return ffsFile((UINT8)letter, type, ffsSection(EFI_SECTION_PE32, coreCode(knowsVersion3)));
}

std::string oldLargeFile(const char letter, const std::string & data)
{
    static const size_t SIZE_FIELD = sizeof(EFI_FFS_FILE_HEADER);
    static const size_t HEADER_SIZE = SIZE_FIELD + sizeof(UINT32);
    const std::string room(sizeof(UINT32), '\0');
    std::string file = ffsFile((UINT8)letter, EFI_FV_FILETYPE_RAW, room + data, FFS_ATTRIB_LARGE_FILE);
    put(file, offsetof(EFI_FFS_FILE_HEADER, Size), 0, sizeof(EFI_FFS_FILE_HEADER::Size));
    put(file, SIZE_FIELD, file.size(), sizeof(UINT32));
    // The state and the checksum of the data don't count
    const size_t sumOffset = offsetof(EFI_FFS_FILE_HEADER, IntegrityCheck);
    file[sumOffset] = 0;
    UINT8 sum = 0;
    for (size_t i = 0; i < HEADER_SIZE; i++) {
        if (i != sumOffset + 1 && i != offsetof(EFI_FFS_FILE_HEADER, State))
            sum = (UINT8)(sum + (UINT8)file[i]);
    }
    file[sumOffset] = (char)(UINT8)(0U - sum);
    return file;
}

std::string noiseOf(const size_t size, const UINT32 seed)
{
    // Of the usual generator of C libraries, whose upper bits are the better ones
    static const UINT32 MULTIPLIER = 1103515245U;
    static const UINT32 INCREMENT = 12345U;
    std::string noise;
    UINT32 state = seed;
    while (noise.size() < size) {
        state = state * MULTIPLIER + INCREMENT;
        noise += (char)(UINT8)(state >> 16);
    }
    return noise;
}

std::string noisyDriver(const char letter, const std::string & noise)
{
    return ffsFile((UINT8)letter, EFI_FV_FILETYPE_DRIVER, ffsSection(EFI_SECTION_RAW, noise));
}

std::vector<std::string> pairedDrivers()
{
    static const size_t COMMON_SIZE = 0x1000;
    static const size_t OWN_SIZE = 0x100;
    std::vector<std::string> files;
    for (char letter = 'A'; letter <= 'D'; letter++) {
        const UINT32 pair = (UINT32)(letter - 'A') % 2 + 1;
        files.push_back(noisyDriver(letter, noiseOf(COMMON_SIZE, pair) + noiseOf(OWN_SIZE, (UINT32)letter)));
    }
    return files;
}

std::string packedVolume(const char letter, const std::vector<std::string> & files, const size_t size)
{
    const std::string section = ffsSection(EFI_SECTION_FIRMWARE_VOLUME_IMAGE, ffsVolume(files, size));
    const UByteArray stream = tianoCompress(toBytes(section), COMPRESSION_ALGORITHM_EFI11);
    return ffsFile((UINT8)letter, EFI_FV_FILETYPE_FIRMWARE_VOLUME_IMAGE,
                   compressedSection(stream, (UINT32)section.size()));
}

// The bits of context, and the window behind them
static const size_t LZMA_SETTINGS_SIZE = 5;

// Data packed with a window of a size
static std::string packedWith(const std::string & data, const UINT32 window)
{
    std::string settings(LZMA_SETTINGS_SIZE, '\0');
    settings[0] = '\x5D';
    put(settings, 1, window, sizeof(window));
    const UByteArray stream =
        packLike(toBytes(data), COMPRESSION_ALGORITHM_LZMA, toBytes(settings + std::string(0x20, '\0'))).bytes;
    REQUIRE_FALSE(stream.isEmpty());
    return textOf(stream);
}

std::string lzmaVolume(const std::vector<std::string> & files, const UINT32 window, const size_t size)
{
    const std::string section = ffsSection(EFI_SECTION_FIRMWARE_VOLUME_IMAGE, ffsVolume(files, size));
    return ffsFile('P', EFI_FV_FILETYPE_FIRMWARE_VOLUME_IMAGE, lzmaSection(packedWith(section, window)));
}

std::string volumeAround(const std::string & files, const size_t room)
{
    static const size_t LAST_SIZE = 0x100;
    const std::string last = fileWith('W', LAST_SIZE);
    const size_t aligned = ALIGN8(VOLUME_HEADER_SIZE + files.size());
    return ffsVolume({ files, last }, ALIGN8(aligned + last.size() + room));
}

size_t Parsed::messagesWith(const char* text) const
{
    size_t count = 0;
    for (size_t i = 0; i < messages.size(); i++)
        count += messages[i].find(text) != std::string::npos;
    return count;
}

UModelIndex fileOf(const TreeModel & model, const UModelIndex & index, const char letter)
{
    if (model.type(index) == Types::File && model.header(index).at(0) == letter)
        return index;
    UModelIndex found;
    for (int i = 0; i < model.rowCount(index) && !found.isValid(); i++)
        found = fileOf(model, model.index(i, 0, index), letter);
    return found;
}

std::string letters(const Parsed & parsed, const UModelIndex & volume)
{
    std::string names;
    for (int i = 0; i < parsed.model.rowCount(volume); i++) {
        const UModelIndex item = parsed.model.index(i, 0, volume);
        if (parsed.model.type(item) == Types::FreeSpace)
            names += '.';
        else if (parsed.model.subtype(item) == EFI_FV_FILETYPE_PAD)
            names += '_';
        else
            names += parsed.model.header(item).at(0);
    }
    return names;
}

ReplaceResult built(const Parsed & before, const ItemChanges & changes, std::string & image,
                    std::vector<BuildLogEntry>* log)
{
    FfsBuilder builder(&before.model);
    UByteArray bytes;
    const ReplaceResult result = builder.build(before.model.index(0, 0), changes, bytes);
    image = textOf(bytes);
    if (log)
        *log = builder.log();
    return result;
}

ItemChanges inserting(const UModelIndex & index, const UINT8 place, const std::string & bytes)
{
    const ItemInsertion insertion = { index, place, toBytes(bytes) };
    ItemChanges changes;
    changes.insertions.push_back(insertion);
    return changes;
}

ItemChanges replacing(const UModelIndex & index, const std::string & bytes, const bool isBody)
{
    const ItemReplacement replacement = { index, toBytes(bytes), isBody };
    ItemChanges changes;
    changes.replacements.push_back(replacement);
    return changes;
}

ItemChanges removing(const UModelIndex & index)
{
    ItemChanges changes;
    changes.removals.push_back(index);
    return changes;
}

ItemChanges together(const ItemChanges & first, const ItemChanges & second)
{
    ItemChanges all = first;
    all.replacements.insert(all.replacements.end(), second.replacements.begin(), second.replacements.end());
    all.insertions.insert(all.insertions.end(), second.insertions.begin(), second.insertions.end());
    all.removals.insert(all.removals.end(), second.removals.begin(), second.removals.end());
    all.kept.insert(all.kept.end(), second.kept.begin(), second.kept.end());
    return all;
}

// A block of base relocations with one entry, filled up to a multiple of 4 bytes, and where it is in memory
static const UINT32 TE_RELOCATIONS_SIZE = EFI_IMAGE_SIZEOF_BASE_RELOCATION + 4;
static const UINT32 TE_RELOCATIONS_ADDRESS = 0x200;
static const size_t TE_SIZE = 0x140;
static const UINT32 TE_TARGET = 0x123; // The byte whose address the image holds
static const UINT32 RELOCATION_TYPE_SHIFT = 12;

std::string teLinkedFor(const UINT32 address, const bool hasRelocations)
{
    const UINT32 headerSize = (UINT32)sizeof(EFI_IMAGE_TE_HEADER);
    const UINT32 base = address + headerSize - TE_STRIPPED;
    const UINT32 relocationsSize = hasRelocations ? TE_RELOCATIONS_SIZE : 0;
    const UINT32 relocationsAddress = hasRelocations ? TE_RELOCATIONS_ADDRESS : 0;
    std::string te = teSection(base, TE_STRIPPED, relocationsSize, relocationsAddress);
    const size_t start = sizeof(EFI_COMMON_SECTION_HEADER);
    te.resize(start + TE_SIZE, '\0');
    put(te, start + TE_ADDRESS, address + TE_TARGET, sizeof(UINT32));
    const UINT32 place = (UINT32)TE_ADDRESS + TE_STRIPPED - headerSize;
    const size_t relocations = start + TE_RELOCATIONS_ADDRESS - TE_STRIPPED + headerSize;
    put(te, relocations + offsetof(EFI_IMAGE_BASE_RELOCATION, SizeOfBlock), TE_RELOCATIONS_SIZE, sizeof(UINT32));
    const UINT32 entry = (EFI_IMAGE_REL_BASED_HIGHLOW << RELOCATION_TYPE_SHIFT) | place;
    put(te, relocations + EFI_IMAGE_SIZEOF_BASE_RELOCATION, entry, sizeof(UINT16));
    put(te, offsetof(EFI_COMMON_SECTION_HEADER, Size), te.size(), sizeof(EFI_COMMON_SECTION_HEADER::Size));
    return te;
}

std::string volumeWithModules(const size_t size, const UINT32 address, const bool hasRelocations,
                              const size_t volumeSize)
{
    const std::string first = fileWith('A', size);
    const size_t headers = sizeof(EFI_FFS_FILE_HEADER) + sizeof(EFI_COMMON_SECTION_HEADER);
    const size_t moduleM = VOLUME_HEADER_SIZE + ALIGN8(first.size());
    const std::string fileM =
        ffsFile('M', EFI_FV_FILETYPE_PEIM, teLinkedFor(address + (UINT32)(moduleM + headers), hasRelocations));
    const size_t moduleN = moduleM + ALIGN8(fileM.size());
    const std::string fileN =
        ffsFile('N', EFI_FV_FILETYPE_PEIM, teLinkedFor(address + (UINT32)(moduleN + headers)));
    const std::string files[] = { first, fileM, fileN, fileWith('C', 0x20) };
    return ffsVolume(std::vector<std::string>(files, files + 4), volumeSize);
}

std::string roomyVolumeWithModules(const UINT32 address)
{
    return volumeWithModules(0x100, address, true, 0x2000);
}

void addReferencedItems(TreeModel & model, const UINT32 firstSize, const UINT8 secondType, const char* secondName)
{
    static const UINT32 IMAGE_SIZE = 0x100;
    static const UINT64 ADDRESS_DIFF = 0x100000000ULL - IMAGE_SIZE;
    static const UINT32 TABLE_SIZE = 0x40;
    static const UINT32 TARGET = 0x60;
    const UByteArray bytes = toBytes(std::string(IMAGE_SIZE, '.'));
    const UModelIndex root = model.addItem(0, Types::Image, Subtypes::UefiImage, UString("image"), UString(),
                                           UString(), UByteArray(), bytes, UByteArray());
    const ADDRESS_MAPPING_RECORD mappingRecord = { ADDRESS_DIFF };
    REQUIRE(model.addRecord(root, mappingRecord));
    const UModelIndex table = model.addItem(0, Types::Padding, 0, UString("table"), UString(), UString(),
                                            UByteArray(), bytes.left((int)TABLE_SIZE), UByteArray(), root);
    REFERENCE_RECORD referenceRecord = { };
    referenceRecord.value = ADDRESS_DIFF + TARGET;
    referenceRecord.width = sizeof(UINT64);
    referenceRecord.encoding = ReferenceEncodings::PhysicalAddress;
    REQUIRE(model.addRecord(table, referenceRecord));
    model.addItem(TABLE_SIZE, Types::Padding, 0, UString("first"), UString(), UString(), UByteArray(),
                  bytes.left((int)firstSize), UByteArray(), root);
    model.addItem(TABLE_SIZE + firstSize, secondType, 0, UString(secondName), UString(), UString(), UByteArray(),
                  bytes.left((int)(IMAGE_SIZE - TABLE_SIZE - firstSize)), UByteArray(), root);
}
