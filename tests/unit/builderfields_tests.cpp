/* builderfields_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The fields the builder calculates, on items whose bytes are written out here.
 */

#include <algorithm>
#include <cstddef>
#include <string>
#include <utility>
#include <vector>

#include "cbfs_images.h"
#include "image_helpers.h"
#include "unit_tests.h"
#include "../../common/builderfields.h"
#include "../../common/formats/hp/hp_version_block.h"
#include "../../common/formats/hp/hp_volume_blocks.h"
#include "../../common/formats/intel/intel_fit.h"
#include "../../common/formats/intel/intel_vbt.h"
#include "../../common/formats/phoenix/phoenix_hash_file.h"
#include "../../common/formats/uefi/uefi_acpi.h"
#include "../../common/formats/uefi/uefi_file.h"
#include "../../common/formats/uefi/uefi_section.h"
#include "../../common/formats/uefi/uefi_volume.h"
#include "../../common/utility.h"

namespace {

static FieldFacts factsOf(const UINT32 headerSize, const UINT8 ffsVersion, const UINT8 revision)
{
    FieldFacts facts = { };
    facts.headerSize = headerSize;
    facts.ffsVersion = ffsVersion;
    facts.volumeRevision = revision;
    return facts;
}

// Calculates the fields one after the other and writes each, as the builder does. Returns their names
static std::vector<std::string> writeFields(std::string & bytes, const std::vector<FieldCalculator> & fields,
                                            const FieldFacts & facts)
{
    UByteArray item = toBytes(bytes);
    std::vector<std::string> names;
    for (size_t i = 0; i < fields.size(); i++) {
        DerivedField field = { };
        if (!fields[i](item, facts, field))
            continue;
        names.push_back(field.name);
        writeField(item, field);
        CHECK(storedValue(item, field) == field.value);
    }
    bytes = std::string(item.constData(), (size_t)item.size());
    return names;
}

// A file of 16 GUID bytes 41h, type 2 and state F8h. All that is calculated is FFh
static std::string fileOf(const UINT8 attributes, const std::string & body)
{
    return std::string(16, 'A') + "\xFF\xFF\x02" + std::string(1, (char)attributes) + "\xFF\xFF\xFF\xF8" + body;
}

TEST_CASE("The size of a section is calculated over all of it")
{
    std::string section = "\xEE\xEE\xEE\x19"
                          "abcde";
    const std::vector<std::string> names = writeFields(section, sectionFields(), factsOf(4, FFS_VERSION_2, 2));
    CHECK(names == std::vector<std::string>(1, "Section size"));
    CHECK(section
          == std::string("\x09\x00\x00\x19"
                         "abcde",
                         9));
}

TEST_CASE("The size of a large section is calculated in its extended header, in version 3 only")
{
    const std::string large = "\xFF\xFF\xFF\x19\xEE\xEE\xEE\xEE"
                              "abcde";
    std::string version3 = large;
    (void)writeFields(version3, sectionFields(), factsOf(8, FFS_VERSION_3, 2));
    CHECK(version3
          == std::string("\xFF\xFF\xFF\x19\x0D\x00\x00\x00"
                         "abcde",
                         13));
    std::string version2 = large;
    (void)writeFields(version2, sectionFields(), factsOf(4, FFS_VERSION_2, 2));
    CHECK(version2
          == std::string("\x0D\x00\x00\x19\xEE\xEE\xEE\xEE"
                         "abcde",
                         13));
}

// A GUIDed section with a CRC32 of EEEEEEEEh behind its header and the data from the offset given on
static std::string crc32Section(const std::string & start, const UINT8 dataOffset, const std::string & data)
{
    const std::string guid(EFI_GUIDED_SECTION_CRC32.constData(), 16);
    return start
        + guid
        + std::string(1, (char)dataOffset)
        + std::string("\x00\x02\x00", 3)
        + "\xEE\xEE\xEE\xEE"
        + data;
}

TEST_CASE("The CRC32 of a GUIDed section is calculated over its data")
{
    // The CRC32 of the digits 1 to 9 is CBF43926h
    std::string section = crc32Section(std::string("\x25\x00\x00\x02", 4), 0x1C, "123456789");
    const std::vector<std::string> names = writeFields(section, sectionFields(), factsOf(0x1C, FFS_VERSION_2, 2));
    REQUIRE(names.size() == 2);
    CHECK(names[1] == "Section checksum");
    CHECK(section.substr(0x18, 4) == "\x26\x39\xF4\xCB");
    CHECK(section.substr(0x1C) == "123456789");

    std::string large = crc32Section("\xFF\xFF\xFF\x02\xEE\xEE\xEE\xEE", 0x20, "123456789");
    CHECK(writeFields(large, sectionFields(), factsOf(0x20, FFS_VERSION_3, 2)).size() == 2);
    CHECK(large.substr(0x1C, 4) == "\x26\x39\xF4\xCB");
}

TEST_CASE("Only a CRC32 section with room for it has a CRC32 to calculate")
{
    std::string other = crc32Section(std::string("\x25\x00\x00\x02", 4), 0x1C, "123456789");
    other[4] = '?';
    CHECK(writeFields(other, sectionFields(), factsOf(0x1C, FFS_VERSION_2, 2)).size() == 1);
    // The data starts where the CRC32 should be
    std::string noRoom = crc32Section(std::string("\x25\x00\x00\x02", 4), 0x18, "123456789");
    CHECK(writeFields(noRoom, sectionFields(), factsOf(0x18, FFS_VERSION_2, 2)).size() == 1);
    // A raw section whose data looks like the GUID
    std::string raw = crc32Section(std::string("\x25\x00\x00\x19", 4), 0x1C, "123456789");
    CHECK(writeFields(raw, sectionFields(), factsOf(0x1C, FFS_VERSION_2, 2)).size() == 1);
}

TEST_CASE("A GUIDed section whose data begins inside of its own header has no sizes in front of the data")
{
    const struct {
        const UByteArray & guid;
        size_t fields; // With the size of the section
    } cases[] = {
        { EFI_GUIDED_SECTION_BROTLI, 3 },
        { EFI_GUIDED_SECTION_ZLIB_AMD, 2 },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const std::string guid(cases[i].guid.constData(), 16);
        const UINT8 dataOffsets[] = { 0x18, 0x17, 4, 1 };
        for (size_t k = 0; k < sizeof(dataOffsets); k++) {
            CAPTURE(k);
            const std::string header =
                guid + std::string(1, (char)dataOffsets[k]) + std::string("\x00\x01\x00", 3);
            std::string section = std::string("\xEE\xEE\xEE\x02") + header + std::string(0x200, 'd');
            FieldFacts facts = factsOf(dataOffsets[k], FFS_VERSION_2, 2);
            facts.hasOtherSize = true;
            facts.unpackedSize = 0x1234;
            facts.unpackerMemory = 0x5678;
            const size_t expected = k == 0 ? cases[i].fields : 1;
            CHECK(writeFields(section, sectionFields(), facts).size() == expected);
            CHECK(section.substr(4, header.size()) == header);
        }
    }
}

TEST_CASE("A compressed section states the size of its data only if its header has a field for it")
{
    // Older Phoenix firmware has the stream right behind the common header
    const std::string start = std::string("\xEE\xEE\xEE\x01", 4) + "stream";
    FieldFacts facts = factsOf(4, FFS_VERSION_2, 2);
    facts.hasOtherSize = true;
    facts.unpackedSize = 0x1234;
    std::string section = start;
    CHECK(writeFields(section, sectionFields(), facts).size() == 1);
    CHECK(section.substr(4) == "stream");
    facts.headerSize = 9;
    section = start;
    CHECK(writeFields(section, sectionFields(), facts).size() == 2);
    CHECK(section.substr(4) == std::string("\x34\x12\0\0am", 6));
}

TEST_CASE("The size and the checksums of a file are calculated in their order")
{
    // The data sums up to 6, and the header to 410h for the GUID, 2, 40h and 1Bh
    std::string file = fileOf(FFS_ATTRIB_CHECKSUM, "\x01\x02\x03");
    const std::vector<std::string> names = writeFields(file, fileFields(), factsOf(24, FFS_VERSION_2, 2));
    REQUIRE(names.size() == 3);
    CHECK(names[0] == "File size");
    CHECK(names[1] == "File data checksum");
    CHECK(names[2] == "File header checksum");
    const std::string header = std::string(16, 'A') + std::string("\x93\xFA\x02\x40\x1B\x00\x00\xF8", 8);
    CHECK(file == header + "\x01\x02\x03");
}

TEST_CASE("The data checksum of a file that isn't summed is the fixed one of its revision")
{
    std::string revision1 = fileOf(0, "\x01\x02\x03");
    std::string revision2 = revision1;
    (void)writeFields(revision1, fileFields(), factsOf(24, FFS_VERSION_2, 1));
    CHECK(revision1.substr(16, 2) == "\xD3\x5A");
    (void)writeFields(revision2, fileFields(), factsOf(24, FFS_VERSION_2, 2));
    CHECK(revision2.substr(16, 2) == "\xD3\xAA");
}

TEST_CASE("A file without data has the fixed data checksum, or the sum of nothing")
{
    const struct {
        UINT8 attributes;
        UINT8 revision;
        UINT8 checksum;
    } cases[] = { { 0, 2, FFS_FIXED_CHECKSUM2 }, { 0, 1, FFS_FIXED_CHECKSUM }, { FFS_ATTRIB_CHECKSUM, 2, 0 } };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        std::string file = fileOf(cases[i].attributes, "");
        file[17] = 0x12;
        CAPTURE(i);
        const FieldFacts facts = factsOf(24, FFS_VERSION_2, cases[i].revision);
        CHECK(writeFields(file, fileFields(), facts).size() == 3);
        CHECK((UINT8)file[17] == cases[i].checksum);
    }
}

