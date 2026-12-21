/* intel_bios_info_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the parser of Intel's BIOS info tables.
 */

#include <string>
#include <utility>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffsparser.h"
#include "../../parserinvariants.h"
#include "../../resolver.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "../../utility.h"
#include "../uefi/uefi_file.h"
#include "../uefi/uefi_pe.h"
#include "../uefi/uefi_section.h"
#include "intel_bios_info.h"
#include "intel_fit.h"

namespace {

TEST_SUITE_BEGIN("intel_bios_info");

static std::string biosInfoEntry(const UINT8 type, const UINT8 attributes, const UINT32 size, const UINT64 address)
{
    std::string entry(0x10, '\0');
    put(entry, 0, type, 1);
    put(entry, 1, attributes, 1);
    put(entry, 2, 0x100, 2);
    put(entry, 4, size, 4);
    put(entry, 8, address, 8);
    return entry;
}

static std::string biosInfoTable(const std::vector<std::string> & entries)
{
    std::string table = "$BIOSIF$" + std::string(8, '\0');
    put(table, 8, entries.size(), 4);
    for (size_t i = 0; i < entries.size(); i++)
        table += entries[i];
    return table;
}

// A TE image with the data behind its header
static std::string teImageWith(const std::string & data)
{
    std::string image = "VZ" + std::string(0x26, '\0');
    put(image, 2, 0x8664, 2);
    return image + data;
}

// A top volume whose first file is a PEI module with one section
static UByteArray imageWithSection(const std::string & section, const std::vector<std::string> & moreFiles = { })
{
    std::vector<std::string> files(1, ffsFile(0x51, EFI_FV_FILETYPE_PEIM, section));
    files.insert(files.end(), moreFiles.begin(), moreFiles.end());
    return toBytes(topVolume(files));
}

TEST_CASE("A BIOS info table in an executable is an item between paddings, with an item for each entry")
{
    const UINT32 volumeAddress = topAddress(0x10000, 0);
    std::vector<std::string> entries;
    entries.push_back(biosInfoEntry(INTEL_FIT_TYPE_MICROCODE, 0x10, 0x20000, 0xFF000000));
    entries.push_back(biosInfoEntry(INTEL_FIT_TYPE_BIOS_STARTUP_MODULE, 0x00, 0x10000, volumeAddress));
    entries.push_back(biosInfoEntry(INTEL_FIT_TYPE_BIOS_STARTUP_MODULE, 0x10, 0x30000, 0xFF100000));
    entries.push_back(biosInfoEntry(INTEL_FIT_TYPE_BIOS_STARTUP_MODULE, 0x01, 0x40000, 0));
    entries.push_back(biosInfoEntry(INTEL_FIT_TYPE_STARTUP_AC_MODULE, 0x20, 0x8000, 0xFF200000));
    entries.push_back(biosInfoEntry(INTEL_FIT_TYPE_BOOT_GUARD_KEY_MANIFEST, 0, 0x400, 0xFF300000));
    entries.push_back(biosInfoEntry(INTEL_FIT_TYPE_TXT_POLICY, 0x40, 0, 0xFF400000));
    entries.push_back(std::string(0x10, '\0'));
    entries.push_back(biosInfoEntry(0x30, 0, 0x10, 0xFF500000));
    const std::string table = biosInfoTable(entries);
    const UByteArray image = imageWithSection(
        ffsSection(EFI_SECTION_TE, teImageWith(std::string(0x20, '\x5A') + table + std::string(0x30, '\x3C'))));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(image).empty());

    const UModelIndex section = firstItem(model, Types::Section);
    REQUIRE(model.rowCount(section) == 3);
    CHECK(model.type(model.index(0, 0, section)) == Types::Padding);
    CHECK(model.type(model.index(2, 0, section)) == Types::Padding);
    const UModelIndex tableItem = model.index(1, 0, section);
    CHECK(model.type(tableItem) == Types::BiosInfoTable);
    CHECK(model.name(tableItem) == UString("BIOSIF table"));
    CHECK(model.text(tableItem).isEmpty());
    CHECK(model.header(tableItem).size() == 0x10);
    CHECK(str(model.info(tableItem)).find("\nEntries: 9") != std::string::npos);

