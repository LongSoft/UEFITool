/* tablebuild_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Tests of builds with new data for ACPI and Video BIOS tables, whose checksums follow it.
 */

#include <cstddef>
#include <string>
#include <vector>

#include "../../common/ffsbuilder.h"
#include "../../common/formats/intel/intel_vbt.h"
#include "../../common/formats/uefi/uefi_acpi.h"
#include "../../common/formats/uefi/uefi_file.h"
#include "../../common/formats/uefi/uefi_section.h"
#include "../../common/types.h"
#include "hashed_images.h"
#include "image_helpers.h"
#include "parsed_image.h"
#include "unit_tests.h"

namespace {

TEST_SUITE_BEGIN("table build");

static std::string ssdt(const size_t size, const char last)
{
    const std::string revision("\x01\0\0\0", 4);
    std::string table = acpiTable("SSDT", size, 2, "OEMID TABLE_ID", revision, "INTL", revision);
    table.back() = last;
    putChecksum8(table, offsetof(EFI_ACPI_DESCRIPTION_HEADER, Checksum));
    return table;
}

// An SSDT that adds up to 0 with a checksum of 0, which others have when nobody calculated theirs
static std::string ssdtWithZero()
{
    std::string table = ssdt(0x40, '\0');
    table.back() = table[offsetof(EFI_ACPI_DESCRIPTION_HEADER, Checksum)];
    table[offsetof(EFI_ACPI_DESCRIPTION_HEADER, Checksum)] = '\0';
    return table;
}

static std::string withByte(const std::string & bytes, const size_t offset, const char value)
{
    std::string changed = bytes;
    changed[offset] = value;
    return changed;
}

// A file with a section of the data, and a checksum over it
static std::string fileWithData(const std::string & data)
{
    const std::string section = ffsSection(EFI_SECTION_RAW, data);
    UINT8 sum = 0;
    for (size_t i = 0; i < section.size(); i++)
        sum = (UINT8)(sum + (UINT8)section[i]);
    std::string file = ffsFile('A', EFI_FV_FILETYPE_FREEFORM, section, FFS_ATTRIB_CHECKSUM);
    file[offsetof(EFI_FFS_FILE_HEADER, IntegrityCheck.Checksum.File)] = (char)(0x100 - sum);
    return file;
}

static std::string imageWithData(const std::string & data)
{
    return ffsVolume({ fileWithData(data), fileWith('B', 0x40) }, 0x4000);
}

static size_t correctedTables(const Parsed & before, const std::vector<BuildLogEntry> & log)
{
    size_t count = 0;
    const std::vector<BuildLogEntry> entries = entriesOf(log, BuildResults::Changed);
    for (size_t i = 0; i < entries.size(); i++) {
        const UINT8 type = before.model.type(entries[i].index);
        if (type == Types::AcpiTable || type == Types::VideoBiosTable)
            count++;
    }
    return count;
}

TEST_CASE("The checksum of a table follows new data for the section with it")
{
    const size_t acpiPlace = offsetof(EFI_ACPI_DESCRIPTION_HEADER, Checksum);
    const std::string table = ssdt(0x40, 'a');
    const std::string start(0x13, '\x22');
    const std::string video = start + videoBiosTable() + "data";
    const std::string block = start + videoBiosTableBlock() + "data";
    const size_t videoPlace = start.size() + offsetof(VIDEO_BIOS_TABLE_HEADER, Checksum);
    const size_t blockPlace = videoPlace + sizeof(VIDEO_BIOS_TABLE_BLOCK_HEADER);
    std::string otherVideo = videoBiosTable();
    otherVideo[0xF0] = '\x12';
    putChecksum8(otherVideo, offsetof(VIDEO_BIOS_TABLE_HEADER, Checksum));
    std::string otherBlock = videoBiosTableBlock();
    otherBlock[0xF80] = '\x12';
    putChecksum8(otherBlock, blockPlace - start.size());
    std::string otherZero = ssdtWithZero();
    otherZero[0x30] = 'b';
    putChecksum8(otherZero, acpiPlace);
    std::string facs("FACS");
    facs.resize(0x40, '\0');
    put(facs, offsetof(EFI_ACPI_DESCRIPTION_HEADER, Length), facs.size(), 4);
    const std::string wrong = withByte(table, 0x30, 'w');
    const std::string noTable(0x40, 'D');
    const struct {
        std::string old;
        std::string data;
        std::string wanted;
        size_t corrected;
    } cases[] = {
        { table, withByte(table, 0x3F, 'b'), ssdt(0x40, 'b'), 1 },
        { table, withByte(ssdt(0x51, 'b'), acpiPlace, 1), ssdt(0x51, 'b'), 1 },
        { table, ssdt(0x51, 'b'), ssdt(0x51, 'b'), 0 }, // Right already
        { ssdtWithZero(), withByte(ssdtWithZero(), 0x30, 'b'), otherZero, 1 },
        { table, withByte(ssdt(0x40, 'b'), acpiPlace, 0), withByte(ssdt(0x40, 'b'), acpiPlace, 0), 0 },
        { wrong, withByte(wrong, 0x3F, 'b'), withByte(wrong, 0x3F, 'b'), 0 },
        { table, noTable, noTable, 0 },
        { facs, withByte(facs, 0x3F, 'b'), withByte(facs, 0x3F, 'b'), 0 },
        { video, withByte(video, start.size() + 0xF0, '\x12'), start + otherVideo + "data", 1 },
        { block, withByte(block, start.size() + 0xF80, '\x12'), start + otherBlock + "data", 1 },
        { withByte(video, videoPlace, 1), withByte(video, videoPlace, 2), withByte(video, videoPlace, 2), 0 },
        // The table is at another place, which the change doesn't say to be the same one
        { video, "+" + withByte(video, videoPlace, 1), "+" + withByte(video, videoPlace, 1), 0 },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const Parsed before(imageWithData(cases[i].old));
        std::string image;
        std::vector<BuildLogEntry> log;
        REQUIRE(built(before, replacing(before.raw('A'), cases[i].data, true), image, &log).error
                == ReplaceErrors::None);
        CHECK((image == imageWithData(cases[i].wanted)));
        CHECK(correctedTables(before, log) == cases[i].corrected);
    }
}

TEST_CASE("The checksum of a table follows new data for a raw file with it, and for the table alone")
{
    const std::string changed = withByte(ssdt(0x40, 'a'), 0x3F, 'b');
    const std::string images[] = {
        ffsVolume({ ffsFile('A', EFI_FV_FILETYPE_RAW, ssdt(0x40, 'a')), fileWith('B', 0x40) }),
        ffsVolume({ ffsFile('A', EFI_FV_FILETYPE_RAW, ssdt(0x40, 'b')), fileWith('B', 0x40) })
    };
    const Parsed before(images[0]);
    const size_t headerSize = sizeof(EFI_ACPI_DESCRIPTION_HEADER);
    const ItemChanges changes[] = { replacing(before.file('A'), changed, true),
                                    replacing(before.raw('A'), changed.substr(headerSize), true) };
    for (size_t i = 0; i < 2; i++) {
        CAPTURE(i);
        std::string image;
        REQUIRE(built(before, changes[i], image).error == ReplaceErrors::None);
        CHECK((image == images[1]));
    }
}

TEST_CASE("The length of an ACPI table follows a body of another size")
{
    const size_t headerSize = sizeof(EFI_ACPI_DESCRIPTION_HEADER);
    const size_t lengthPlace = offsetof(EFI_ACPI_DESCRIPTION_HEADER, Length);
    const Parsed before(imageWithData(ssdt(0x40, 'a')));
    const UModelIndex table = before.model.index(0, 0, before.raw('A'));
    REQUIRE(before.model.type(table) == Types::AcpiTable);
    const size_t sizes[] = { 0x30, 0x51 };
    for (size_t i = 0; i < 2; i++) {
        CAPTURE(i);
        std::string image;
        std::vector<BuildLogEntry> log;
        const ItemChanges changes = replacing(table, ssdt(sizes[i], 'b').substr(headerSize), true);
        REQUIRE(built(before, changes, image, &log).error == ReplaceErrors::None);
        CHECK((image == imageWithData(ssdt(sizes[i], 'b'))));
        const std::vector<BuildLogEntry> replaced = entriesOf(log, BuildResults::Replaced);
        REQUIRE(replaced.size() == 1);
        CHECK(str(replaced[0].text) == "Body replaced, and the length in the header follows it");
    }

    // A table that comes as a whole states its own length, and one that was wrong isn't touched
    std::string wrong = ssdt(0x51, 'b');
    put(wrong, lengthPlace, 0x40, 4);
    std::string image;
    REQUIRE(built(before, replacing(table, wrong, false), image).error == ReplaceErrors::None);
    CHECK((image == imageWithData(wrong)));
}

TEST_CASE("The body of a FACS is all of the table, so a new one is taken as it is")
{
    const auto facs = [](const size_t size, const char fill) {
        std::string table = "FACS" + std::string(size - 4, fill);
        put(table, offsetof(EFI_ACPI_DESCRIPTION_HEADER, Length), size, 4);
        return table;
    };
    const Parsed before(imageWithData(facs(0x40, 'a')));
    const UModelIndex table = before.model.index(0, 0, before.raw('A'));
    REQUIRE(before.model.type(table) == Types::AcpiTable);
    REQUIRE(before.model.headerSize(table) == 0);
    const size_t sizes[] = { 0x40, 0x50 };
    for (size_t i = 0; i < 2; i++) {
        CAPTURE(i);
        const std::string newTable = facs(sizes[i], 'b');
        std::string image;
        REQUIRE(built(before, replacing(table, newTable, true), image).error == ReplaceErrors::None);
        CHECK((image == imageWithData(newTable)));
    }
}

TEST_CASE("A table in a section, file or table that is replaced as a whole keeps the checksum it has")
{
    const std::string changed = withByte(ssdt(0x40, 'a'), 0x3F, 'b');
    const Parsed before(imageWithData(ssdt(0x40, 'a')));
    const ItemChanges changes[] = { replacing(before.raw('A'), ffsSection(EFI_SECTION_RAW, changed), false),
                                    replacing(before.file('A'), fileWithData(changed), false),
                                    replacing(before.model.index(0, 0, before.raw('A')), changed, false) };
    for (size_t i = 0; i < 3; i++) {
        CAPTURE(i);
        std::string image;
        REQUIRE(built(before, changes[i], image).error == ReplaceErrors::None);
        CHECK((image == imageWithData(changed)));
    }
}

TEST_SUITE_END();

}