TEST_CASE("The tail of a file is the inverse of its two checksums, in revision 1 only")
{
    // 410h, 2, 1 and 1Dh in the header. The tail isn't part of the data the checksum is over
    std::string file = fileOf(FFS_ATTRIB_TAIL_PRESENT, "\x01\x02\x03\xEE\xEE");
    FieldFacts facts = factsOf(24, FFS_VERSION_2, 1);
    facts.tailSize = 2;
    const std::vector<std::string> names = writeFields(file, fileFields(), facts);
    REQUIRE(names.size() == 4);
    CHECK(names[3] == "File tail");
    CHECK(file.substr(16, 2) == "\xD0\x5A");
    CHECK(file.substr(24) == "\x01\x02\x03\x2F\xA5");

    std::string summed = fileOf(FFS_ATTRIB_TAIL_PRESENT | FFS_ATTRIB_CHECKSUM, "\x01\x02\x03\xEE\xEE");
    (void)writeFields(summed, fileFields(), facts);
    CHECK(summed.substr(16, 2) == "\x90\xFA");
    CHECK(summed.substr(24) == "\x01\x02\x03\x6F\x05");
}

TEST_CASE("The size of a large file is calculated behind its header, in the width of its version")
{
    // Version 3 has 8 bytes there, and the header checksum covers them: 410h, 2, 1, 2FDh and 23h
    std::string version3 = fileOf(FFS_ATTRIB_LARGE_FILE, std::string(8, '\xEE') + "\x01\x02\x03");
    const std::vector<std::string> names = writeFields(version3, fileFields(), factsOf(32, FFS_VERSION_3, 2));
    CHECK(names.size() == 3);
    CHECK(version3.substr(16, 8) == "\xCD\xAA\x02\x01\xFF\xFF\xFF\xF8");
    CHECK(version3.substr(24) == std::string("\x23\x00\x00\x00\x00\x00\x00\x00\x01\x02\x03", 11));

    // The one of Lenovo in version 2 has 4: 410h, 2, 1, 2FDh and 1Fh
    std::string lenovo = fileOf(FFS_ATTRIB_LARGE_FILE, std::string(4, '\xEE') + "\x01\x02\x03");
    (void)writeFields(lenovo, fileFields(), factsOf(28, FFS_VERSION_2, 2));
    CHECK(lenovo.substr(16, 8) == "\xD1\xAA\x02\x01\xFF\xFF\xFF\xF8");
    CHECK(lenovo.substr(24) == std::string("\x1F\x00\x00\x00\x01\x02\x03", 7));
}

