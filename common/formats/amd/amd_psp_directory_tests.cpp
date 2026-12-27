/* amd_psp_directory_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the directories of AMD flash images.
 */

#include <cstddef>
#include <cstdlib>
#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../formats/uefi/uefi_acpi.h"
#include "../../bytereader.h"
#include "../../compression/tiano.h"
#include "../../crypto/sha2.h"
#include "../../crypto/sm3.h"
#include "../../ffsparser.h"
#include "../../ffsreport.h"
#include "../../formats/amd/amd_efs.h"
#include "../../formats/amd/amd_psp_directory.h"
#include "../../formats/intel/intel_cse_extension.h"
#include "../../formats/intel/intel_fit.h"
#include "../../formats/intel/intel_flash_descriptor.h"
#include "../../formats/intel/intel_fpt.h"
#include "../../formats/intel/intel_key_signature.h"
#include "../../formats/uefi/uefi_option_rom.h"
#include "../../formats/uefi/uefi_vss.h"
#include "../../databases.h"
#include "../../parserinvariants.h"
#include "../uefi/uefi_pe.h"
#include "../../resolver.h"
#include "../../third-party/zlib/zlib.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "../../utility.h"
#include "amd_psp_directory.h"
#include "../uefi/uefi_file.h"
#include "../uefi/uefi_section.h"

namespace {

TEST_SUITE_BEGIN("amd_psp_directory");

TEST_CASE("A version 1 AMD directory header is 16 bytes, whatever bits 23:20 of its additional info hold")
{
    // Version 1, a header size field of 2, 4 KB erase blocks, physical addresses and a directory of 4 KB
    const std::string bytes = amdImageWithCompressedBios(0x9BFFFE0, false, 0x80200001);
    REQUIRE(!bytes.empty());
    const UByteArray image = toBytes(bytes);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);

