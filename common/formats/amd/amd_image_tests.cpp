/* amd_image_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of AMD flash images.
 */

#include <cstddef>
#include <cstdlib>
#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffsparser.h"
#include "../../formats/amd/amd_efs.h"
#include "../../formats/amd/amd_psp_directory.h"
#include "../../messages.h"
#include "../../parserinvariants.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "amd_image.h"
#include "../uefi/uefi_file.h"
#include "../uefi/uefi_section.h"

namespace {

TEST_SUITE_BEGIN("amd_image");

TEST_CASE("An AMD image is mapped by its highest volume top file, whatever the order they are parsed in")
{
    // A BIOS directory names the last 8000h bytes of the image as the BIOS binary, which is parsed before the
    // volume at 28000h, a copy for recovery. Both end in a volume top file, and only the binary ends at 4 GB
    std::string bytes(0x40000, '\xFF');
    const std::string volume = topVolume(std::vector<std::string>(), 0, 0x8000);
    bytes.replace(0x28000, volume.size(), volume);
    bytes.replace(0x38000, volume.size(), volume);
    bytes.replace(0x3FFF0, 3, "\x90\x90\xE9");
    std::string entry(24, '\0');
    entry[0] = (char)AMD_BIOS_BIN;
    put(entry, 2, 0x0001, 2); // reset image
    put(entry, 4, 0x8000, 4);
    put(entry, 8, 0xFFFC0000 + 0x38000, 8);
    put(entry, 16, 0x9D00000, 8);
    placeAmdDirectories(bytes, std::vector<std::string>(1, entry));
    const UByteArray image = toBytes(bytes);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    REQUIRE(countItems(model, Types::PspFile) == 1);
    REQUIRE(countItems(model, Types::Volume) == 2);
    const std::vector<ADDRESS_MAPPING_RECORD> mappings = mappingsOf(model, model.index(0, 0));
    REQUIRE(mappings.size() == 1);
    CHECK(mappings[0].addressDiff == 0x100000000ULL - 0x40000);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("A BIOS binary the PSP copies to RAM doesn't map its AMD image")
{
    // The binary in the middle of the image holds the only volume top file, and the image ends at 4 GB
    std::string bytes(0x40000, '\xFF');
    const std::string volume = topVolume(std::vector<std::string>(), 0, 0x8000);
    bytes.replace(0x28000, volume.size(), volume);
    bytes.replace(0x2FFF0, 3, "\x90\x90\xE9");
    std::string entry(24, '\0');
    entry[0] = (char)AMD_BIOS_BIN;
    put(entry, 2, 0x0001, 2); // reset image
    put(entry, 4, 0x8000, 4);
    put(entry, 8, 0xFFFC0000 + 0x28000, 8);
    put(entry, 16, 0x9D00000, 8);
    placeAmdDirectories(bytes, std::vector<std::string>(1, entry));
    const UByteArray image = toBytes(bytes);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    REQUIRE(countItems(model, Types::PspFile) == 1);
    REQUIRE(countItems(model, Types::Volume) == 1);
    const std::vector<ADDRESS_MAPPING_RECORD> mappings = mappingsOf(model, model.index(0, 0));
    REQUIRE(mappings.size() == 1);
    CHECK(mappings[0].addressDiff == 0x100000000ULL - 0x40000);
    CHECK(parser.getAddressDiff() == 0x100000000ULL - 0x40000);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("A BIOS binary can lie in front of the bank, with an address that counts from the start of the flash")
{
    const UINT32 bankStart = 0x1000000;
    const UINT32 biosStart = 0x8000;
    const UINT32 biosSize = 0x8000;
    const UINT64 fromStart = 1ULL << 62;          // The address mode of the entry
    const UINT32 usesModesOfEntries = 0x82100001; // In a directory of version 1
    std::string entry(24, '\0');
    entry[0] = (char)AMD_BIOS_BIN;
    put(entry, 2, 0x0001, 2); // reset image
    put(entry, 4, biosSize, 4);
    put(entry, 8, fromStart | biosStart, 8);
    put(entry, 16, 0x9D00000, 8);
    std::string bank(0x40000, '\xFF');
    placeAmdDirectories(bank, std::vector<std::string>(1, entry), usesModesOfEntries);
    std::string volume = topVolume(std::vector<std::string>(), 0, biosSize);
    volume.replace(volume.size() - 0x10, 3, "\x90\x90\xE9");
    const struct {
        bool hasBios;
        UINT32 inFront; // Other data in front of the flash, as in a program that updates it
        const char* place;
    } cases[] = {
        { true, 0, "8000h, base: 8000h, in front of the bank" },
        { true, 0x330, "8000h, base: 8330h, in front of the bank" },
        { false, 0, "8000h, base: 1008000h" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string front(bankStart, '\xFF');
        if (cases[i].hasBios)
            front.replace(biosStart, volume.size(), volume);
        const UByteArray image = toBytes(std::string(cases[i].inFront, 'p') + front + bank);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        const UModelIndex index = firstItem(model, Types::DirectoryTableEntry);
        REQUIRE(index.isValid());
        CHECK(hasMessage(parser, "No BIOS binary at offset 8000h") == !cases[i].hasBios);
        CHECK(str(model.info(index)).find(cases[i].place) != std::string::npos);
    }
}

TEST_CASE("Bytes behind the flash of an AMD image don't move its end from 4 GB")
{
    // A 16 MB flash with 410h more bytes after it, with and without a volume top file at the end of the flash
    for (size_t i = 0; i < 2; i++) {
        CAPTURE(i);
        std::string bytes(0x1000000, '\xFF');
        std::string volume;
        if (i == 0)
            volume = topVolume(std::vector<std::string>(), 0, 0x8000);
        else
            volume = ffsVolume(std::vector<std::string>(
                1, ffsFile(0x53, EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, "data"))));
        bytes.replace(0xFF8000, volume.size(), volume);
        bytes.replace(0xFFFFF0, 3, "\x90\x90\xE9");
        std::string entry(24, '\0');
        entry[0] = (char)AMD_BIOS_BIN;
        put(entry, 2, 0x0001, 2); // reset image
        put(entry, 4, 0x8000, 4);
        put(entry, 8, 0xFFFF8000, 8);
        put(entry, 16, 0x9D00000, 8);
        placeAmdDirectories(bytes, std::vector<std::string>(1, entry));
        const UINT32 efs = AMD_EMBEDDED_FIRMWARE_OFFSET;
        put(bytes, efs + offsetof(AMD_EMBEDDED_FIRMWARE, PSP_Directory), 0xFF021000, 4);
        put(bytes, efs + offsetof(AMD_EMBEDDED_FIRMWARE, BIOS1_Entry), 0xFF022000, 4);
        const UByteArray image = toBytes(bytes + std::string(0x410, 'f'));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        REQUIRE(countItems(model, Types::PspFile) == 1);
        const UModelIndex found = firstItem(model, Types::Volume);
        REQUIRE(found.isValid());
        REQUIRE(model.base(found) == 0xFF8000);
        CHECK(str(model.info(found)).find("Header address: FFFF8000h") != std::string::npos);
        CHECK(parser.getAddressDiff() == 0xFF000000ULL);
        const UModelIndex footer = model.findByBase(0x1000000);
        CHECK(str(model.info(footer)).find("ddress:") == std::string::npos);
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("An AMD ROM over 32 MB is one ROM when its directories name flash offsets past 32 MB")
{
    const UByteArray image = toBytes(amdImageWithApcbAt(0x2100000));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(countItems(model, Types::Image) == 1);
    const UModelIndex apcb = itemNamed(model, UString("AMD Platform Configuration Block"));
    REQUIRE(apcb.isValid());
    CHECK(model.base(apcb) == 0x2100000);
    CHECK(ParserInvariants(&model).verify(image).empty());

    // Directories that stay in the first 32 MB keep it a bank of 32 MB, whatever the size of the file
    const UByteArray inside = toBytes(amdImageWithApcbAt(0x100000));
    TreeModel insideModel;
    FfsParser insideParser(&insideModel);
    REQUIRE(insideParser.parse(inside) == U_SUCCESS);
    CHECK(countItems(insideModel, Types::Image) == 2);
    CHECK(ParserInvariants(&insideModel).verify(inside).empty());
}

TEST_CASE("The directories of every firmware entry table of an AMD ROM come before the files of the first one")
{
    // The first table's BIOS directory calls everything from A00000h on the BIOS binary, the second table's
    // directories lie in there
    const UINT32 imageAddress = 0xFF000000;
    std::string bytes(0x1000000, '\xFF');
    std::string entry(24, '\0');
    entry[0] = (char)AMD_BIOS_BIN;
    put(entry, 2, 0x0001, 2); // reset image
    put(entry, 4, 0x600000, 4);
    put(entry, 8, imageAddress + 0xA00000, 8);
    put(entry, 16, 0x9D00000, 8);
    bytes.replace(0xFFFFF0, 3, "\x90\x90\xE9");
    const std::string psp = amdDirectory(AMD_PSP_DIRECTORY_HEADER_SIGNATURE, std::vector<std::string>());
    const std::string bios = amdDirectory(AMD_BIOS_HEADER_SIGNATURE, std::vector<std::string>(1, entry));
    const std::string secondPsp = amdDirectory(
        AMD_PSP_DIRECTORY_HEADER_SIGNATURE,
        std::vector<std::string>(1, pspEntry(AMD_FW_PSP_SMU_FIRMWARE, 0x800, imageAddress + 0xC02000)));
    bytes.replace(0x21000, psp.size(), psp);
    bytes.replace(0x22000, bios.size(), bios);
    bytes.replace(0xC00000, secondPsp.size(), secondPsp);
    bytes.replace(0xC02000, 0x800, std::string(0x800, 'p'));
    const UINT32 tables[] = { AMD_EMBEDDED_FIRMWARE_OFFSET, 0x820000 };
    const UINT32 directories[] = { 0x21000, 0xC00000 };
    for (int i = 0; i < 2; i++) {
        put(bytes, tables[i], AMD_EMBEDDED_FIRMWARE_SIGNATURE, 4);
        put(bytes, tables[i] + offsetof(AMD_EMBEDDED_FIRMWARE, PSP_Directory), imageAddress + directories[i], 4);
    }
    put(bytes, tables[0] + offsetof(AMD_EMBEDDED_FIRMWARE, BIOS1_Entry), imageAddress + 0x22000, 4);
    const UByteArray image = toBytes(bytes);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex found = model.findByBase(0xC00000);
    CHECK(model.type(found) == Types::DirectoryTable);
    CHECK(model.text(found) == UString("FET PSP"));
    CHECK(itemNamed(model, UString("SMU firmware")).isValid());
    CHECK(messageCount(parser, "directory table at offset C00000h is inside") == 0);
    UINT32 entryTables = 0;
    for (int i = 0; i < 2; i++)
        entryTables += model.name(model.findByBase(tables[i])) == UString("Firmware entry table") ? 1 : 0;
    CHECK(entryTables == 2);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("The files of an AMD image lie side by side, even if a volume spans the table that leads to them")
{
    // The volume begins with the image, and its only file ends behind the firmware entry table
    const UINT32 imageAddress = 0xFFFC0000;
    const UINT32 directory = 0x21000;
    const UINT32 firstFile = 0x22000;
    const UINT32 fileSize = 0x40;
    const UINT32 count = 20;
    const std::string file = ffsFile('V', EFI_FV_FILETYPE_RAW, std::string(AMD_EMBEDDED_FIRMWARE_OFFSET, 'v'));
    std::string bytes = ffsVolume(std::vector<std::string>(1, file), 0x30000).substr(0, 0x20000);
    bytes.resize(0x40000, '\xFF');
    std::vector<std::string> entries;
    for (UINT32 i = 0; i < count; i++) {
        const UINT32 offset = firstFile + 2 * i * fileSize;
        entries.push_back(pspEntry(AMD_ABL0, fileSize, imageAddress + offset));
        bytes.replace(offset, fileSize, std::string(fileSize, (char)('a' + i)));
    }
    const std::string table = amdDirectory(AMD_PSP_DIRECTORY_HEADER_SIGNATURE, entries);
    bytes.replace(directory, table.size(), table);
    put(bytes, AMD_EMBEDDED_FIRMWARE_OFFSET, AMD_EMBEDDED_FIRMWARE_SIGNATURE, 4);
    put(bytes, AMD_EMBEDDED_FIRMWARE_OFFSET + offsetof(AMD_EMBEDDED_FIRMWARE, PSP_Directory),
        imageAddress + directory, 4);
    const UByteArray image = toBytes(bytes);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(countItems(model, Types::PspFile) == count);
    const UModelIndex root = model.index(0, 0);
    for (UINT32 i = 0; i < count; i++) {
        CAPTURE(i);
        const UModelIndex found = model.findByBase(firstFile + 2 * i * fileSize);
        CHECK(model.type(found) == Types::PspFile);
        CHECK(model.parent(found) == root);
    }
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("The PSP reads an address from FF000000h on in the half of a 32 MB ROM that holds the directory")
{
    const UINT32 romSize = 0x2000000;
    const UINT32 upperHalf = 0x1000000;
    CHECK(amdPhysicalOffset(0xFF000000, romSize, 0) == 0);
    CHECK(amdPhysicalOffset(0xFF000000, romSize, upperHalf) == upperHalf);
    CHECK(amdPhysicalOffset(0xFF001000, romSize, 0) == 0x1000);
    CHECK(amdPhysicalOffset(0xFF001000, romSize, upperHalf) == upperHalf + 0x1000);
    CHECK(amdPhysicalOffset(0xFEFFFFFF, romSize, 0) == 0xFFFFFF);
    // A ROM of 16 MB has no halves
    CHECK(amdPhysicalOffset(0xFF000000, upperHalf) == 0);
    CHECK(amdPhysicalOffset(0xFF001000, upperHalf) == 0x1000);
}

TEST_CASE("A file that two entries of an AMD directory name is one item, which lists both")
{
    const UINT32 imageAddress = 0xFFFC0000;
    // The second entry names all of the file, or only its first half
    const UINT32 sizes[] = { 0x200, 0x100 };
    for (const UINT32 size : sizes) {
        CAPTURE(size);
        std::string bytes = amdImageWithPspEntries({ pspEntry(AMD_ABL0, 0x200, imageAddress + 0x24000),
                                                     pspEntry(AMD_ABL1, size, imageAddress + 0x24000) });
        bytes.replace(0x24000, 0x200, std::string(0x200, 'f'));
        const UByteArray image = toBytes(bytes);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        const UModelIndex file = firstItem(model, Types::PspFile);
        REQUIRE(file.isValid());
        const std::string info = str(model.info(file));
        CHECK(info.find("Parent: PSP directory table (entry 1), base: 21000h") != std::string::npos);
        const bool isSame = size == 0x200;
        CHECK((info.find("Parent: PSP directory table (entry 2), base: 21000h") != std::string::npos) == isSame);
        CHECK(itemsWithMessage(parser, PspMessages::ItemAlreadyAdded)
              == std::vector<UModelIndex>((size_t)isSame, file));
        CHECK(countItems(model, Types::PspFile, file) + isSame == 2);
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("The files of an AMD image lie in each other up to a limit, and a deeper one is left out")
{
    const UINT32 imageAddress = 0xFFFC0000;
    for (UINT32 deeper = 0; deeper < 2; deeper++) {
        CAPTURE(deeper);
        // Each file begins and ends inside of the one before it. The image is the first level
        std::vector<std::string> entries;
        for (UINT32 i = 0; i < AMD_MAX_NESTING_LEVEL + deeper; i++)
            entries.push_back(pspEntry(AMD_ABL0, 0xF0 - 8 * i, imageAddress + 0x24000 + 4 * i));
        const UByteArray image = toBytes(amdImageWithPspEntries(entries));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(countItems(model, Types::PspFile) == AMD_MAX_NESTING_LEVEL);
        const std::vector<UModelIndex> tooDeep = itemsWithMessage(parser, PspMessages::ItemNestedTooDeep);
        REQUIRE(tooDeep.size() == deeper);
        if (deeper != 0)
            CHECK(str(model.name(tooDeep[0])) == "17 - AGESA bootloader stage 0");
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("A file that an AMD directory places in the parsed contents of a BIOS binary is left out")
{
    const UINT32 imageAddress = 0xFFFC0000;
    // Inside of the microcode in the binary, and right behind the binary
    const UINT32 places[] = { 0x24200, 0x24800 };
    for (const UINT32 place : places) {
        CAPTURE(place);
        std::string bytes = amdImageWithPspEntries({ pspEntry(AMD_ABL0, 0x100, imageAddress + place) });
        const std::string directory = amdDirectory(
            AMD_BIOS_HEADER_SIGNATURE,
            { pspEntry(AMD_BIOS_BIN, 0x800, imageAddress + 0x24000) + std::string(sizeof(UINT64), '\xFF') });
        bytes.replace(0x22000, directory.size(), directory);
        bytes.replace(0x24000, 0x400, microcodeUpdate(0x3D0, 0x400));
        const UByteArray image = toBytes(bytes);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(countItems(model, Types::IntelMicrocode) == 1);
        const UModelIndex entry = itemNamed(model, UString("1 - AGESA bootloader stage 0"));
        REQUIRE(entry.isValid());
        const bool isInside = place == 0x24200;
        CHECK(itemNamed(model, UString("AGESA bootloader stage 0")).isValid() == !isInside);
        CHECK(itemsWithMessage(parser, PspMessages::ItemInsideAnother)
              == std::vector<UModelIndex>((size_t)isInside, entry));
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_SUITE_END();

}
