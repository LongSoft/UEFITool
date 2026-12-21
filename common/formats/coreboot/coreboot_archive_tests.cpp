/* coreboot_archive_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Tests of coreboot archives.
 */

#include <cstddef>
#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffsparser.h"
#include "../../parserinvariants.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "../../utility.h"
#include "../uefi/uefi_file.h"
#include "../uefi/uefi_section.h"
#include "coreboot_archive.h"

namespace {

TEST_SUITE_BEGIN("coreboot_archive");

static const size_t filesOffset = sizeof(COREBOOT_ARCHIVE_HEADER) + 3 * sizeof(COREBOOT_ARCHIVE_ENTRY);

// An archive of three files, the second one empty and the last one with data the parser knows
static std::string archive()
{
    const std::string files[] = { "text", std::string(), microcodeUpdate(0x3D0, 0x400) };
    const char* names[] = { "readme", "empty", "update.bin" };
    std::string entries;
    std::string data;
    for (size_t i = 0; i < 3; i++) {
        std::string entry(sizeof(COREBOOT_ARCHIVE_ENTRY), '\0');
        entry.replace(0, std::string(names[i]).size(), names[i]);
        put(entry, offsetof(COREBOOT_ARCHIVE_ENTRY, Offset), filesOffset + data.size(), 4);
        put(entry, offsetof(COREBOOT_ARCHIVE_ENTRY, Size), files[i].size(), 4);
        entries += entry;
        data += files[i];
    }
    std::string header(sizeof(COREBOOT_ARCHIVE_HEADER), '\0');
    header.replace(0, 4, "CBAR");
    put(header, offsetof(COREBOOT_ARCHIVE_HEADER, Size), filesOffset + data.size(), 4);
    put(header, offsetof(COREBOOT_ARCHIVE_HEADER, FileCount), 3, 4);
    return header + entries + data;
}

TEST_CASE("The files of a coreboot archive are items with their names")
{
    const std::string data = archive();
    const UByteArray image = imageWithControllerFirmware("data" + data + "data");
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(image).empty());
    REQUIRE(countItems(model, Types::CorebootArchive) == 1);
    const UModelIndex index = firstItem(model, Types::CorebootArchive);
    CHECK(model.name(index) == UString("Coreboot archive"));
    CHECK(itemTypeToUString(Types::CorebootArchive) == UString("Coreboot archive"));
    CHECK(model.fullSize(index) == data.size());
    CHECK(model.headerSize(index) == filesOffset);
    CHECK(str(model.info(index)).find("Version: 0h\nFile count: 3") != std::string::npos);

    // A file without data has no item
    REQUIRE(model.rowCount(index) == 2);
    const UModelIndex file = model.index(1, 0, index);
    CHECK(model.name(file) == UString("Archive file"));
    CHECK(model.text(file) == UString("update.bin"));
    CHECK(itemTypeToUString(Types::CorebootArchiveFile) == UString("Coreboot archive file"));
    CHECK(str(model.info(file)).find("File name: update.bin") != std::string::npos);
    CHECK(str(uniqueItemName(file)) == "Coreboot_archive_file_Archive_file_update.bin");
    REQUIRE(model.rowCount(file) == 1);
    CHECK(model.type(model.index(0, 0, file)) == Types::IntelMicrocode);
}

TEST_CASE("Data with the signature of a coreboot archive and fields that make no sense is none")
{
    const size_t secondEntry = sizeof(COREBOOT_ARCHIVE_HEADER) + sizeof(COREBOOT_ARCHIVE_ENTRY);
    const struct {
        size_t offset;
        std::string bytes;
    } cases[] = {
        { offsetof(COREBOOT_ARCHIVE_HEADER, Version), "\x01" },
        { offsetof(COREBOOT_ARCHIVE_HEADER, Size), "\x01" },      // Less than the files have
        { offsetof(COREBOOT_ARCHIVE_HEADER, Size) + 2, "\x01" },  // More than there is
        { offsetof(COREBOOT_ARCHIVE_HEADER, FileCount), "\x02" }, // The files aren't behind two entries
        { offsetof(COREBOOT_ARCHIVE_HEADER, FileCount) + 3, "\xFF" },
        { secondEntry + offsetof(COREBOOT_ARCHIVE_ENTRY, Name), std::string(1, '\0') },
        { secondEntry + offsetof(COREBOOT_ARCHIVE_ENTRY, Name), "\x07" },
        { secondEntry + offsetof(COREBOOT_ARCHIVE_ENTRY, Name), "\x7F" },
        { secondEntry + offsetof(COREBOOT_ARCHIVE_ENTRY, Name), std::string(32, 'A') }, // No zero behind it
        { secondEntry + offsetof(COREBOOT_ARCHIVE_ENTRY, Offset), "\x01" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string data = archive();
        data.replace(cases[i].offset, cases[i].bytes.size(), cases[i].bytes);
        const UByteArray image = imageWithControllerFirmware("data" + data + "data");
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        CHECK(countItems(model, Types::CorebootArchive) == 0);
    }

    // A last file that is larger than the data, with the size of the archive to match
    std::string large = archive();
    const size_t lastSize = secondEntry + sizeof(COREBOOT_ARCHIVE_ENTRY) + offsetof(COREBOOT_ARCHIVE_ENTRY, Size);
    put(large, lastSize, 0x100000, 4);
    put(large, offsetof(COREBOOT_ARCHIVE_HEADER, Size), filesOffset + 4 + 0x100000, 4);
    TreeModel largeModel;
    FfsParser largeParser(&largeModel);
    REQUIRE(largeParser.parse(imageWithControllerFirmware(large)) == U_SUCCESS);
    CHECK(countItems(largeModel, Types::CorebootArchive) == 0);
    CHECK_FALSE(hasMessage(largeParser, "overlaps the end of data"));

    // No files at all
    const std::string empty = std::string("CBAR\0\0\0\0\x10\0\0\0\0\0\0\0", 16);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(imageWithControllerFirmware(empty)) == U_SUCCESS);
    CHECK(countItems(model, Types::CorebootArchive) == 0);
}

TEST_CASE("A coreboot archive stays with its file outside a volume, which the brute-force search finds")
{
    const std::string file = ffsFile(0x41, EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, archive()));
    // The data of a padding file is a raw area, in which the normal parse finds no files
    const std::string data = std::string(8, '\x3C') + file + std::string(8, '\x3C');
    const UByteArray image = toBytes(topVolume({ ffsFile(0xFF, EFI_FV_FILETYPE_PAD, data) }));
    TreeModel normalModel;
    TreeModel model;
    FfsParser normal(&normalModel);
    FfsParser parser(&model);
    REQUIRE(normal.parse(image) == U_SUCCESS);
    parser.setBruteForce(true);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    REQUIRE(countItems(normalModel, Types::CorebootArchive) == 1);
    // The item of the normal parse is marked for removal, and the one in the file follows it
    CHECK(countItems(model, Types::CorebootArchive) == 2);
    CHECK(countItems(model, Types::File) == countItems(normalModel, Types::File) + 1);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_SUITE_END();

}