TEST_CASE("An item needs a longer header where its size doesn't fit the short one")
{
    // The size of all ones says that the header of a section goes on
    CHECK_FALSE(needsLongSectionHeader(0xFFFFFE));
    CHECK(needsLongSectionHeader(0xFFFFFF));
    CHECK(needsLongSectionHeader(0x1000000));
    // An attribute says it of a file
    CHECK_FALSE(needsLongFileHeader(0xFFFFFF));
    CHECK(needsLongFileHeader(0x1000000));
}

static const UINT32 LARGE_BODY = 0xFFFFFB; // Too large for a section by one byte

// Checks that an item with a longer header holds the same, that all fields but its checksums are right, and that
// it can get the short one back
static void checkSectionHeaders(const std::string & section, const std::string & longStart, const UINT8 dataOffset)
{
    const UByteArray before = toBytes(section);
    const std::string body = section.substr(dataOffset);
    const UByteArray larger = withSectionHeader(before, true);
    CHECK(byteString(larger).substr(0, longStart.size()) == longStart);
    CHECK(byteString(larger).substr(longStart.size()) == body);
    CHECK(withSectionHeader(larger, true) == larger);
    CHECK(withSectionHeader(larger, false) == before);
    CHECK(withSectionHeader(before, false) == before);
    std::string written = byteString(larger);
    (void)writeFields(written, sectionFields(), factsOf((UINT32)longStart.size(), FFS_VERSION_3, 2));
    CHECK(written == byteString(larger));
}

TEST_CASE("A section gets the longer header, and the fields behind it move")
{
    const std::string body = std::string(8, 'b');
    checkSectionHeaders(std::string("\x0C\x00\x00\x19", 4) + body,
                        std::string("\xFF\xFF\xFF\x19\x10\x00\x00\x00", 8), 4);
    // The data of a GUIDed section begins 4 bytes further, and its header says so
    const std::string guid(16, 'G');
    checkSectionHeaders(
        std::string("\x20\x00\x00\x02", 4) + guid + std::string("\x18\x00\x01\x00", 4) + body,
        std::string("\xFF\xFF\xFF\x02\x24\x00\x00\x00", 8) + guid + std::string("\x1C\x00\x01\x00", 4), 0x18);
    const std::string packed("\x78\x56\x34\x12\x01", 5);
    checkSectionHeaders(std::string("\x11\x00\x00\x01", 4) + packed + body,
                        std::string("\xFF\xFF\xFF\x01\x15\x00\x00\x00", 8) + packed, 9);

    std::string large = std::string("\x05\x00\x00\x19", 4) + std::string(LARGE_BODY, 'l');
    const std::string larger = byteString(withSectionHeader(toBytes(large), true));
    CHECK(larger.size() == 0x1000003);
    CHECK(larger.substr(0, 8) == std::string("\xFF\xFF\xFF\x19\x03\x00\x00\x01", 8));
    CHECK(larger.find_first_not_of('l', 8) == std::string::npos);
}