    // The checksum covers the 16-byte header and the entry right after it, and the entry names the BIOS image
    CHECK(messageCount(parser, "checksum is invalid") == 0);
    const UModelIndex bios = firstItem(model, Types::PspFile);
    REQUIRE(bios.isValid());
    PSP_DECOMPRESSION_RECORD pspRecord = { };
    CHECK(model.record(bios, pspRecord));
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("An AMD directory header with bit 31 set and address mode 0 states no region")
{
    // The size field of both holds 10h pages. Older directories have bit 31 set too, but other fields below it
    const UINT32 infos[] = { 0x80000010, 0x82000010 };
    for (size_t i = 0; i < 2; i++) {
        CAPTURE(i);
        std::string bytes(0x40000, '\xFF');
        placeAmdDirectories(bytes, std::vector<std::string>(), infos[i]);
        const UByteArray image = toBytes(bytes);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        const UModelIndex region = firstItem(model, Types::DirectoryRegion);
        CHECK(region.isValid() == (i == 1));
        if (region.isValid())
            CHECK(model.fullSize(region) == 0x10000);
        CHECK((str(model.info(model.findByBase(0x22000))).find("Additional info: 80000010h, of unknown meaning")
               != std::string::npos)
              == (i == 0));
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("An AMD location in flash offset mode at FF000000h or above is a physical address")
{
    // The directory leaves the mode to its entries, and the entry says flash offset but gives the physical
    // address of its file, as BIOS directories of some images do for their APOB data
    const UINT32 imageAddress = 0xFFFC0000;
    std::string bytes(0x40000, '\xFF');
    std::string entry(16, '\0');
    entry[0] = (char)AMD_FW_PSP_SMU_FIRMWARE;
    put(entry, 4, 0x100, 4);
    put(entry, 8, (1ULL << 62) | (imageAddress + 0x24000), 8);
    const std::string directory =
        amdDirectory(AMD_PSP_DIRECTORY_HEADER_SIGNATURE, std::vector<std::string>(1, entry), 0x40000000);
    bytes.replace(0x21000, directory.size(), directory);
    bytes.replace(0x24000, 0x100, std::string(0x100, 'p'));
    put(bytes, AMD_EMBEDDED_FIRMWARE_OFFSET, AMD_EMBEDDED_FIRMWARE_SIGNATURE, 4);
    put(bytes, AMD_EMBEDDED_FIRMWARE_OFFSET + offsetof(AMD_EMBEDDED_FIRMWARE, PSP_Directory),
        imageAddress + 0x21000, 4);
    const UByteArray image = toBytes(bytes);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);

    CHECK_FALSE(hasMessage(parser, "Invalid location"));
    const UModelIndex file = firstItem(model, Types::PspFile);
    REQUIRE(file.isValid());
    CHECK(model.base(file) == 0x24000);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("A PSP directory entry of the SEV driver's type is S3 NV data when no signed file is there")
{
    const UINT32 imageAddress = 0xFFFC0000;
    const struct {
        std::string data;
        const char* name;
    } cases[] = { { pspFileWithHeader(std::string(0x2E00, '\xA1'), true, true), "SEV driver" },
                  { std::string(0x3000, '\xFF'), "S3 NV data" },
                  { std::string(0x3000, '\x09'), "S3 NV data" } };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string bytes(0x40000, '\xFF');
        placeAmdDirectories(bytes, std::vector<std::string>());
        const std::string directory =
            amdDirectory(AMD_PSP_DIRECTORY_HEADER_SIGNATURE,
                         std::vector<std::string>(1, pspEntry(AMD_SEV_DRIVER, 0x3000, imageAddress + 0x30000)));
        bytes.replace(0x21000, directory.size(), directory);
        bytes.replace(0x30000, cases[i].data.size(), cases[i].data);
        const UByteArray image = toBytes(bytes);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(model.name(firstItem(model, Types::PspFile)) == UString(cases[i].name));
        CHECK(model.name(firstItem(model, Types::DirectoryTableEntry)) == UString("1 - ") + cases[i].name);
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("A PSP directory entry for the BIOS directory that leads to other data is a file")
{
    const UINT32 directoryOffset = 0x21000; // Those of the image that the helper makes
    const UINT32 fileOffset = 0x24000;
    const UINT32 fileSize = 0x1000;
    // A packed file that begins with zeros, one that begins with other data, and nothing
    std::string packed(fileSize, 'p');
    packed.replace(0, 0x14, std::string(0x14, '\0'));
    const struct {
        std::string file;
        bool isFile;
        const char* message;
    } cases[] = {
        { packed, true, "" },
        { std::string(fileSize, 'p'), true, "" },
        { std::string(fileSize, '\0'), false, "There is no directory table at offset" },
        { std::string(fileSize, '\xFF'), false, "There is no directory table at offset" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string bytes = amdImageWithPspFile(cases[i].file, fileSize);
        const std::string directory = amdDirectory(
            AMD_PSP_DIRECTORY_HEADER_SIGNATURE,
            std::vector<std::string>(1, pspEntry(AMD_FW_BIOS_TABLE, fileSize, 0xFFFC0000 + fileOffset)));
        bytes.replace(directoryOffset, directory.size(), directory);
        const UByteArray image = toBytes(bytes);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        const UModelIndex found = model.findByBase(fileOffset);
        CHECK((model.type(found) == Types::PspFile) == cases[i].isFile);
        if (cases[i].isFile) {
            CHECK(model.name(found) == UString("unknown"));
            CHECK(model.text(found) == UString("Type 49h"));
            CHECK(messageCount(parser, "directory") == 0);
        }
        else {
            CHECK(messageCount(parser, cases[i].message) == 1);
            CHECK(messageCount(parser, "Failed to parse PSP directory file: BIOS L2 A/B directory") == 1);
        }
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("An override block without a location is no file, whatever size its BIOS directory entry has")
{
    // The size reaches over the embedded firmware structure and the directories
    std::string entry(24, '\0');
    entry[0] = (char)AMD_BIOS_APOB;
    put(entry, 4, 0x30000, 4);
    put(entry, 16, 0x4000000, 8);
    std::string bytes(0x40000, '\xFF');
    placeAmdDirectories(bytes, std::vector<std::string>(1, entry));
    const UByteArray image = toBytes(bytes);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(itemNamed(model, UString("1 - AMD Platform Override Block")).isValid());
    CHECK(countItems(model, Types::PspFile) == 0);
    CHECK(messageCount(parser, "AMD Platform Override Block") == 0);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("A BIOS directory entry of type 99h is named Video BIOS only for a display controller's ROM")
{
    // A PCI expansion ROM with its PCI data structure at 40h, of a display controller, and one of a network
    // controller
    std::string video(0x200, '\0');
    put(video, 0, PCI_EXPANSION_ROM_SIGNATURE, 2);
    put(video, PCI_EXPANSION_ROM_PCIR_OFFSET, 0x40, 2);
    put(video, 0x40, PCI_DATA_STRUCTURE_SIGNATURE, 4);
    video[0x40 + offsetof(PCI_DATA_STRUCTURE, BaseClass)] = PCI_BASE_CLASS_DISPLAY;
    std::string network = video;
    network[0x40 + offsetof(PCI_DATA_STRUCTURE, BaseClass)] = 0x02;
    const UINT8 types[] = { AMD_BIOS_TYPE_99, AMD_BIOS_TYPE_99, AMD_BIOS_HW_IPCFG };
    const std::string files[] = { video, network, std::string(0x100, 'h') };
    std::string image(0x40000, '\xFF');
    std::vector<std::string> entries;
    for (size_t i = 0; i < 3; i++) {
        const UINT32 offset = 0x23000 + 0x1000 * (UINT32)i;
        image.replace(offset, files[i].size(), files[i]);
        std::string entry(24, '\0');
        entry[0] = (char)types[i];
        put(entry, 4, files[i].size(), 4);
        put(entry, 8, 0xFFFC0000 + offset, 8);
        put(entry, 16, 0xFFFFFFFFFFFFFFFFULL, 8);
        entries.push_back(entry);
    }
    placeAmdDirectories(image, entries);
    const UByteArray bytes = toBytes(image);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(bytes) == U_SUCCESS);
    const UModelIndex bios = firstOfSubtype(model, Types::DirectoryTable, Subtypes::BIOSDirectory);
    REQUIRE(bios.isValid());
    REQUIRE(model.rowCount(bios) == 3);
    CHECK(model.name(model.index(0, 0, bios)) == UString("1 - Video BIOS"));
    CHECK(model.name(model.index(1, 0, bios)) == UString("2 - unknown"));
    CHECK(model.name(model.index(2, 0, bios)) == UString("3 - HW IP configuration"));
    CHECK(ParserInvariants(&model).verify(bytes).empty());
}

TEST_CASE("A directory no table of an AMD image names is parsed when it is aligned and its checksum is valid")
{
    const UINT32 imageAddress = 0xFFFC0000;
    const std::string directory = amdDirectory(
        AMD_PSP_DIRECTORY_HEADER_SIGNATURE,
        std::vector<std::string>(1, pspEntry(AMD_FW_PSP_SMU_FIRMWARE, 0x800, imageAddress + 0x2C000)));
    const struct {
        UINT32 offset;
        bool validChecksum;
        bool inVolume;
        bool found;
    } cases[] = { { 0x2A000, true, false, true },
                  { 0x2A000, false, false, false },
                  { 0x2A100, true, false, false },
                  { 0x2A000, true, true, false } };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string bytes(0x40000, '\xFF');
        placeAmdDirectories(bytes, std::vector<std::string>());
        if (cases[i].inVolume) {
            const std::string volume = ffsVolume(
                std::vector<std::string>(1, ffsFile(0x53, EFI_FV_FILETYPE_RAW, std::string(0x3000, 'x'))));
            bytes.replace(0x29000, volume.size(), volume);
        }
        bytes.replace(0x2C000, 0x800, std::string(0x800, 'p'));
        bytes.replace(cases[i].offset, directory.size(), directory);
        if (!cases[i].validChecksum)
            bytes[cases[i].offset + 4] ^= 1;
        const UByteArray image = toBytes(bytes);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        const int foundCount = cases[i].found ? 1 : 0;
        CHECK(countItems(model, Types::PspFile) == foundCount);
        const UModelIndex found = model.findByBase(cases[i].offset);
        CHECK((model.type(found) == Types::DirectoryTable) == cases[i].found);
        CHECK(messageCount(parser, "PSP directory table at offset 2A000h, which no other table names")
              == foundCount);
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("An AMD directory whose region overlaps another one is shown without a region")
{
    // The BIOS directory's region goes up to 2A000h, the region of the PSP directory at 28000h up to 2C000h
    const UINT32 imageAddress = 0xFFFC0000;
    std::string bytes(0x40000, '\xFF');
    placeAmdDirectories(bytes, std::vector<std::string>(), 0x20000008);
    const std::string directory = amdDirectory(
        AMD_PSP_DIRECTORY_HEADER_SIGNATURE,
        std::vector<std::string>(1, pspEntry(AMD_FW_PSP_SMU_FIRMWARE, 0x800, imageAddress + 0x29000)), 0x20000004);
    bytes.replace(0x28000, directory.size(), directory);
    bytes.replace(0x29000, 0x800, std::string(0x800, 'p'));
    const UByteArray image = toBytes(bytes);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(messageCount(parser, "PSP directory region at offset 28000h overlaps BIOS directory region, skipped")
          == 1);
    const UModelIndex table = model.findByBase(0x28000);
    CHECK(model.type(table) == Types::DirectoryTable);
    CHECK(model.base(table) == 0x28000);
    CHECK(model.type(model.parent(table)) == Types::DirectoryRegion);
    const UModelIndex file = itemNamed(model, UString("SMU firmware"));
    REQUIRE(file.isValid());
    CHECK(model.base(file) == 0x29000);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("A combo directory entry whose directory is past the end of the image names the entry's address")
{
    // A 192 KB image of a 256 KB ROM at FFFC0000h, with a combo directory at 21000h. Its entry points at
    // FFFFF000h, offset 3F000h of the ROM, which the image doesn't hold
    const UINT32 imageAddress = 0xFFFC0000;
    std::string bytes(0x30000, '\xFF');
    std::string combo(sizeof(AMD_PSP_COMBO_DIRECTORY_HEADER) + sizeof(AMD_PSP_COMBO_ENTRY), '\0');
    put(combo, 0, AMD_PSP_COMBO_DIRECTORY_HEADER_SIGNATURE, 4);
    put(combo, offsetof(AMD_PSP_COMBO_DIRECTORY_HEADER, NumEntries), 1, 4);
    put(combo, sizeof(AMD_PSP_COMBO_DIRECTORY_HEADER) + offsetof(AMD_PSP_COMBO_ENTRY, L2Address), 0xFFFFF000, 4);
    put(combo, offsetof(AMD_PSP_COMBO_DIRECTORY_HEADER, Checksum),
        fletcher32(combo.substr(offsetof(AMD_PSP_COMBO_DIRECTORY_HEADER, NumEntries))), 4);
    bytes.replace(0x21000, combo.size(), combo);
    put(bytes, AMD_EMBEDDED_FIRMWARE_OFFSET, AMD_EMBEDDED_FIRMWARE_SIGNATURE, 4);
    put(bytes, AMD_EMBEDDED_FIRMWARE_OFFSET + offsetof(AMD_EMBEDDED_FIRMWARE, PSP_Directory),
        imageAddress + 0x21000, 4);
    const UByteArray image = toBytes(bytes);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);

    CHECK(messageCount(
              parser,
              "Directory table location (FFFFF000h) pointed to by Combo directory table (entry 1) is invalid")
          == 1);
    CHECK_FALSE(hasMessage(parser, "Directory table location (21000h)"));
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("A combo directory entry for an empty place is no error, and one for other data is")
{
    const UINT32 imageAddress = 0xFFFC0000;
    const std::pair<std::string, bool> cases[] = { std::make_pair(std::string(4, '\xFF'), false),
                                                   std::make_pair(std::string("data"), true) };
    for (const std::pair<std::string, bool> & place : cases) {
        CAPTURE(place.second);
        std::string combo(sizeof(AMD_PSP_COMBO_DIRECTORY_HEADER) + sizeof(AMD_PSP_COMBO_ENTRY), '\0');
        put(combo, 0, AMD_PSP_COMBO_DIRECTORY_HEADER_SIGNATURE, 4);
        put(combo, offsetof(AMD_PSP_COMBO_DIRECTORY_HEADER, NumEntries), 1, 4);
        put(combo, sizeof(AMD_PSP_COMBO_DIRECTORY_HEADER) + offsetof(AMD_PSP_COMBO_ENTRY, L2Address),
            imageAddress + 0x23000, 4);
        put(combo, offsetof(AMD_PSP_COMBO_DIRECTORY_HEADER, Checksum),
            fletcher32(combo.substr(offsetof(AMD_PSP_COMBO_DIRECTORY_HEADER, NumEntries))), 4);
        std::string bytes(0x40000, '\xFF');
        bytes.replace(0x21000, combo.size(), combo);
        bytes.replace(0x23000, 4, place.first);
        put(bytes, AMD_EMBEDDED_FIRMWARE_OFFSET, AMD_EMBEDDED_FIRMWARE_SIGNATURE, 4);
        put(bytes, AMD_EMBEDDED_FIRMWARE_OFFSET + offsetof(AMD_EMBEDDED_FIRMWARE, PSP_Directory),
            imageAddress + 0x21000, 4);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(bytes)) == U_SUCCESS);
        CHECK(hasMessage(parser, "Failed to parse directory table pointed to by Combo directory table (entry 1)")
              == place.second);
        CHECK(hasMessage(parser, "There is no directory table at offset 23000h") == !place.second);
        CHECK(ParserInvariants(&model).verify(toBytes(bytes)).empty());
    }
}

// A directory of files C0h and C1h in the raw section of a file, at these offsets from its start
static UByteArray imageWithOwnDirectory(const UINT64 firstOffset, const UINT64 secondOffset,
                                        const UINT32 cookie = AMD_PSP_DIRECTORY_HEADER_SIGNATURE)
{
    std::string data(0x1000, '\xFF');
    const std::string directory = amdDirectory(
        cookie, { pspEntry(0xC0, 0x200, firstOffset), pspEntry(0xC1, 0x90, secondOffset) }, 0x20000401);
    data.replace(0, directory.size(), directory);
    data.replace(0x400, 0x200, std::string(0x200, 'a'));
    data.replace(0x600, 0x90, std::string(0x90, 'b'));
    return toBytes(ffsVolume({ ffsFile(0x51, EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, data)) }));
}

TEST_CASE("A PSP directory that starts a raw section is shown with the files behind it")
{
    const UByteArray image = imageWithOwnDirectory(0x400, 0x600);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex table = firstItem(model, Types::DirectoryTable);
    REQUIRE(table.isValid());
    CHECK(str(model.name(table)) == "PSP directory table");
    CHECK(str(model.info(table)).find("Entry count: 2\n") != std::string::npos);
    REQUIRE(model.rowCount(table) == 2);
    CHECK(str(model.name(model.index(1, 0, table))) == "2 - unknown");
    CHECK(str(model.text(model.index(1, 0, table))) == "Type C1h");
    CHECK(str(model.info(model.index(1, 0, table))).find("File location: 600h, from the start of the directory")
          != std::string::npos);

    // The table, a padding, both files and the free rest
    const UModelIndex section = model.parent(table);
    CHECK(model.type(section) == Types::Section);
    REQUIRE(model.rowCount(section) == 5);
    const UModelIndex file = model.index(3, 0, section);
    CHECK(model.type(file) == Types::PspFile);
    CHECK(str(model.text(file)) == "Type C1h");
    CHECK(model.body(file) == toBytes(std::string(0x90, 'b')));
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("A PSP directory in a raw section isn't shown when its files aren't in order behind it")
{
    // In the table, over each other, out of order, past the end, at an address of 64 bits, and a wrong cookie
    const UByteArray images[] = { imageWithOwnDirectory(0x20, 0x600),
                                  imageWithOwnDirectory(0x400, 0x5FF),
                                  imageWithOwnDirectory(0x600, 0x400),
                                  imageWithOwnDirectory(0x400, 0xF71),
                                  imageWithOwnDirectory(0x400, 0x100000600ULL),
                                  imageWithOwnDirectory(0x400, 0x600, AMD_BIOS_HEADER_SIGNATURE) };
    for (size_t i = 0; i < sizeof(images) / sizeof(images[0]); i++) {
        CAPTURE(i);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(images[i]) == U_SUCCESS);
        CHECK(countItems(model, Types::DirectoryTable) == 0);
        CHECK(countItems(model, Types::PspFile) == 0);
        CHECK(ParserInvariants(&model).verify(images[i]).empty());
    }
}

TEST_CASE("An AMD directory table with far too many entries is an error and no table")
{
    for (UINT32 i = 0; i < 2; i++) {
        CAPTURE(i);
        std::string bytes(0x40000, '\xFF');
        placeAmdDirectories(bytes, std::vector<std::string>());
        put(bytes, 0x22000 + offsetof(AMD_COMMON_HEADER, NumEntries), AMD_MAX_DIRECTORY_ENTRIES + i, 4);
        const UByteArray image = toBytes(bytes);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(messageCount(parser, "directory table at offset 22000h has too many entries (1025)") == i);
        CHECK((model.type(model.findByBase(0x22000)) == Types::DirectoryTable) == (i == 0));
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_SUITE_END();

}