    const struct {
        const char* name;
        const char* subtype;
        const char* info;
        size_t references; // An entry without an address has none
    } expected[] = {
        { "Microcode", "Microcode",
          "\nType: 01h (Microcode)\nAttributes: 10h (whole region)\nVersion: 0100h\nSize: 20000h (131072)\n"
          "Address: 00000000FF000000h",
          1 },
        { "BIOS Startup Module", "IBB", "\nType: 07h (BIOS Startup Module)\nAttributes: 00h (none)\n", 1 },
        { "BIOS Startup Module", "Post-IBB", "\nAttributes: 10h (post-IBB)\n", 1 },
        { "BIOS Startup Module", "Not in FIT", "\nAttributes: 01h (not in FIT)\n", 0 },
        { "Startup ACM", "ACM", "\nAttributes: 20h (non-IBB)\n", 1 },
        { "BootGuard Key Manifest", "Boot Guard manifest", "\nAttributes: 00h (none)\n", 1 },
        { "TXT Policy", "Policy", "\nAttributes: 40h (unknown 40h)\n", 1 },
        { "Empty", "Unused", "\nType: 00h (unused)\n", 0 },
        { "Platform Manufacturer 30h", "Unknown", "\nType: 30h (Platform Manufacturer 30h)\n", 1 },
    };
    const int count = (int)(sizeof(expected) / sizeof(expected[0]));
    REQUIRE(model.rowCount(tableItem) == count);
    for (int i = 0; i < count; i++) {
        CAPTURE(i);
        const UModelIndex entry = model.index(i, 0, tableItem);
        CHECK(model.type(entry) == Types::BiosInfoEntry);
        CHECK(str(model.name(entry)) == expected[i].name);
        CHECK(str(itemSubtypeToUString(model.type(entry), model.subtype(entry))) == expected[i].subtype);
        CHECK(str(model.info(entry)).find(expected[i].info) != std::string::npos);
        CHECK(referencesOf(model, entry).size() == expected[i].references);
    }

    const UModelIndex ibb = model.index(1, 0, tableItem);
    const REFERENCE_RECORD reference = referencesOf(model, ibb).at(0);
    CHECK(reference.field == 8);
    CHECK(reference.width == 8);
    ReferenceTarget target;
    REQUIRE(resolveReference(&model, ibb, reference, target));
    CHECK(target.item == firstItem(model, Types::Volume));
    CHECK(target.offset == 0);
}

TEST_CASE("The brute-force search doesn't find the executable a BIOS info table is in once more")
{
    // Headers of a whole image of one section, which the split leaves at the start of the first padding
    const std::string entry = biosInfoEntry(INTEL_FIT_TYPE_BIOS_STARTUP_MODULE, 0, 0x10000, 0xFFFF0000);
    const std::string table = biosInfoTable(std::vector<std::string>(2, entry));
    std::string image = teImageWith(std::string(sizeof(EFI_IMAGE_SECTION_HEADER), '\0') + table);
    put(image, offsetof(EFI_IMAGE_TE_HEADER, NumberOfSections), 1, 1);
    put(image, offsetof(EFI_IMAGE_TE_HEADER, Subsystem), EFI_IMAGE_SUBSYSTEM_EFI_BOOT_SERVICE_DRIVER, 1);
    put(image, offsetof(EFI_IMAGE_TE_HEADER, StrippedSize), sizeof(EFI_IMAGE_TE_HEADER), 2);
    const size_t sectionHeader = sizeof(EFI_IMAGE_TE_HEADER);
    put(image, sectionHeader + offsetof(EFI_IMAGE_SECTION_HEADER, SizeOfRawData), table.size(), 4);
    put(image, sectionHeader + offsetof(EFI_IMAGE_SECTION_HEADER, PointerToRawData), image.size() - table.size(),
        4);

    const struct {
        std::string data; // In front of the table
        bool found;
    } cases[] = {
        { "", false },
        // Another image in the same padding is still a find
        { image.substr(0, image.size() - table.size()), true },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string outer = image;
        outer.insert(outer.size() - table.size(), cases[i].data);
        const UByteArray flash = imageWithSection(ffsSection(EFI_SECTION_TE, outer));
        TreeModel model;
        FfsParser parser(&model);
        parser.setBruteForce(true);
        REQUIRE(parser.parse(flash) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(flash).empty());
        const UModelIndex section = firstItem(model, Types::Section);
        REQUIRE(model.rowCount(section) == 2);
        const UModelIndex found = firstItem(model, Types::ExecutableImage, section);
        CHECK(found.isValid() == cases[i].found);
        if (found.isValid())
            CHECK(model.offset(found) != 0);
    }
}