TEST_CASE("A file gets the longer header, and only its attribute for that changes")
{
    // An alignment of 200h and a data checksum
    std::string file = fileOf(0x58, std::string(8, 'b'));
    put(file, 20, file.size(), 3);
    const UByteArray before = toBytes(file);
    const UByteArray larger = withFileHeader(before, true);
    CHECK(byteString(larger)
          == file.substr(0, 19)
              + std::string("\x59\x00\x00\x00\xF8\x28\x00\x00\x00\x00\x00\x00\x00", 13)
              + std::string(8, 'b'));
    CHECK(withFileHeader(larger, true) == larger);
    CHECK(withFileHeader(larger, false) == before);
    CHECK(withFileHeader(before, false) == before);
    std::string written = byteString(larger);
    (void)writeFields(written, fileFields(), factsOf(32, FFS_VERSION_3, 2));
    CHECK(written.substr(0, 16) == file.substr(0, 16));
    CHECK(written.substr(18) == byteString(larger).substr(18));

    const std::string large = fileOf(0, std::string(0xFFFFE8, 'l'));
    CHECK(byteString(withFileHeader(toBytes(large), true)).substr(24, 8)
          == std::string("\x08\x00\x00\x01\x00\x00\x00\x00", 8));
}

TEST_CASE("Data without a whole header stays as it is")
{
    const std::string shorter[] = { "", "abc", std::string("\x08\x00\x00\x02GUID", 8), "\xFF\xFF\xFF\x19\x01" };
    for (size_t i = 0; i < sizeof(shorter) / sizeof(shorter[0]); i++) {
        CAPTURE(i);
        const UByteArray data = toBytes(shorter[i]);
        CHECK(withSectionHeader(data, true) == data);
        CHECK(withSectionHeader(data, false) == data);
        CHECK(withFileHeader(data, true) == data);
        CHECK(withFileHeader(data, false) == data);
    }
    const UByteArray cutFile = toBytes(fileOf(FFS_ATTRIB_LARGE_FILE, "1234"));
    CHECK(withFileHeader(cutFile, false) == cutFile);
}

TEST_CASE("A file known to state a size that is too small keeps it")
{
    // A Phoenix hash file with the size of its table, one entry of a SHA-256 hash
    std::string table(12 + 40, 'h');
    put(table, 0, PHOENIX_HASH_FILE_SIGNATURE, 8);
    put(table, 8, 1, 4);
    std::string hashFile = fileOf(0, table);
    hashFile.replace(0, 16, PHOENIX_HASH_FILE_GUID.constData(), 16);
    put(hashFile, 20, table.size(), 3);
    const std::string stated = hashFile.substr(20, 3);
    CHECK(writeFields(hashFile, fileFields(), factsOf(24, FFS_VERSION_2, 2)).size() == 2);
    CHECK(hashFile.substr(20, 3) == stated);
    // With any other size it is wrong
    put(hashFile, 20, table.size() + 1, 3);
    CHECK(writeFields(hashFile, fileFields(), factsOf(24, FFS_VERSION_2, 2)).size() == 3);
    CHECK(hashFile.substr(20, 3) == std::string("\x4C\x00\x00", 3));

    // A file with an encrypted volume of one block, whose signature is two integers of one byte
    std::string encrypted(16 + 16 + ENCRYPTED_DATA_SIGNATURE_SIZE, '\0');
    put(encrypted, 0, ENCRYPTED_DATA_SIGNATURE, 4);
    put(encrypted, 4, encrypted.size(), 4);
    encrypted.replace(32, 8, "\x30\x06\x02\x01r\x02\x01s");
    std::string file = fileOf(0, encrypted);
    put(file, 20, 0x40, 3);
    CHECK(writeFields(file, fileFields(), factsOf(24, FFS_VERSION_2, 2)).size() == 2);
    CHECK(file.substr(20, 3) == std::string("\x40\x00\x00", 3));
    // A size that is too large is wrong
    put(file, 20, 0x400, 3);
    CHECK(writeFields(file, fileFields(), factsOf(24, FFS_VERSION_2, 2)).size() == 3);
    CHECK(file.substr(20, 3) == std::string("\x80\x00\x00", 3));
}

// A volume of 48h bytes of header and the digits 1 to 9. All that can be calculated is EEh
static std::string volumeOf(const UINT64 length)
{
    std::string volume = std::string(8, '\0') + std::string(8, '\xEE') + std::string(16, 'G');
    volume += std::string(8, '\0') + "_FVH" + std::string(0x1C, '\0') + "123456789";
    put(volume, 0x20, length, 8);
    put(volume, 0x2C, 0x0004FEFF, 4);
    put(volume, 0x30, 0x48, 2);
    put(volume, 0x32, 0xEEEE, 2);
    volume[0x37] = 2;
    put(volume, 0x38, 1, 4);
    put(volume, 0x3C, 0x51, 4);
    return volume;
}

