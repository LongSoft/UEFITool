/* largeitems_tests.cpp

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#include <algorithm>
#include <string>
#include <vector>

#include "../../common/builderfields.h"
#include "../../common/buildoutcome.h"
#include "../../common/buildsession.h"
#include "../../common/bytereader.h"
#include "../../common/compression/tiano.h"
#include "../../common/ffsbuilder.h"
#include "../../common/formats/uefi/uefi_file.h"
#include "../../common/formats/uefi/uefi_section.h"
#include "../../common/formats/uefi/uefi_volume.h"
#include "../../common/records.h"
#include "image_helpers.h"
#include "parsed_image.h"
#include "unit_tests.h"

namespace {

TEST_SUITE_BEGIN("large items");

static const size_t FILE_HEADER = sizeof(EFI_FFS_FILE_HEADER);
static const size_t SECTION_HEADER = sizeof(EFI_COMMON_SECTION_HEADER);
static const size_t VOLUME_HEADER = 0x48;
static const size_t BLOCK = 0x100;          // Of the volumes that grow
static const size_t LARGE = 0x1000000;      // No longer fits into 24 bits
static const size_t OUTER_SIZE = 0x1010000; // Of a volume with room for one of them
static const size_t NEW_FILE = 0x200;

// A file whose data isn't searched for volumes, as that would take most of the time of a test with 16 MB
static std::string plainFile(const char letter, const size_t size)
{
    const std::string section = ffsSection(EFI_SECTION_COMPATIBILITY16, std::string(size, letter));
    return ffsFile(letter, EFI_FV_FILETYPE_FREEFORM, section);
}

// A volume of a size, with the file I, one that takes nearly all of it, and less than a block of free space
static std::string fullVolume(const size_t size)
{
    static const size_t ROOM = 0x40;
    const std::string small = fileWith('I', 0x20);
    const size_t used = VOLUME_HEADER + ALIGN8(small.size()) + FILE_HEADER + SECTION_HEADER + ROOM;
    const std::string files[] = { small, plainFile('G', ALIGN8(size - used) - SECTION_HEADER) };
    return withSmallBlocks(ffsVolume(std::vector<std::string>(files, files + 2), size));
}

static std::string aligned4(const std::string & section)
{
    return section + std::string(ALIGN4(section.size()) - section.size(), '\0');
}

// A raw section of zeros, as builders of firmware put in front of volumes to align them
static std::string fillerOf(const size_t size)
{
    return ffsSection(EFI_SECTION_RAW, std::string(size, '\0'));
}

static std::string volumeSection(const std::string & volume)
{
    return ffsSection(EFI_SECTION_FIRMWARE_VOLUME_IMAGE, volume);
}

static const UINT8 ALIGNED_TO_10H = 0x08;

static std::string volumeFile(const std::string & sections)
{
    return ffsFile('V', EFI_FV_FILETYPE_FIRMWARE_VOLUME_IMAGE, sections, ALIGNED_TO_10H);
}

// An image of a volume with both cores and one with a file and room behind it
static std::string imageWith(const std::string & file, const UByteArray & fileSystem,
                             const bool hasNewCores = true)
{
    const std::string cores[] = { coreFile('P', EFI_FV_FILETYPE_PEI_CORE, hasNewCores),
                                  coreFile('D', EFI_FV_FILETYPE_DXE_CORE) };
    const std::string outer = ffsVolume(std::vector<std::string>(1, file), OUTER_SIZE);
    return ffsVolume(std::vector<std::string>(cores, cores + 2)) + withFileSystem(outer, fileSystem);
}

static std::vector<BuildLogEntry> entriesOf(const std::vector<BuildLogEntry> & log, const UINT8 result)
{
    std::vector<BuildLogEntry> entries;
    for (size_t i = 0; i < log.size(); i++) {
        if (log[i].result == result)
            entries.push_back(log[i]);
    }
    return entries;
}

static bool isNamed(const std::vector<BuildLogEntry> & log, const UINT8 result, const UModelIndex & index)
{
    const std::vector<BuildLogEntry> entries = entriesOf(log, result);
    for (size_t i = 0; i < entries.size(); i++) {
        if (entries[i].index == index)
            return true;
    }
    return false;
}

static ItemChanges newFileIn(const Parsed & parsed, const char letter)
{
    return inserting(parsed.model.parent(parsed.file(letter)), InsertPlaces::Into, fileWith('N', NEW_FILE));
}

static UModelIndex volumeOfFile(const Parsed & parsed, const char letter)
{
    return parsed.model.parent(parsed.file(letter));
}

static std::string headerOf(const Parsed & parsed, const UModelIndex & index)
{
    return textOf(parsed.model.header(index));
}

static bool hasVersion3(const Parsed & parsed, const UModelIndex & volume)
{
    return headerOf(parsed, volume).substr(0x10, 16) == textOf(EFI_FIRMWARE_FILE_SYSTEM3_GUID);
}

// Where the data of an item begins in the body of the one around it
static size_t dataPlace(const Parsed & parsed, const UModelIndex & index)
{
    const TreeModel & model = parsed.model;
    return model.offset(index) + model.headerSize(index) - model.headerSize(model.parent(index));
}

TEST_CASE("A volume that gets too large for the header of its section gets a longer one, and stays in its place")
{
    const struct {
        UByteArray fileSystem;
        size_t newVersions;
    } cases[] = { { EFI_FIRMWARE_FILE_SYSTEM3_GUID, 0 }, { EFI_FIRMWARE_FILE_SYSTEM2_GUID, 1 } };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const Parsed before(
            imageWith(volumeFile(fillerOf(8) + volumeSection(fullVolume(LARGE - BLOCK))), cases[i].fileSystem));
        const UModelIndex oldSection = before.model.parent(volumeOfFile(before, 'I'));
        std::string image;
        std::vector<BuildLogEntry> log;
        REQUIRE(built(before, newFileIn(before, 'I'), image, &log).error == ReplaceErrors::None);
        const Parsed after(image);
        CHECK(after.messages == before.messages);
        CHECK(after.file('N').isValid());
        const UModelIndex volume = volumeOfFile(after, 'I');
        const UModelIndex section = after.model.parent(volume);
        CHECK(after.model.fullSize(volume) == LARGE + BLOCK);
        CHECK(headerOf(after, section) == std::string("\xFF\xFF\xFF\x17\x08\x01\x00\x01", 8));
        CHECK(headerOf(after, after.file('V')).size() == sizeof(EFI_FFS_FILE_HEADER2));
        const UModelIndex filler = after.model.index(0, 0, after.file('V'));
        CHECK(textOf(after.model.full(filler)) == fillerOf(4));
        CHECK(dataPlace(after, section) == dataPlace(before, oldSection));

        CHECK_FALSE(hasVersion3(after, volume));
        CHECK(hasVersion3(after, volumeOfFile(after, 'V')));
        const UModelIndex oldOuter = volumeOfFile(before, 'V');
        const std::vector<BuildLogEntry> versions = entriesOf(log, BuildResults::NewVersion);
        REQUIRE(versions.size() == cases[i].newVersions);
        for (size_t k = 0; k < versions.size(); k++) {
            CHECK(versions[k].index == oldOuter);
            CHECK(versions[k].causes == std::vector<UModelIndex>(1, oldSection));
        }
        CHECK(entriesOf(log, BuildResults::OtherHeader).size() == 3);
        CHECK(isNamed(log, BuildResults::OtherHeader, oldSection));
        CHECK(isNamed(log, BuildResults::OtherHeader, before.file('V')));
        CHECK(isNamed(log, BuildResults::OtherHeader, before.model.index(0, 0, before.file('V'))));
    }
}

TEST_CASE("The largest volume that fits the short header of its section leaves everything as it was")
{
    const Parsed before(imageWith(volumeFile(fillerOf(8) + volumeSection(fullVolume(LARGE - 3 * BLOCK))),
                                  EFI_FIRMWARE_FILE_SYSTEM2_GUID));
    std::string image;
    std::vector<BuildLogEntry> log;
    REQUIRE(built(before, newFileIn(before, 'I'), image, &log).error == ReplaceErrors::None);
    const Parsed after(image);
    const UModelIndex volume = volumeOfFile(after, 'I');
    CHECK(after.model.fullSize(volume) == LARGE - BLOCK);
    CHECK(after.model.headerSize(after.model.parent(volume)) == SECTION_HEADER);
    CHECK_FALSE(hasVersion3(after, volumeOfFile(after, 'V')));
    CHECK(entriesOf(log, BuildResults::NewVersion).empty());
    CHECK(entriesOf(log, BuildResults::OtherHeader).empty());
}

TEST_CASE("Only a filler that the changes leave alone can give the longer header its room")
{
    const std::string section = volumeSection(fullVolume(LARGE - BLOCK));
    const std::string withNote = ffsSection(EFI_SECTION_RAW, std::string("\0\0\0\0\0\0\0\x01", 8));
    const std::string sections[] = { section, fillerOf(0) + section, withNote + section };
    const char* const refused = "Needs a header of 8 bytes, and no filler in front of it can give up 4";
    for (size_t i = 0; i < sizeof(sections) / sizeof(sections[0]); i++) {
        CAPTURE(i);
        const Parsed before(imageWith(volumeFile(sections[i]), EFI_FIRMWARE_FILE_SYSTEM3_GUID));
        std::string image;
        std::vector<BuildLogEntry> log;
        const ReplaceResult result = built(before, newFileIn(before, 'I'), image, &log);
        CHECK(result.error == ReplaceErrors::SizeTooLarge);
        CHECK(result.index == before.model.parent(volumeOfFile(before, 'I')));
        CHECK(image.empty());
        const std::vector<BuildLogEntry> failed = entriesOf(log, BuildResults::Failed);
        REQUIRE(failed.size() == 1);
        CHECK(str(failed[0].text) == refused);
    }

    const Parsed before(imageWith(volumeFile(fillerOf(8) + section), EFI_FIRMWARE_FILE_SYSTEM3_GUID));
    const UModelIndex filler = before.model.index(0, 0, before.file('V'));
    const std::string another = fillerOf(8);
    const ItemChanges others[] = {
        removing(filler),
        replacing(filler, another, false),
        inserting(filler, InsertPlaces::Behind, another),
        inserting(before.model.index(1, 0, before.file('V')), InsertPlaces::Before, another),
    };
    for (size_t i = 0; i < sizeof(others) / sizeof(others[0]); i++) {
        CAPTURE(i);
        std::string image;
        const ReplaceResult result = built(before, together(newFileIn(before, 'I'), others[i]), image);
        CHECK(result.error == ReplaceErrors::SizeTooLarge);
        CHECK(image.empty());
    }
}

TEST_CASE("A volume whose firmware can't read version 3 gets nothing that needs it")
{
    const Parsed before(imageWith(volumeFile(fillerOf(8) + volumeSection(fullVolume(LARGE - BLOCK))),
                                  EFI_FIRMWARE_FILE_SYSTEM2_GUID, false));
    std::string image;
    std::vector<BuildLogEntry> log;
    const ReplaceResult result = built(before, newFileIn(before, 'I'), image, &log);
    CHECK(result.error == ReplaceErrors::NeedsVersion3);
    CHECK(result.index == before.model.parent(volumeOfFile(before, 'I')));
    CHECK(result.blockedBy == before.file('P'));
    CHECK(image.empty());
    const std::vector<BuildLogEntry> failed = entriesOf(log, BuildResults::Failed);
    REQUIRE(failed.size() == 1);
    CHECK(str(failed[0].text) == "The PEI core can't read FFSv3");
    const std::vector<BuildLogEntry> tried = entriesOf(log, BuildResults::Tried);
    REQUIRE_FALSE(tried.empty());
    CHECK(str(tried.back().text) == "Needs a longer header, which only FFSv3 has");
}

TEST_CASE("A new file with the large header of version 2 keeps its volume at that version")
{
    const Parsed before(imageWith(fileWith('A', 0x20) + fileWith('B', 0x20), EFI_FIRMWARE_FILE_SYSTEM2_GUID));
    const std::string oldFile = oldLargeFile('L', std::string(0x100, 'l'));
    const ItemChanges oldFiles[] = { inserting(before.file('B'), InsertPlaces::Behind, oldFile),
                                     inserting(volumeOfFile(before, 'B'), InsertPlaces::Into, oldFile),
                                     replacing(before.file('B'), oldFile, false) };
    const std::string data(LARGE, 'x');
    const ItemChanges large[] = {
        inserting(before.file('A'), InsertPlaces::Before, ffsFile('X', EFI_FV_FILETYPE_RAW, data)),
        replacing(before.file('A'), data, true),
    };
    for (size_t i = 0; i < sizeof(oldFiles) / sizeof(oldFiles[0]); i++) {
        CAPTURE(i);
        std::string image;
        REQUIRE(built(before, oldFiles[i], image).error == ReplaceErrors::None);
        const Parsed after(image);
        CHECK(textOf(after.model.full(after.file('L'))) == oldFile);
        for (size_t k = 0; k < sizeof(large) / sizeof(large[0]); k++) {
            CAPTURE(k);
            const ItemChanges lists[] = { together(large[k], oldFiles[i]), together(oldFiles[i], large[k]) };
            for (size_t n = 0; n < sizeof(lists) / sizeof(lists[0]); n++) {
                CAPTURE(n);
                std::vector<BuildLogEntry> log;
                const ReplaceResult result = built(before, lists[n], image, &log);
                CHECK(result.error == ReplaceErrors::NeedsVersion3);
                CHECK(result.index == before.file('A'));
                CHECK(result.blockedBy == volumeOfFile(before, 'A'));
                CHECK(image.empty());
                const std::vector<BuildLogEntry> failed = entriesOf(log, BuildResults::Failed);
                REQUIRE_FALSE(failed.empty());
                CHECK(str(failed.back().text) == "A new file has the large header that only FFSv2 has");
            }
        }
    }
}

static const UINT8 ALIGNED_TO_1000H = 0x28;

// Replaces the data of the file R, so that it has a size with the short header, and checks what became of it
static std::string withFileSize(const std::string & image, const size_t size, const size_t headerSize)
{
    static const size_t ALIGNMENT = 0x1000;
    const Parsed before(image);
    const std::string body(size - FILE_HEADER, 'r');
    std::string changed;
    REQUIRE(built(before, replacing(before.file('R'), body, true), changed).error == ReplaceErrors::None);
    const Parsed after(changed);
    CHECK(after.messages.size() == before.messages.size()); // One names the place of the file
    const UModelIndex file = after.file('R');
    CHECK(after.model.headerSize(file) == headerSize);
    CHECK(textOf(after.model.body(file)) == body);
    CHECK((after.model.offset(file) + after.model.headerSize(file)) % ALIGNMENT == 0);
    CHECK(hasVersion3(after, volumeOfFile(after, 'R')));
    return changed;
}

static std::string imageWithAlignedFile(const size_t size, const UByteArray & fileSystem)
{
    static const size_t PAD_SIZE = 0x1000 - VOLUME_HEADER - FILE_HEADER;
    const std::string file =
        ffsFile('R', EFI_FV_FILETYPE_RAW, std::string(size - FILE_HEADER, 'r'), ALIGNED_TO_1000H);
    return imageWith(padFile(PAD_SIZE) + file, fileSystem);
}

TEST_CASE("The header of a file follows its size in both directions, and its data stays aligned")
{
    std::string image = imageWithAlignedFile(0x1000, EFI_FIRMWARE_FILE_SYSTEM3_GUID);
    image = withFileSize(image, LARGE - 1, FILE_HEADER);
    image = withFileSize(image, LARGE, sizeof(EFI_FFS_FILE_HEADER2));
    image = withFileSize(image, LARGE + 0x100, sizeof(EFI_FFS_FILE_HEADER2));
    (void)withFileSize(image, 0x2000, FILE_HEADER);
}

TEST_CASE("A volume of version 2 becomes one of version 3 for a file of 16 MB")
{
    const std::string image = imageWithAlignedFile(LARGE - 1, EFI_FIRMWARE_FILE_SYSTEM2_GUID);
    (void)withFileSize(image, LARGE, sizeof(EFI_FFS_FILE_HEADER2));
}

TEST_CASE("The volume in a packed section gets the longer header, and the packed one keeps its own")
{
    const std::string inner = fillerOf(8) + volumeSection(fullVolume(LARGE - BLOCK));
    const Parsed before(imageWith(volumeFile(zlibSection(inner)), EFI_FIRMWARE_FILE_SYSTEM2_GUID));
    const UModelIndex packed = before.model.index(0, 0, before.file('V'));
    std::string image;
    std::vector<BuildLogEntry> log;
    REQUIRE(built(before, newFileIn(before, 'I'), image, &log).error == ReplaceErrors::None);
    const Parsed after(image);
    CHECK(after.messages == before.messages);
    const UModelIndex volume = volumeOfFile(after, 'I');
    const UModelIndex section = after.model.parent(volume);
    CHECK(after.model.headerSize(section) == sizeof(EFI_COMMON_SECTION_HEADER2));
    CHECK(after.model.base(volume) == before.model.base(volumeOfFile(before, 'I')));
    CHECK(after.model.headerSize(after.model.parent(section)) == before.model.headerSize(packed));
    CHECK(after.model.headerSize(after.file('V')) == FILE_HEADER);
    CHECK(hasVersion3(after, volumeOfFile(after, 'V')));
    CHECK(entriesOf(log, BuildResults::Linked).empty());
}

// What a compressed section states as the size of its data
static UINT32 statedSize(const Parsed & parsed, const UModelIndex & section)
{
    const UByteArray header = parsed.model.header(section);
    const size_t size = (size_t)header.size();
    REQUIRE(size > sizeof(EFI_COMPRESSION_SECTION));
    EFI_COMPRESSION_SECTION compression = { };
    REQUIRE(ByteReader(header).read(size - sizeof(compression), compression));
    return compression.UncompressedLength;
}

static const size_t ADDED = 0x40;

// Data in a compressed section get longer, and its header has to have another size then
static void checkPackedSection(const std::string & packed, const size_t oldHeader, const size_t newHeader)
{
    const std::string file = ffsFile('V', EFI_FV_FILETYPE_FREEFORM, packed);
    const Parsed before(imageWith(file, EFI_FIRMWARE_FILE_SYSTEM3_GUID));
    const UModelIndex section = before.model.index(0, 0, before.file('V'));
    REQUIRE(before.model.headerSize(section) == oldHeader + sizeof(EFI_COMPRESSION_SECTION));
    const UModelIndex data = before.model.index(0, 0, section);
    REQUIRE(statedSize(before, section) == before.model.fullSize(data));
    const std::string longer = textOf(before.model.body(data)) + std::string(ADDED, 'n');
    std::string image;
    REQUIRE(built(before, replacing(data, longer, true), image).error == ReplaceErrors::None);
    const Parsed after(image);
    CHECK(after.messages == before.messages);
    const UModelIndex newSection = after.model.index(0, 0, after.file('V'));
    CHECK(after.model.headerSize(newSection) == newHeader + sizeof(EFI_COMPRESSION_SECTION));
    const UModelIndex newData = after.model.index(0, 0, newSection);
    CHECK(statedSize(after, newSection) == after.model.fullSize(newData));
    CHECK(textOf(after.model.body(newData)) == longer);
}

TEST_CASE("A packed section states the size of its data behind a longer header, and behind a shorter one again")
{
    const std::string data = ffsSection(EFI_SECTION_RAW, std::string(0x40, 'd'));
    const std::string packed =
        compressedSection(tianoCompress(toBytes(data), COMPRESSION_ALGORITHM_TIANO), (UINT32)data.size());
    checkPackedSection(textOf(withSectionHeader(toBytes(packed), true)), sizeof(EFI_COMMON_SECTION_HEADER2),
                       SECTION_HEADER);

    // Data that are only stored make a section of 16 MB without packing anything
    const size_t headers = 2 * SECTION_HEADER + sizeof(EFI_COMPRESSION_SECTION);
    const std::string large = ffsSection(EFI_SECTION_RAW, std::string(LARGE - 0x28 - headers, 'd'));
    std::string stored = compressedSection(toBytes(large), (UINT32)large.size());
    stored[headers - SECTION_HEADER - 1] = EFI_NOT_COMPRESSED;
    checkPackedSection(stored, SECTION_HEADER, sizeof(EFI_COMMON_SECTION_HEADER2));
}

TEST_CASE("A volume gets smaller again, and with it the header of its section")
{
    const std::string file = volumeFile(fillerOf(8) + volumeSection(fullVolume(LARGE - BLOCK)));
    const Parsed first(imageWith(file, EFI_FIRMWARE_FILE_SYSTEM2_GUID));
    std::string larger;
    REQUIRE(built(first, newFileIn(first, 'I'), larger).error == ReplaceErrors::None);
    // Volumes don't get smaller by themselves, so another one takes its place
    const Parsed before(larger);
    const UModelIndex section = before.model.parent(volumeOfFile(before, 'I'));
    std::string image;
    std::vector<BuildLogEntry> log;
    const std::string smaller = fullVolume(LARGE - BLOCK);
    REQUIRE(built(before, replacing(section, smaller, true), image, &log).error == ReplaceErrors::None);
    const Parsed after(image);
    CHECK(after.messages == before.messages);
    CHECK(textOf(after.model.full(after.file('V'))) == file);
    CHECK(hasVersion3(after, volumeOfFile(after, 'V')));
    CHECK(entriesOf(log, BuildResults::NewVersion).empty());

    // Without a filler that can take the 4 bytes, the longer header stays
    const UModelIndex filler = before.model.index(0, 0, before.file('V'));
    const std::string note = ffsSection(EFI_SECTION_RAW, "note");
    REQUIRE(built(before, replacing(filler, note, false), image).error == ReplaceErrors::None);
    const Parsed withNote(image);
    const UModelIndex kept = withNote.model.parent(volumeOfFile(withNote, 'I'));
    REQUIRE(withNote.model.headerSize(kept) == sizeof(EFI_COMMON_SECTION_HEADER2));
    REQUIRE(built(withNote, replacing(kept, smaller, true), image).error == ReplaceErrors::None);
    const Parsed afterNote(image);
    const UModelIndex newSection = afterNote.model.parent(volumeOfFile(afterNote, 'I'));
    CHECK(headerOf(afterNote, newSection) == std::string("\xFF\xFF\xFF\x17\x08\xFF\xFF\x00", 8));
}

static const UINT32 VOLUME_ADDRESS = 0x820000;

// A volume with a module, and a large file with raw data and another one. Both are linked for the volume
static std::string volumeWithLargeModule(const std::string & data)
{
    const size_t first = VOLUME_HEADER + FILE_HEADER + SECTION_HEADER;
    const std::string fileM = ffsFile('M', EFI_FV_FILETYPE_PEIM, teLinkedFor(VOLUME_ADDRESS + (UINT32)first));
    const std::string raw = aligned4(ffsSection(EFI_SECTION_RAW, data));
    const size_t second = VOLUME_HEADER + ALIGN8(fileM.size()) + FILE_HEADER + raw.size() + SECTION_HEADER;
    const std::string fileN =
        ffsFile('N', EFI_FV_FILETYPE_PEIM, raw + teLinkedFor(VOLUME_ADDRESS + (UINT32)second));
    const std::string files[] = { fileM, fileN };
    return withFileSystem(ffsVolume(std::vector<std::string>(files, files + 2), OUTER_SIZE),
                          EFI_FIRMWARE_FILE_SYSTEM3_GUID);
}

TEST_CASE("Code behind a header that gets longer is linked for its new place")
{
    const Parsed before(volumeWithLargeModule(std::string(LARGE - 0x1000, 'r')));
    const std::string data(LARGE - 0x100, 'r');
    const UModelIndex raw = before.model.index(0, 0, before.file('N'));
    std::string image;
    REQUIRE(built(before, replacing(raw, data, true), image).error == ReplaceErrors::None);
    const Parsed after(image);
    CHECK(after.messages == before.messages);
    REQUIRE(after.model.headerSize(after.file('N')) == sizeof(EFI_FFS_FILE_HEADER2));
    const UModelIndex code = after.model.index(1, 0, after.file('N'));
    const UINT32 address = VOLUME_ADDRESS + after.model.base(code) + (UINT32)SECTION_HEADER;
    CHECK(textOf(after.model.full(code)) == teLinkedFor(address));
    CHECK(after.model.full(after.file('M')) == before.model.full(before.file('M')));
}

TEST_CASE("A small file that comes with a longer header is no reason for another version")
{
    std::string file = fileWith('A', 0x100);
    put(file, 0x14, file.size(), 3);
    const std::string longer = textOf(withFileHeader(toBytes(file), true));
    const Parsed before(imageWith(fileWith('A', 0x20) + fileWith('B', 0x20), EFI_FIRMWARE_FILE_SYSTEM2_GUID));
    const ItemChanges changes[] = { replacing(before.file('A'), longer, false),
                                    inserting(before.file('A'), InsertPlaces::Behind, longer) };
    for (size_t i = 0; i < sizeof(changes) / sizeof(changes[0]); i++) {
        CAPTURE(i);
        std::string image;
        std::vector<BuildLogEntry> log;
        REQUIRE(built(before, changes[i], image, &log).error == ReplaceErrors::None);
        CHECK(entriesOf(log, BuildResults::NewVersion).empty());
        CHECK(entriesOf(log, BuildResults::OtherHeader).empty());
    }
}

TEST_CASE("New files and sections of 16 MB get the header they need")
{
    const std::string data(LARGE, 'x');
    const std::string file = ffsFile('X', EFI_FV_FILETYPE_RAW, data);
    const UByteArray fileSystems[] = { EFI_FIRMWARE_FILE_SYSTEM3_GUID, EFI_FIRMWARE_FILE_SYSTEM2_GUID };
    for (size_t i = 0; i < 2; i++) {
        CAPTURE(i);
        const Parsed before(imageWith(fileWith('A', 0x20), fileSystems[i]));
        std::string image;
        std::vector<BuildLogEntry> log;
        REQUIRE(built(before, inserting(before.file('A'), InsertPlaces::Behind, file), image, &log).error
                == ReplaceErrors::None);
        const Parsed after(image);
        CHECK(after.messages == before.messages);
        CHECK(after.model.headerSize(after.file('X')) == sizeof(EFI_FFS_FILE_HEADER2));
        CHECK(textOf(after.model.body(after.file('X'))) == data);
        CHECK(hasVersion3(after, volumeOfFile(after, 'X')));
        CHECK(entriesOf(log, BuildResults::NewVersion).size() == i);

        // The same file as it is in the new image has the longer header already
        std::string again;
        const std::string whole = textOf(after.model.full(after.file('X')));
        REQUIRE(built(before, inserting(before.file('A'), InsertPlaces::Behind, whole), again).error
                == ReplaceErrors::None);
        CHECK(again == image);

        std::string withSection;
        const std::string section = ffsSection(EFI_SECTION_RAW, data);
        REQUIRE(built(before, inserting(before.file('A'), InsertPlaces::Into, section), withSection).error
                == ReplaceErrors::None);
        const Parsed afterSection(withSection);
        CHECK(afterSection.messages == before.messages);
        const UModelIndex newSection = afterSection.model.index(1, 0, afterSection.file('A'));
        CHECK(headerOf(afterSection, newSection) == std::string("\xFF\xFF\xFF\x19\x08\x00\x00\x01", 8));
        CHECK(textOf(afterSection.model.body(newSection)) == data);
        CHECK(hasVersion3(afterSection, volumeOfFile(afterSection, 'A')));
    }
}

static ImageChange changeOf(const UINT8 kind, const UModelIndex & index, const std::string & bytes)
{
    const ImageChange change = { kind, index, toBytes(bytes), UString() };
    return change;
}

static BuildOutcome outcomeOf(const Parsed & before, const UINT8 kind, const UModelIndex & index,
                              const std::string & bytes)
{
    return tryChanges(before.image(), std::vector<ImageChange>(1, changeOf(kind, index, bytes)));
}

static bool hasQuestion(const BuildOutcome & outcome, const UINT8 risk)
{
    for (size_t i = 0; i < outcome.questions.size(); i++) {
        if (outcome.questions[i].risk == risk)
            return true;
    }
    return false;
}

// The questions, each with its items
static std::string questionsOf(const BuildOutcome & outcome)
{
    std::string text;
    for (size_t i = 0; i < outcome.questions.size(); i++) {
        text += str(riskName(outcome.questions[i].risk)) + ":";
        for (size_t k = 0; k < outcome.questions[i].items.size(); k++)
            text += " " + str(pathOf(outcome.questions[i].items[k].index));
        text += "\n";
    }
    return text;
}

TEST_CASE("One question names each volume that becomes one of version 3, and what is one stays so without any")
{
    // The volume grows over the limit, and with it the one around it
    const std::string file = volumeFile(fillerOf(8) + volumeSection(fullVolume(LARGE - 3 * BLOCK)));
    const std::string middle = withSmallBlocks(ffsVolume(std::vector<std::string>(1, file), LARGE - BLOCK));
    const std::string outer =
        ffsFile('W', EFI_FV_FILETYPE_FIRMWARE_VOLUME_IMAGE, fillerOf(8) + volumeSection(middle), ALIGNED_TO_10H);
    const Parsed before(imageWith(outer, EFI_FIRMWARE_FILE_SYSTEM2_GUID));
    const std::string added = fileWith('N', 3 * BLOCK);
    const BuildOutcome first = outcomeOf(before, ChangeKinds::InsertInto, volumeOfFile(before, 'I'), added);
    CHECK(first.refusals.empty());
    REQUIRE(first.canBeSaved());
    CHECK(questionsOf(first)
          == "volume-version: "
              + str(pathOf(volumeOfFile(before, 'V')))
              + " "
              + str(pathOf(volumeOfFile(before, 'W')))
              + "\n");

    const Parsed saved(textOf(first.image));
    CHECK(saved.messages == before.messages);
    CHECK(hasVersion3(saved, volumeOfFile(saved, 'V')));
    CHECK(hasVersion3(saved, volumeOfFile(saved, 'W')));
    const BuildOutcome second =
        outcomeOf(saved, ChangeKinds::InsertInto, volumeOfFile(saved, 'I'), fileWith('M', NEW_FILE));
    CHECK(second.refusals.empty());
    CHECK(second.canBeSaved());
    CHECK(questionsOf(second) == "");
}

// A volume section over the limit, with the longer header that it needs. None of the files is over it
static std::string largeVolumeSection()
{
    const std::string files[] = { plainFile('J', LARGE / 2), plainFile('K', LARGE / 2) };
    const std::string volume = ffsVolume(std::vector<std::string>(files, files + 2), LARGE + BLOCK);
    return textOf(withSectionHeader(toBytes(volumeSection(volume)), true));
}

TEST_CASE("Whole sections of 16 MB can come into any volume of the UEFI format")
{
    const std::string large = largeVolumeSection();
    const std::string largeRaw =
        textOf(withSectionHeader(toBytes(ffsSection(EFI_SECTION_RAW, std::string(LARGE, 'x'))), true));
    const UByteArray fileSystems[] = { EFI_FIRMWARE_FILE_SYSTEM3_GUID, EFI_FIRMWARE_FILE_SYSTEM2_GUID };
    for (size_t i = 0; i < sizeof(fileSystems) / sizeof(fileSystems[0]); i++) {
        CAPTURE(i);
        const std::string file = volumeFile(fillerOf(8) + volumeSection(fullVolume(LARGE / 2)));
        const Parsed before(imageWith(file, fileSystems[i]));
        const UModelIndex holder = before.file('V');
        const UModelIndex section = before.model.index(1, 0, holder);
        // The other section goes to have room
        const struct {
            ImageChange change;
            bool isAlone;
        } cases[] = {
            { changeOf(ChangeKinds::Replace, section, large), true },
            { changeOf(ChangeKinds::ReplaceBody, holder, fillerOf(4) + large), true },
            { changeOf(ChangeKinds::InsertInto, holder, largeRaw), false },
            { changeOf(ChangeKinds::InsertBefore, section, largeRaw), false },
        };
        for (size_t k = 0; k < sizeof(cases) / sizeof(cases[0]); k++) {
            CAPTURE(k);
            BuildSession session(&before.model);
            UString problem;
            CHECK(session.add(cases[k].change, problem) > 0);
            CHECK(str(problem) == "");
            std::vector<ImageChange> changes(1, cases[k].change);
            if (!cases[k].isAlone)
                changes.push_back(changeOf(ChangeKinds::Remove, section, ""));
            const BuildOutcome outcome = tryChanges(before.image(), changes);
            CHECK(outcome.refusals.empty());
            CHECK(hasQuestion(outcome, RiskKinds::VolumeVersion) == (i == 1));
        }

        // One that states more than there is, is no whole one
        BuildSession session(&before.model);
        UString problem;
        const std::string cut = large.substr(0, large.size() - 1);
        CHECK(session.add(changeOf(ChangeKinds::InsertInto, holder, cut), problem) == 0);
        CHECK(session.add(changeOf(ChangeKinds::InsertInto, holder, large + "xxx"), problem) == 0);
    }
}

TEST_CASE("New packed data with a section of 16 MB make their volume one of version 3")
{
    const std::string packed = zlibSection(fillerOf(4) + largeVolumeSection());
    const std::string file = ffsFile('W', EFI_FV_FILETYPE_FIRMWARE_VOLUME_IMAGE, packed, ALIGNED_TO_10H);
    const std::string small = volumeFile(zlibSection(fillerOf(8) + volumeSection(fullVolume(0x4000))));
    const struct {
        UByteArray fileSystem;
        bool hasNewCores;
    } cases[] = { { EFI_FIRMWARE_FILE_SYSTEM3_GUID, false },
                  { EFI_FIRMWARE_FILE_SYSTEM2_GUID, true },
                  { EFI_FIRMWARE_FILE_SYSTEM2_GUID, false } };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const Parsed before(imageWith(small, cases[i].fileSystem, cases[i].hasNewCores));
        const UModelIndex volume = volumeOfFile(before, 'V');
        const bool isOld = cases[i].fileSystem == EFI_FIRMWARE_FILE_SYSTEM2_GUID;
        const ImageChange changes[] = {
            changeOf(ChangeKinds::Replace, before.file('V'), file),
            changeOf(ChangeKinds::InsertBehind, before.file('V'), file),
            changeOf(ChangeKinds::InsertInto, volume, file),
            changeOf(ChangeKinds::Replace, before.model.index(0, 0, before.file('V')), packed),
        };
        for (size_t k = 0; k < sizeof(changes) / sizeof(changes[0]); k++) {
            CAPTURE(k);
            const BuildOutcome outcome = tryChanges(before.image(), std::vector<ImageChange>(1, changes[k]));
            if (isOld && !cases[i].hasNewCores) {
                REQUIRE(outcome.refusals.size() == 1);
                CHECK(outcome.refusals[0].error == ReplaceErrors::NeedsVersion3);
                CHECK(str(outcome.refusals[0].tried.text)
                      == "A section in the new data gets larger than 16 MB, and FFSv2 can't hold that");
                CHECK(str(outcome.refusals[0].inTheWay.text) == "The PEI core can't read FFSv3");
                CHECK(outcome.refusals[0].inTheWay.index == before.file('P'));
                continue;
            }
            CHECK(outcome.refusals.empty());
            std::string questions;
            if (isOld)
                questions = "volume-version: " + str(pathOf(volume)) + "\n";
            CHECK(questionsOf(outcome) == questions);
            const Parsed after(textOf(outcome.image));
            CHECK(after.messages == before.messages);
            const char letter = k == 3 ? 'V' : 'W';
            CHECK(textOf(after.model.body(after.file(letter))) == packed);
            CHECK(hasVersion3(after, volumeOfFile(after, letter)));
        }
    }
}

TEST_CASE("What was in an image already doesn't make a volume one of version 3")
{
    // A section with the longer header in a volume of version 2, as no builder should make it
    const std::string file = volumeFile(zlibSection(fillerOf(4) + largeVolumeSection()));
    const Parsed before(imageWith(fileWith('A', 0x20) + file, EFI_FIRMWARE_FILE_SYSTEM2_GUID));
    const BuildOutcome changed = outcomeOf(before, ChangeKinds::Replace, before.file('A'), fileWith('B', 0x40));
    CHECK(changed.refusals.empty());
    CHECK(questionsOf(changed) == "");

    // One in a volume of its own is about that
    const Parsed other(imageWith(fileWith('A', 0x20), EFI_FIRMWARE_FILE_SYSTEM2_GUID));
    const std::string inner = volumeOf(file, fileWith('C', 0x20));
    const std::string holder =
        ffsFile('H', EFI_FV_FILETYPE_FIRMWARE_VOLUME_IMAGE, fillerOf(8) + volumeSection(inner), ALIGNED_TO_10H);
    const BuildOutcome inserted = outcomeOf(other, ChangeKinds::InsertBehind, other.file('A'), holder);
    CHECK_FALSE(hasQuestion(inserted, RiskKinds::VolumeVersion));
}

TEST_CASE("The cores of the new image decide whether a volume can become one of version 3")
{
    const Parsed old(imageWith(fileWith('A', 0x20), EFI_FIRMWARE_FILE_SYSTEM2_GUID, false));
    const Parsed known(imageWith(fileWith('A', 0x20), EFI_FIRMWARE_FILE_SYSTEM2_GUID));
    const std::string file = ffsFile('X', EFI_FV_FILETYPE_RAW, std::string(LARGE, 'x'));
    const UModelIndex peiCode = known.model.index(0, 0, known.file('P'));
    const UModelIndex dxeCode = known.model.index(0, 0, known.file('D'));
    const std::string noPeiCore = "The PEI core can't read FFSv3";
    const std::string noDxeCore = "The DXE core can't read FFSv3";
    const struct {
        const Parsed & before;
        ImageChange change;
        std::string reason; // Empty if nothing is in the way
    } cases[] = {
        { old, changeOf(ChangeKinds::ReplaceBody, old.model.index(0, 0, old.file('P')), coreCode(true)), "" },
        { old, changeOf(ChangeKinds::Replace, old.file('P'), coreFile('P', EFI_FV_FILETYPE_PEI_CORE)), "" },
        { old, changeOf(ChangeKinds::ReplaceBody, old.file('A'), "other"), noPeiCore },
        { known, changeOf(ChangeKinds::ReplaceBody, peiCode, coreCode(false)), noPeiCore },
        { known, changeOf(ChangeKinds::ReplaceBody, dxeCode, coreCode(false)), noDxeCore },
        { known, changeOf(ChangeKinds::Replace, known.file('D'), coreFile('D', EFI_FV_FILETYPE_DXE_CORE, false)),
          noDxeCore },
        { known,
          changeOf(ChangeKinds::InsertBehind, known.file('D'), coreFile('E', EFI_FV_FILETYPE_DXE_CORE, false)),
          noDxeCore },
        { known, changeOf(ChangeKinds::Remove, known.file('D'), ""),
          "The image has no DXE core, so nothing tells whether its firmware can read FFSv3" },
        { known, changeOf(ChangeKinds::InsertBehind, known.file('A'), coreFile('Q', EFI_FV_FILETYPE_PEI_CORE)),
          "The volume has a SEC or PEI core, which firmware finds in ways of its own" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const Parsed & before = cases[i].before;
        std::vector<ImageChange> changes(1, cases[i].change);
        changes.push_back(changeOf(ChangeKinds::InsertBehind, before.file('A'), file));
        const BuildOutcome outcome = tryChanges(before.image(), changes);
        if (cases[i].reason.empty()) {
            CHECK(outcome.refusals.empty());
            CHECK(hasQuestion(outcome, RiskKinds::VolumeVersion));
            continue;
        }
        REQUIRE(outcome.refusals.size() == 1);
        const BuildRefusal & refusal = outcome.refusals[0];
        CHECK(refusal.kind == RefusalKinds::Build);
        CHECK(refusal.error == ReplaceErrors::NeedsVersion3);
        CHECK(str(refusal.tried.text) == "The new item gets larger than 16 MB, and FFSv2 can't hold that");
        CHECK(str(refusal.inTheWay.text) == cases[i].reason);
        CHECK(str(refusal.waysOut) == "Use a smaller one");
        CHECK_FALSE(hasQuestion(outcome, RiskKinds::VolumeVersion));
    }
}

static std::string longSection(const std::string & section)
{
    return textOf(withSectionHeader(toBytes(section), true));
}

// A file with the longer header, whatever its size is, and the right checksum for that
static std::string longFile(const std::string & file)
{
    std::string bytes = textOf(withFileHeader(toBytes(file), true));
    const size_t sumOffset = offsetof(EFI_FFS_FILE_HEADER, IntegrityCheck);
    bytes[sumOffset] = 0;
    UINT8 sum = 0;
    for (size_t i = 0; i < sizeof(EFI_FFS_FILE_HEADER2); i++) {
        if (i != sumOffset + 1 && i != offsetof(EFI_FFS_FILE_HEADER, State))
            sum = (UINT8)(sum + (UINT8)bytes[i]);
    }
    bytes[sumOffset] = (char)(UINT8)(0U - sum);
    return bytes;
}

TEST_CASE("Data that take what a shorter header gives up are laid out anew")
{
    static const size_t SIZE = 0x1000;
    static const size_t ALIGNMENT = 0x10;
    // The data of the file begin at a multiple of 10h behind the longer header, which the file doesn't need
    const std::string file = longFile(ffsFile('R', EFI_FV_FILETYPE_RAW, std::string(SIZE, 'r'), ALIGNED_TO_10H));
    const std::string files = padFile(FILE_HEADER + ALIGNMENT) + file + fileWith('B', 0x20);
    const Parsed before(imageWith(files, EFI_FIRMWARE_FILE_SYSTEM3_GUID));
    const UModelIndex oldFile = before.file('R');
    REQUIRE(before.model.headerSize(oldFile) == sizeof(EFI_FFS_FILE_HEADER2));
    REQUIRE((before.model.offset(oldFile) + sizeof(EFI_FFS_FILE_HEADER2)) % ALIGNMENT == 0);
    const std::string body(SIZE + sizeof(EFI_FFS_FILE_HEADER2) - FILE_HEADER, 's');
    const BuildOutcome outcome = outcomeOf(before, ChangeKinds::ReplaceBody, oldFile, body);
    CHECK(outcome.refusals.empty());
    CHECK(questionsOf(outcome) == "");
    const Parsed after(textOf(outcome.image));
    CHECK(after.messages == before.messages);
    const UModelIndex newFile = after.file('R');
    CHECK(after.model.headerSize(newFile) == FILE_HEADER);
    CHECK((after.model.offset(newFile) + FILE_HEADER) % ALIGNMENT == 0);
    CHECK(textOf(after.model.body(newFile)) == body);

    // A volume behind a filler keeps its place in the same way
    const std::string small = longSection(volumeSection(fullVolume(0x4000)));
    const Parsed volume(imageWith(volumeFile(fillerOf(4) + small), EFI_FIRMWARE_FILE_SYSTEM3_GUID));
    const UModelIndex section = volume.model.index(1, 0, volume.file('V'));
    const std::string larger = fullVolume(0x4000) + std::string(4, '\0');
    std::string image;
    REQUIRE(built(volume, replacing(section, larger, true), image).error == ReplaceErrors::None);
    const Parsed newVolume(image);
    const UModelIndex newSection = newVolume.model.index(1, 0, newVolume.file('V'));
    CHECK(newVolume.model.headerSize(newSection) == SECTION_HEADER);
    CHECK(dataPlace(newVolume, newSection) == dataPlace(volume, section));
    CHECK(textOf(newVolume.model.body(newSection)) == larger);
}

TEST_CASE("A hash over the header of a volume that becomes one of version 3 is asked about as well")
{
    Parsed before(imageWith(fileWith('A', 0x20), EFI_FIRMWARE_FILE_SYSTEM2_GUID));
    const UModelIndex volume = volumeOfFile(before, 'A');
    INTEGRITY_RECORD record = { };
    record.offset = before.model.base(volume);
    record.size = before.model.headerSize(volume);
    record.group = 100;
    record.mechanism = IntegrityMechanisms::HpRanges;
    record.result = IntegrityResults::Valid;
    REQUIRE(before.model.addRecord(before.model.index(0, 0), record));
    // The file states a size that is cut off, as nothing else fits into its header
    const std::string file = ffsFile('X', EFI_FV_FILETYPE_RAW, std::string(LARGE, 'x'));
    const BuildOutcome outcome = outcomeOf(before, ChangeKinds::InsertBehind, before.file('A'), file);
    CHECK(outcome.refusals.empty());
    CHECK(questionsOf(outcome) == "broken-hash: 0\nvolume-version: " + str(pathOf(volume)) + "\n");
}

TEST_SUITE_END();

} // namespace