TEST_CASE("Data that only looks like a BIOS info table leaves the executable whole")
{
    const std::string entry = biosInfoEntry(INTEL_FIT_TYPE_BIOS_STARTUP_MODULE, 0, 0x10000, 0xFFFF0000);
    const std::string good = biosInfoTable(std::vector<std::string>(2, entry));
    std::string reserved = good;
    std::string none = good;
    std::string tooMany = good;
    put(reserved, 0x0C, 1, 4);
    put(none, 0x08, 0, 4);
    put(tooMany, 0x08, BIOS_INFO_MAX_ENTRIES + 1, 4);
    const struct {
        std::string data;
        int children;
    } cases[] = {
        { good, 2 },
        { good.substr(0, good.size() - 1), 0 }, // the last entry is cut
        { good.substr(0, 0x0F), 0 },
        { reserved, 0 },
        { none, 0 },
        { tooMany + std::string(0x1000, '\0'), 0 },
        // Code that looks for the tag has it in its data too
        { "$BIOSIF$" + std::string(0x40, '\x5A') + good, 2 },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const UByteArray image = imageWithSection(ffsSection(EFI_SECTION_TE, teImageWith(cases[i].data)));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(model.rowCount(firstItem(model, Types::Section)) == cases[i].children);
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("A FIT in the same executable as a BIOS info table is an item next to it")
{
    // The TE image starts at 48h + 18h + 4, its data 28h behind that
    const UINT32 fitAddress = topAddress(0x10000, 0x48 + 0x18 + 4 + 0x28 + 0x10);
    const std::vector<std::pair<UINT64, UINT8>> entries(
        1, std::make_pair((UINT64)topAddress(0x10000, 0), (UINT8)INTEL_FIT_TYPE_BIOS_STARTUP_MODULE));
    const std::string table = biosInfoTable(std::vector<std::string>(
        1, biosInfoEntry(INTEL_FIT_TYPE_BIOS_STARTUP_MODULE, 0, 0x10000, topAddress(0x10000, 0))));
    const std::string data = std::string(0x10, '\x5A') + fitTable(entries) + std::string(0x20, '\x3C') + table;
    const std::vector<std::string> files(
        1, ffsFile(0x51, EFI_FV_FILETYPE_PEIM, ffsSection(EFI_SECTION_TE, teImageWith(data))));
    const UByteArray image = toBytes(topVolume(files, fitAddress));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(image).empty());

    const UModelIndex section = firstItem(model, Types::Section);
    const UINT8 types[] = { Types::Padding, Types::IntelFit, Types::Padding, Types::BiosInfoTable };
    REQUIRE(model.rowCount(section) == 4);
    for (int i = 0; i < 4; i++) {
        CAPTURE(i);
        CHECK(model.type(model.index(i, 0, section)) == types[i]);
    }
    // It is the one the processor reads
    CHECK(str(model.info(model.index(1, 0, section))).find("FIT address: ") != std::string::npos);
}

TEST_CASE("With the NVRAM, ME and FIT parsers off, an executable with a BIOS info table stays whole")
{
    const std::string table = biosInfoTable(std::vector<std::string>(
        1, biosInfoEntry(INTEL_FIT_TYPE_BIOS_STARTUP_MODULE, 0, 0x10000, topAddress(0x10000, 0))));
    const UByteArray image = imageWithSection(ffsSection(EFI_SECTION_TE, teImageWith(table)));
    TreeModel model;
    FfsParser parser(&model);
    parser.setNonPiParsing(false);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(model.rowCount(firstItem(model, Types::Section)) == 0);
}

TEST_SUITE_END();

}