TEST_CASE("The length and the checksum of a volume are calculated, whatever its file system is")
{
    std::string volume = volumeOf(0x1000);
    std::string expected = volumeOf(0x51);
    put(expected, 0x32, 0x796D, 2);
    const std::vector<std::string> names = writeFields(volume, volumeFields(), factsOf(0x48, 0, 2));
    REQUIRE(names.size() == 2);
    CHECK(names[0] == "Volume length");
    CHECK(names[1] == "Volume header checksum");
    CHECK(volume == expected);
}

TEST_CASE("The first run of a block map takes a new size of the volume only if the other runs leave room for it")
{
    const struct {
        UINT32 blocks; // Of the other runs, and their length
        UINT32 length;
        bool isWritten;
        UINT8 firstBlocks; // What the first run has then
    } cases[] = {
        { 2, 0x10, true, 8 },
        { 2, 0x1000, false, 1 },
        // Four of these make 0 in 64 bits
        { 0x80000000, 0x80000000, false, 1 },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string volume = volumeOf(0x100).substr(0, 0x38);
        volume.resize(0x100, '\0');
        put(volume, 0x30, 0x38 + 6 * 8, 2);
        put(volume, 0x38, 1, 4);
        put(volume, 0x3C, 0x10, 4);
        for (size_t run = 1; run <= 4; run++) {
            put(volume, 0x38 + 8 * run, cases[i].blocks, 4);
            put(volume, 0x3C + 8 * run, cases[i].length, 4);
        }
        FieldFacts facts = factsOf(0x38 + 6 * 8, 0, 2);
        facts.hasOtherSize = true;
        const std::vector<std::string> names = writeFields(volume, volumeFields(), facts);
        const bool isNamed = std::find(names.begin(), names.end(), "Volume blocks") != names.end();
        CHECK(isNamed == cases[i].isWritten);
        CHECK(volume.substr(0x38, 4) == std::string(1, (char)cases[i].firstBlocks) + std::string(3, '\0'));
    }
}

TEST_CASE("The header checksum of a volume leaves out the marker that HP writes over its start")
{
    std::string volume = volumeOf(0x1000);
    std::string expected = volumeOf(0x51);
    // Of a volume that starts with zeros
    put(expected, 0x32, 0x3525, 2);
    const std::string marker("HP BB BFR OK\x55\xAA\x55\xAA", 16);
    volume.replace(0, marker.size(), marker);
    expected.replace(0, marker.size(), marker);
    (void)writeFields(volume, volumeFields(), factsOf(0x48, 0, 2));
    CHECK(volume == expected);
}

TEST_CASE("The used space and the CRC32 of a volume that has them come before its header checksum")
{
    // The CRC32 of the digits 1 to 9 is CBF43926h
    std::string volume = volumeOf(0x51);
    std::string expected = volume;
    put(expected, 8, 0xCBF43926, 4);
    put(expected, 12, 0x4D, 4);
    put(expected, 0x32, 0x2FBE, 2);
    FieldFacts facts = factsOf(0x48, FFS_VERSION_2, 2);
    facts.hasAppleCrc32 = true;
    facts.hasUsedSpace = true;
    facts.usedSpace = 0x4D;
    const std::vector<std::string> names = writeFields(volume, volumeFields(), facts);
    REQUIRE(names.size() == 4);
    CHECK(names[1] == "Volume used space");
    CHECK(names[2] == "Volume CRC32");
    CHECK(volume == expected);
}

TEST_CASE("The checksum in HP's block at the end of a volume comes last, as it covers the others")
{
    const std::string block = std::string("$SIG0F.0A68PVI") + std::string(18, '\0');
    const struct {
        size_t size;
        UINT32 stored;
        bool isCalculated;
    } cases[] = {
        { 0x80, 0, true },
        { 0x80, 0x12345678, true },
        { 0x80, HP_VERSION_CHECKSUM_NOT_SET, false },
        { 0x82, 0, false }, // Doesn't end on a word
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string volume = volumeOf(cases[i].size).substr(0, 0x48);
        put(volume, 0x3C, cases[i].size, 4);
        volume.resize(cases[i].size, 'x');
        volume.replace(volume.size() - block.size(), block.size(), block);
        put(volume, volume.size() - 4, cases[i].stored, 4);
        const std::vector<std::string> names =
            writeFields(volume, volumeFields(), factsOf(0x48, FFS_VERSION_2, 2));
        REQUIRE_FALSE(names.empty());
        CHECK((names.back() == "HP version block checksum") == cases[i].isCalculated);
        if (!cases[i].isCalculated)
            continue;
        UINT32 sum = 0;
        for (size_t offset = 0; offset < volume.size(); offset += 4) {
            for (size_t byte = 0; byte < 4; byte++)
                sum += (UINT32)(UINT8)volume[offset + byte] << (8 * byte);
        }
        CHECK(sum == 0);
    }
}

TEST_CASE("The checksum in HP's $HCS block makes the words of its volume add up to zero")
{
    const std::string block = std::string("$HCS") + std::string(12, '\0');
    const std::string hss = std::string("$HSS") + std::string(0x11C, '\x5A');
    const struct {
        std::string behind; // The block
        size_t size;
        UINT32 stored;
        bool isCalculated;
    } cases[] = {
        { "", 0x200, 0x12345678, true },
        { hss, 0x200, 0x12345678, true },
        { "", 0x200, HP_VOLUME_CHECKSUM_NOT_SET, false },
        { "", 0x202, 0x12345678, false }, // Doesn't end on a word
        { std::string(0x10, 'x'), 0x200, 0x12345678, false },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string volume = volumeOf(cases[i].size).substr(0, 0x48);
        put(volume, 0x3C, cases[i].size, 4);
        volume.resize(cases[i].size, 'x');
        const std::string end = block + cases[i].behind;
        const size_t offset = volume.size() - end.size();
        volume.replace(offset, end.size(), end);
        put(volume, offset + 4, cases[i].stored, 4);
        const std::vector<std::string> names =
            writeFields(volume, volumeFields(), factsOf(0x48, FFS_VERSION_2, 2));
        REQUIRE_FALSE(names.empty());
        CHECK((names.back() == "HP $HCS block checksum") == cases[i].isCalculated);
        if (!cases[i].isCalculated)
            continue;
        CHECK(volume.substr(offset, 4) == "$HCS");
        UINT32 sum = 0;
        for (size_t word = 0; word < volume.size(); word += 4) {
            for (size_t byte = 0; byte < 4; byte++)
                sum += (UINT32)(UINT8)volume[word + byte] << (8 * byte);
        }
        CHECK(sum == 0);
    }
}

TEST_CASE("A volume whose header can't be summed has no checksums to calculate")
{
    const UINT16 headerLengths[] = { 0x49, 0x36, 0x52 };
    for (size_t i = 0; i < sizeof(headerLengths) / sizeof(headerLengths[0]); i++) {
        std::string volume = volumeOf(0x51);
        put(volume, 0x30, headerLengths[i], 2);
        FieldFacts facts = factsOf(0x48, FFS_VERSION_2, 2);
        facts.hasAppleCrc32 = true;
        CAPTURE(i);
        CHECK(writeFields(volume, volumeFields(), facts).size() == 1);
    }
}

TEST_CASE("The sizes of the header and the tail are read from the bytes of a file")
{
    const struct {
        UINT8 attributes;
        UINT8 ffsVersion;
        UINT8 revision;
        UINT32 headerSize;
        UINT32 tailSize;
    } cases[] = {
        { 0, 2, 2, 24, 0 },
        { 0, 2, 1, 24, 0 },
        { 0, 3, 2, 24, 0 },
        { FFS_ATTRIB_CHECKSUM, 3, 2, 24, 0 },
        { FFS_ATTRIB_LARGE_FILE, 3, 2, 32, 0 },
        { FFS_ATTRIB_LARGE_FILE, 2, 2, 28, 0 },
        { FFS_ATTRIB_TAIL_PRESENT, 2, 1, 24, 2 },
        { FFS_ATTRIB_LARGE_FILE, 3, 1, 32, 2 },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        FieldFacts facts = factsOf(99, cases[i].ffsVersion, cases[i].revision);
        facts.tailSize = 99;
        readFileSizes(toBytes(fileOf(cases[i].attributes, "abcde")), facts);
        CHECK(facts.headerSize == cases[i].headerSize);
        CHECK(facts.tailSize == cases[i].tailSize);
    }
    FieldFacts facts = factsOf(99, 2, 1);
    readFileSizes(toBytes(std::string(23, '\xFF')), facts);
    CHECK(facts.headerSize == 24);
    CHECK(facts.tailSize == 0);
}

TEST_CASE("The size of the header is read from the bytes of a section")
{
    const std::string guid(16, 'G');
    const std::string small("\x40\0\0\x02", 4);
    const std::string large("\xFF\xFF\xFF\x02\x40\0\0\0", 8);
    const std::string dataOffset("\x1C\0\x02\0", 4);
    const struct {
        std::string section;
        UINT8 ffsVersion;
        UINT32 headerSize;
    } cases[] = {
        { std::string("\x40\0\0\x19", 4) + guid + dataOffset, 3, 4 },
        { std::string("\xFF\xFF\xFF\x19\x40\0\0\0", 8) + guid + dataOffset, 3, 8 },
        { std::string("\xFF\xFF\xFF\x19\x40\0\0\0", 8) + guid + dataOffset, 2, 4 },
        { small + guid + dataOffset, 2, 0x1C },
        { large + guid + dataOffset, 3, 0x1C },
        // No room for the fields of a GUIDed section, and none for a header
        { small + guid, 2, 4 },
        { "abc", 2, 4 },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        FieldFacts facts = factsOf(99, cases[i].ffsVersion, 2);
        readSectionSizes(toBytes(cases[i].section), facts);
        CHECK(facts.headerSize == cases[i].headerSize);
    }
}

TEST_CASE("The checksum of a FIT makes its bytes add up to 0, unless the FIT says it has none")
{
    const std::vector<std::pair<UINT64, UINT8>> entries(
        2, std::make_pair((UINT64)0xFFE80000, (UINT8)INTEL_FIT_TYPE_MICROCODE));
    std::string fit = fitTable(entries);
    const std::string unused = fit;
    CHECK(writeFields(fit, fitFields(), FieldFacts()).empty());
    CHECK(fit == unused);

    // Bit 7 of the type says that the checksum counts
    fit[offsetof(INTEL_FIT_ENTRY, Type)] = (char)INTEL_FIT_CHECKSUM_VALID_BIT;
    const std::string wrong = fit;
    CHECK(writeFields(fit, fitFields(), FieldFacts()) == std::vector<std::string>(1, "FIT checksum"));
    CHECK(sumOfBytes(fit, 0, fit.size()) % 0x100 == 0);
    CHECK(fit.substr(0, offsetof(INTEL_FIT_ENTRY, Checksum))
          == wrong.substr(0, offsetof(INTEL_FIT_ENTRY, Checksum)));
    CHECK(fit.substr(offsetof(INTEL_FIT_ENTRY, Checksum) + 1)
          == wrong.substr(offsetof(INTEL_FIT_ENTRY, Checksum) + 1));

    std::string header = fitTable(std::vector<std::pair<UINT64, UINT8>>());
    header[offsetof(INTEL_FIT_ENTRY, Type)] = (char)INTEL_FIT_CHECKSUM_VALID_BIT;
    CHECK(writeFields(header, fitFields(), FieldFacts()).size() == 1);
    CHECK(sumOfBytes(header, 0, header.size()) % 0x100 == 0);

    // A table that counts more entries than there are isn't whole
    std::string cut = wrong.substr(0, wrong.size() - 1);
    CHECK(writeFields(cut, fitFields(), FieldFacts()).empty());
    CHECK(cut == wrong.substr(0, wrong.size() - 1));
}

// What the calculator does to a table with a changed byte: it makes the bytes add up to 0 again, or doesn't take
// the table for one
static void checkTableChecksum(const std::string & table, const std::vector<FieldCalculator> & fields,
                               const size_t place, const bool isTable)
{
    std::string item = table;
    item.back() = (char)(item.back() + 1);
    const std::string wrong = item;
    const size_t count = isTable ? 1 : 0;
    CHECK(writeFields(item, fields, FieldFacts()) == std::vector<std::string>(count, "Checksum"));
    CHECK((sumOfBytes(item, 0, item.size()) % 0x100 == 0) == isTable);
    CHECK((item.substr(0, place) == wrong.substr(0, place)));
    CHECK((item.substr(place + 1) == wrong.substr(place + 1)));
}

TEST_CASE("The checksum of an ACPI table makes its bytes add up to 0")
{
    const std::string revision("\x01\0\0\0", 4);
    const std::string table = acpiTable("SSDT", 0x40, 2, "OEMID TABLE_ID", revision, "INTL", revision);
    const size_t place = offsetof(EFI_ACPI_DESCRIPTION_HEADER, Checksum);
    checkTableChecksum(table, acpiTableFields(), place, true);
    checkTableChecksum(acpiTable("SSDT", 0x24, 2, "OEMID TABLE_ID", revision, "INTL", revision), acpiTableFields(),
                       place, true);

    // The header of FACS has no checksum. A table fills its place, and has a signature in capital letters. A
    // store that states its length twice is something else
    std::string others[] = { table, table, table, table, table.substr(0, 0x23) };
    others[0].replace(0, 4, "FACS");
    others[1].replace(0, 4, "ssdt");
    put(others[2], offsetof(EFI_ACPI_DESCRIPTION_HEADER, Length), 0x3E, 4);
    put(others[3], offsetof(EFI_ACPI_DESCRIPTION_HEADER, Revision), 0x40, 4);
    put(others[4], offsetof(EFI_ACPI_DESCRIPTION_HEADER, Length), 0x23, 4);
    for (size_t i = 0; i < sizeof(others) / sizeof(others[0]); i++) {
        CAPTURE(i);
        checkTableChecksum(others[i], acpiTableFields(), place, false);
    }
}

TEST_CASE("The checksum of a video BIOS table makes the table add up to 0, or the block it lies in")
{
    const std::string table = videoBiosTable();
    const std::string block = videoBiosTableBlock();
    const size_t place = offsetof(VIDEO_BIOS_TABLE_HEADER, Checksum);
    const size_t placeInBlock = sizeof(VIDEO_BIOS_TABLE_BLOCK_HEADER) + place;
    checkTableChecksum(table, videoBiosTableFields(), place, true);
    checkTableChecksum(block, videoBiosTableFields(), placeInBlock, true);

    // Data can go on behind the table
    std::string longer = table + "more data";
    longer[0x80] = '\x12';
    CHECK(writeFields(longer, videoBiosTableFields(), FieldFacts()) == std::vector<std::string>(1, "Checksum"));
    CHECK(sumOfBytes(longer, 0, table.size()) % 0x100 == 0);

    // Another signature of the table or its data, a platform without a name, and sizes that don't fit
    const struct {
        size_t offset;
        UINT32 value;
        size_t size;
    } changes[] = {
        { 0, 0x54, 1 }, { 0x30, 0x62, 1 }, { 4, 0, 1 }, { 0x18, 0x131, 2 }, { 0x44, 0x101, 2 }, { 0x1C, 0x2F, 4 },
    };
    for (size_t i = 0; i < sizeof(changes) / sizeof(changes[0]); i++) {
        CAPTURE(i);
        std::string other = table;
        put(other, changes[i].offset, changes[i].value, changes[i].size);
        putChecksum8(other, place);
        checkTableChecksum(other, videoBiosTableFields(), place, false);
    }
    checkTableChecksum(block.substr(0, block.size() - 1), videoBiosTableFields(), placeInBlock, false);
}

TEST_CASE("The sizes of a CBFS file have their highest byte first, but not in the header of an old stage")
{
    static const UINT32 DATA_SIZE = 0x123;
    static const UINT32 TAIL_SIZE = 5;
    static const UINT32 UNPACKED_SIZE = 0x45678;
    const std::string data(DATA_SIZE, 'd');
    const std::string tail(TAIL_SIZE, '\xFF');
    const std::string packed = attribute(CBFS_ATTRIBUTE_COMPRESSION, number(CBFS_COMPRESSION_LZMA) + number(1));
    const std::string unpacked =
        attribute(CBFS_ATTRIBUTE_COMPRESSION, number(CBFS_COMPRESSION_LZMA) + number(UNPACKED_SIZE));
    const size_t sizeAt = offsetof(CBFS_FILE_HEADER, DataSize);

    std::string file = cbfsFile(CBFS_FILE_RAW, "name", data, packed) + tail;
    const std::string right = file;
    file.replace(sizeAt, sizeof(UINT32), number(1));
    FieldFacts facts = { };
    readCbfsFileSizes(toBytes(file), facts);
    CHECK(facts.headerSize == file.size() - TAIL_SIZE - DATA_SIZE);
    facts.tailSize = TAIL_SIZE;
    const std::vector<std::string> onlySize(1, "Data size");
    CHECK(writeFields(file, cbfsFileFields(), facts) == onlySize);
    CHECK(file == right);
    facts.hasOtherSize = true;
    facts.unpackedSize = UNPACKED_SIZE;
    const std::vector<std::string> both = { "Data size", "Uncompressed size" };
    CHECK(writeFields(file, cbfsFileFields(), facts) == both);
    CHECK(file == cbfsFile(CBFS_FILE_RAW, "name", data, unpacked) + tail);

    std::string stage = cbfsFile(CBFS_FILE_OLD_STAGE, "name", oldStage(CBFS_COMPRESSION_LZMA, data, 1)) + tail;
    const std::string rightStage = stage;
    readCbfsFileSizes(toBytes(stage), facts);
    CHECK(facts.headerSize == stage.size() - TAIL_SIZE - DATA_SIZE);
    const size_t stageAt = facts.headerSize - sizeof(CBFS_OLD_STAGE_HEADER);
    stage.replace(sizeAt, sizeof(UINT32), number(1));
    stage[stageAt + offsetof(CBFS_OLD_STAGE_HEADER, DataSize)] = 0;
    const std::vector<std::string> ofStage = { "Data size", "Packed size" };
    CHECK(writeFields(stage, cbfsFileFields(), facts) == ofStage);
    CHECK(stage == rightStage);
}

TEST_CASE("Bytes too short for a header have no fields to calculate")
{
    const std::string starts[] = { "", "\xFF\xFF\xFF", "\xFF\xFF\xFF\x02\xEE\xEE" };
    for (size_t i = 0; i < sizeof(starts) / sizeof(starts[0]); i++) {
        CAPTURE(i);
        std::string bytes = starts[i];
        FieldFacts facts = factsOf(32, FFS_VERSION_3, 1);
        facts.tailSize = 2;
        facts.hasAppleCrc32 = true;
        facts.hasUsedSpace = true;
        CHECK(writeFields(bytes, sectionFields(), facts).empty());
        CHECK(writeFields(bytes, fileFields(), facts).empty());
        CHECK(writeFields(bytes, volumeFields(), facts).empty());
        CHECK(writeFields(bytes, fitFields(), facts).empty());
        CHECK(writeFields(bytes, cbfsFileFields(), facts).empty());
        CHECK(writeFields(bytes, acpiTableFields(), facts).empty());
        CHECK(writeFields(bytes, videoBiosTableFields(), facts).empty());
        CHECK(bytes == starts[i]);
    }
}

}
