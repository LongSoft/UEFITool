/* amd_psp_file_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the files the directories of AMD flash images list.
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
#include "../../messages.h"
#include "../../parserinvariants.h"
#include "../uefi/uefi_pe.h"
#include "../uefi/uefi_section.h"
#include "../../resolver.h"
#include "../../third-party/zlib/zlib.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "../../utility.h"
#include "amd_psp_file.h"
#include "../uefi/uefi_file.h"

namespace {

TEST_SUITE_BEGIN("amd_psp_file");

TEST_CASE("A BIOS image the PSP decompresses keeps its destination, and a fixed file in it is pinned")
{
    for (int inVolume = 0; inVolume < 2; inVolume++) {
        CAPTURE(inVolume);
        const std::string bytes = amdImageWithCompressedBios(0x9BFFFE0, inVolume != 0);
        REQUIRE(!bytes.empty());
        const UByteArray image = toBytes(bytes);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);

        // The data begins in the item the BIOS directory entry points at, or in the section holding that place
        UModelIndex bios;
        if (inVolume)
            bios = firstItem(model, Types::Section, firstItem(model, Types::Volume));
        else
            bios = firstItem(model, Types::PspFile);
        REQUIRE(bios.isValid());
        REQUIRE(!model.hasEmptyUncompressedData(bios));
        PSP_DECOMPRESSION_RECORD pspRecord = { };
        REQUIRE(model.record(bios, pspRecord));
        CHECK(pspRecord.destination == 0x9BFFFE0);

        const UModelIndex file = firstItem(model, Types::File, bios);
        REQUIRE(file.isValid());
        REQUIRE(model.compressed(file));
        const std::vector<PIN_RECORD> pins = pinsOf(model, file);
        REQUIRE(pins.size() == 1);
        CHECK(pins[0].reason == PinReasons::FfsFixedAttribute);
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("The firmware entry table right in front of a packed BIOS image isn't packed itself")
{
    std::string bytes = amdImageWithCompressedBios(0x9BFFFE0, false);
    REQUIRE(!bytes.empty());
    // With the directories in front of the table, the BIOS image is the next item behind it
    const UINT32 imageAddress = 0xFFFC0000;
    const UINT32 table = 0x20000;
    bytes.replace(0x11000, 0x2000, bytes.substr(0x21000, 0x2000));
    bytes.replace(0x21000, 0x2000, std::string(0x2000, '\xFF'));
    put(bytes, table + offsetof(AMD_EMBEDDED_FIRMWARE, PSP_Directory), imageAddress + 0x11000, 4);
    put(bytes, table + offsetof(AMD_EMBEDDED_FIRMWARE, BIOS1_Entry), imageAddress + 0x12000, 4);
    const UByteArray image = toBytes(bytes);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);

    const UModelIndex bios = firstItem(model, Types::PspFile);
    REQUIRE(bios.isValid());
    CHECK(model.base(bios) == 0x23000);
    CHECK(model.holdsUnpackedData(bios));
    const UModelIndex added = model.findByBase(table);
    REQUIRE(added.isValid());
    CHECK(model.subtype(added) == Subtypes::FirmwareEntryTable);
    CHECK(!model.compressed(added));
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("A signed PSP file ends with its signature, also when the size in its header leaves the signature out")
{
    const struct {
        UINT32 romSize;
        UINT32 isSigned;
        UINT32 signatureType;
        UINT32 compressed;
        UINT32 entrySize;
        UINT32 fileSize;
    } cases[] = {
        // The size leaves the signature out, for an RSA-2048 and an RSA-4096 one, and the entry is a larger slot
        { 0x500, 1, 0, 0, 0x600, 0x600 },
        { 0x500, 1, 2, 0, 0x700, 0x700 },
        { 0x500, 1, 0, 0, 0x1000, 0x600 },
        // The size includes the signature
        { 0x600, 1, 0, 0, 0x1000, 0x600 },
        // No signature, a compressed file, an unknown signature type, and no room for a signature in the entry
        { 0x500, 0, 0, 0, 0x600, 0x500 },
        { 0x500, 1, 0, 1, 0x600, 0x500 },
        { 0x500, 1, 5, 0, 0x700, 0x500 },
        { 0x500, 1, 2, 0, 0x600, 0x500 },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const UINT32 imageAddress = 0xFFFC0000;
        std::string file(0x500, 'p');
        file.replace(0, 0x100, std::string(0x100, '\0'));
        put(file, 0x10, AMD_PSP_FILE_HEADER_SIGNATURE, 4);
        put(file, 0x14, 0x400, 4);
        put(file, 0x30, cases[i].isSigned, 4);
        put(file, 0x34, cases[i].signatureType, 4);
        put(file, 0x48, cases[i].compressed, 4);
        put(file, 0x6C, cases[i].romSize, 4);
        std::string bytes(0x40000, '\xFF');
        const std::string directory =
            amdDirectory(AMD_PSP_DIRECTORY_HEADER_SIGNATURE,
                         std::vector<std::string>(
                             1, pspEntry(AMD_FW_PSP_SMU_FIRMWARE, cases[i].entrySize, imageAddress + 0x24000)));
        bytes.replace(0x21000, directory.size(), directory);
        bytes.replace(0x24000, file.size(), file);
        bytes.replace(0x24500, 0x200, std::string(0x200, '\x5A'));
        put(bytes, AMD_EMBEDDED_FIRMWARE_OFFSET, AMD_EMBEDDED_FIRMWARE_SIGNATURE, 4);
        put(bytes, AMD_EMBEDDED_FIRMWARE_OFFSET + offsetof(AMD_EMBEDDED_FIRMWARE, PSP_Directory),
            imageAddress + 0x21000, 4);
        const UByteArray image = toBytes(bytes);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        const UModelIndex item = firstItem(model, Types::PspFile);
        REQUIRE(item.isValid());
        CHECK(model.fullSize(item) == cases[i].fileSize);
        CHECK((str(model.info(item)).find("Entry size: ") != std::string::npos)
              == (cases[i].entrySize != cases[i].fileSize));
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("A signed PSP file no directory lists is an item")
{
    const std::string data(0x400, '\xA1');
    const struct {
        std::string file;
        UINT32 offset;
        bool withItemBehind;
        UINT32 size; // 0 when it stays padding
    } cases[] = { { pspFileWithHeader(data, true, true), 0x30000, false, 0x600 },
                  { pspFileWithHeader(data, true, false), 0x30100, false, 0x600 },
                  { pspFileWithHeader(data, true, true), 0x23E00, true, 0x200 }, // Cut off by the listed file
                  { pspFileWithHeader(data, false, true), 0x30000, false, 0 },
                  { pspFileWithHeader(data, true, true), 0x30080, false, 0 },
                  { pspFileWithHeader(std::string(), true, true), 0x30000, false, 0 },
                  { pspFileWithHeader(data, true, true).replace(0x6C, 4, "\0\x01\0\0", 4), 0x30000, false, 0 },
                  { pspFileWithHeader(data, true, true).replace(0x6C, 4, "\0\x10\0\0", 4), 0x30000, false, 0 } };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string bytes = amdImageWithPspFile(pspFileWithHeader("listed", true, true), 0x1000);
        const size_t replacedSize = cases[i].withItemBehind ? cases[i].size : cases[i].file.size();
        const size_t writtenSize = cases[i].withItemBehind ? cases[i].size : std::string::npos;
        bytes.replace(cases[i].offset, replacedSize, cases[i].file.substr(0, writtenSize));
        const UByteArray image = toBytes(bytes);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        const int pspFiles = cases[i].size != 0 ? 2 : 1;
        CHECK(countItems(model, Types::PspFile) == pspFiles);
        const UModelIndex found = model.findByBase(cases[i].offset);
        if (cases[i].size != 0) {
            CHECK(model.type(found) == Types::PspFile);
            CHECK(model.subtype(found) == Subtypes::UnlistedPspFile);
            CHECK(model.name(found) == UString("Signed PSP file"));
            CHECK(model.base(found) == cases[i].offset);
            CHECK(model.fullSize(found) == cases[i].size);
            CHECK(str(model.info(found)).find("Signed size: 400h (1024)\nCompressed: No\n") != std::string::npos);
            CHECK((str(model.info(found)).find("Size in header: 600h (1536), cut off by the next item\n")
                   != std::string::npos)
                  == cases[i].withItemBehind);
        }
        else {
            CHECK(model.type(found) == Types::Padding);
        }
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("A signed PSP file in a volume of an AMD image stays in its file")
{
    std::string bytes = amdImageWithPspFile(pspFileWithHeader("listed", true, true), 0x1000);
    const std::string volume = ffsVolume(std::vector<std::string>(
        1,
        ffsFile(0x53, EFI_FV_FILETYPE_RAW,
                std::string(0xA0, 'x') + pspFileWithHeader(std::string(0x400, '\xA1'), true, true))));
    bytes.replace(0x30000, volume.size(), volume);
    const UByteArray image = toBytes(bytes);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(countItems(model, Types::PspFile) == 1);
    CHECK(countItems(model, Types::Volume) == 1);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("What a directory of an AMD image finds in a volume is pinned to its address")
{
    const std::string listed = pspFileWithHeader(std::string(0x400, '\xA1'), true, true);
    const std::string exact = ffsFile(0x53, EFI_FV_FILETYPE_RAW, std::string(0x100, 'x'));
    const struct {
        std::string file;
        UINT32 volume;
        UINT32 entrySize;
        UINT8 type;
    } cases[] = {
        // In a file of the volume, and a file of its own
        { ffsFile(0x53, EFI_FV_FILETYPE_RAW, std::string(0xFA0, 'x') + listed), 0x23000, 0x600, Types::PspFile },
        { exact, 0x24000 - 0x48, (UINT32)exact.size(), Types::File },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string bytes = amdImageWithPspFile(listed, cases[i].entrySize);
        const std::string volume = ffsVolume(std::vector<std::string>(1, cases[i].file));
        bytes.replace(cases[i].volume, volume.size(), volume);
        const UByteArray image = toBytes(bytes);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        REQUIRE(countItems(model, Types::Volume) == 1);
        const UModelIndex found = model.findByBase(0x24000);
        REQUIRE(model.type(found) == cases[i].type);
        const std::vector<PIN_RECORD> pins = pinsOf(model, found);
        REQUIRE(pins.size() == 1);
        CHECK(pins[0].reason == PinReasons::LocatedByAddress);
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("Unknown data of a section is reported unless a directory of an AMD image lists just this data")
{
    const std::string data(0x200, '\0');
    std::string guided(sizeof(EFI_GUID_DEFINED_SECTION), '\0');
    guided.replace(0, sizeof(EFI_GUID), std::string(sizeof(EFI_GUID), '\x33'));
    const size_t dataOffset = sizeof(EFI_COMMON_SECTION_HEADER) + guided.size();
    put(guided, offsetof(EFI_GUID_DEFINED_SECTION, DataOffset), dataOffset, 2);
    std::vector<std::string> files;
    files.push_back(ffsFile(0x52, EFI_FV_FILETYPE_RAW, std::string(0x800, 'x')));
    files.push_back(ffsFile(0x53, EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_GUID_DEFINED, guided + data)));
    const std::string volume = ffsVolume(files);
    const UINT32 volumeOffset = 0x30000;
    const UINT32 dataStart = volumeOffset + (UINT32)(volume.find(guided) + guided.size());
    // The place of the listed file is counted from the data. The last one is in the file in front
    const struct {
        int offset;
        UINT32 size;
        bool isListed;
    } cases[] = {
        { 0, 0x200, true },
        { 0, 0x1F0, false },
        { 0x10, 0x1F0, false },
        { -0x400, 0x200, false },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string bytes(0x40000, '\xFF');
        bytes.replace(volumeOffset, volume.size(), volume);
        std::string entry(sizeof(AMD_BIOS_DIRECTORY_ENTRY), '\0');
        entry[offsetof(AMD_BIOS_DIRECTORY_ENTRY, Type)] = (char)AMD_BIOS_BIN;
        put(entry, offsetof(AMD_BIOS_DIRECTORY_ENTRY, Size), cases[i].size, 4);
        const UINT32 place = (UINT32)((int)dataStart + cases[i].offset);
        put(entry, offsetof(AMD_BIOS_DIRECTORY_ENTRY, AddressMode), 0xFFFC0000 + place, 8);
        placeAmdDirectories(bytes, std::vector<std::string>(1, entry));
        const UByteArray image = toBytes(bytes);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        const UModelIndex listed = firstItem(model, Types::PspFile);
        REQUIRE(listed.isValid());
        CHECK(model.base(listed) == place);
        CHECK(model.fullSize(listed) == cases[i].size);
        CHECK((model.type(model.parent(listed)) == Types::Section) == cases[i].isListed);
        CHECK(hasMessage(parser, "Non-UEFI data found in sections area") == !cases[i].isListed);
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("An entry of an AMD directory for the start of a volume is noted on the volume")
{
    // The entry leads to 600h bytes at 24000h, where the volume starts, or 20h bytes behind its start
    const struct {
        UINT32 volume;
        bool noted;
    } cases[] = { { 0x24000, true }, { 0x24000 - 0x20, false } };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string bytes = amdImageWithPspFile(pspFileWithHeader("listed", true, true), 0x600);
        const std::string file = ffsFile(0x53, EFI_FV_FILETYPE_RAW, std::string(0x100, 'x'));
        const std::string volume = ffsVolume(std::vector<std::string>(1, file), 0x1000);
        bytes.replace(cases[i].volume, volume.size(), volume);
        const UByteArray image = toBytes(bytes);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(countItems(model, Types::PspFile) == 0);
        CHECK(hasMessage(parser, "overlaps the header or tail of") == !cases[i].noted);
        const UModelIndex found = model.findByBase(cases[i].volume);
        REQUIRE(model.type(found) == Types::Volume);
        CHECK((str(model.info(found)).find("\nPSP directory file: offset 24000h\n  size 600h\n")
               != std::string::npos)
              == cases[i].noted);
        CHECK(pinsOf(model, found).size() == 1);
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("The BIOS NV storage that shares bytes with an NVRAM volume is noted on the volume")
{
    std::string store(0x1000, '\xFF');
    store.replace(0, sizeof(VSS_VARIABLE_STORE_HEADER), std::string(sizeof(VSS_VARIABLE_STORE_HEADER), '\0'));
    store.replace(0, 4, "$VSS");
    put(store, offsetof(VSS_VARIABLE_STORE_HEADER, Size), store.size(), 4);
    put(store, offsetof(VSS_VARIABLE_STORE_HEADER, Format), NVRAM_VSS_VARIABLE_STORE_FORMATTED, 1);
    put(store, offsetof(VSS_VARIABLE_STORE_HEADER, State), NVRAM_VSS_VARIABLE_STORE_HEALTHY, 1);
    const std::string nvram = nvramVolume(store);
    const std::string file = ffsFile(0x53, EFI_FV_FILETYPE_RAW, std::string(0x100, 'x'));
    const std::string other = ffsVolume(std::vector<std::string>(1, file), 0x1000);
    const UINT32 volumeOffset = 0x30000;
    const UINT32 nvSize = (UINT32)nvram.size();
    const struct {
        bool isNvram;
        UINT8 type;
        UINT32 offset;
        UINT32 size;
        bool isNoted;
    } cases[] = {
        // From inside the store to behind it, from in front of the volume, and past its end
        { true, AMD_BIOS_NV_ST, volumeOffset + 0x110, nvSize - 0x120, true },
        { true, AMD_BIOS_NV_ST, volumeOffset - 0x1000, 0x1000 + nvSize / 2, true },
        { true, AMD_BIOS_NV_ST, volumeOffset + 0x110, nvSize, true },
        // Another type, and a volume with files between two NVRAM volumes
        { true, AMD_BIOS_APCB, volumeOffset - 0x1000, 0x1000 + nvSize / 2, false },
        { false, AMD_BIOS_NV_ST, volumeOffset - 0x800, 0x900, false },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string bytes(0x40000, '\xFF');
        if (cases[i].isNvram) {
            bytes.replace(volumeOffset, nvram.size(), nvram);
        }
        else {
            bytes.replace(volumeOffset - 0x8000, nvram.size(), nvram);
            bytes.replace(volumeOffset, other.size(), other);
            bytes.replace(volumeOffset + 0x8000, nvram.size(), nvram);
        }
        std::string entry(sizeof(AMD_BIOS_DIRECTORY_ENTRY), '\0');
        entry[offsetof(AMD_BIOS_DIRECTORY_ENTRY, Type)] = (char)cases[i].type;
        put(entry, offsetof(AMD_BIOS_DIRECTORY_ENTRY, Size), cases[i].size, 4);
        put(entry, offsetof(AMD_BIOS_DIRECTORY_ENTRY, AddressMode), 0xFFFC0000 + cases[i].offset, 8);
        placeAmdDirectories(bytes, std::vector<std::string>(1, entry));
        const UByteArray image = toBytes(bytes);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        const UModelIndex found = model.findByBase(volumeOffset);
        REQUIRE(model.type(found) == Types::Volume);
        CHECK(hasMessage(parser, " overlaps ") == !cases[i].isNoted);
        const std::string note = "\nBIOS directory file: offset " + str(usprintf("%Xh", cases[i].offset));
        CHECK((str(model.info(found)).find(note) != std::string::npos) == cases[i].isNoted);
        CHECK(pinCount(model, found, PinReasons::LocatedByAddress) == 1);
        const UModelIndex listed = firstItem(model, Types::DirectoryTableEntry);
        REQUIRE(listed.isValid());
        const bool isNamed = str(model.info(listed)).find("\nIn volume: offset 30000h") != std::string::npos;
        CHECK(isNamed == cases[i].isNoted);
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("A BIOS file that begins inside a volume is noted on the volume")
{
    std::vector<std::string> files;
    files.push_back(ffsFile(0x53, EFI_FV_FILETYPE_RAW, std::string(0xF00, 'x')));
    files.push_back(ffsFile(0x54, EFI_FV_FILETYPE_RAW, std::string(0x800, 'y')));
    const std::string volume = ffsVolume(files, 0x2000);
    const UINT32 volumeOffset = 0x30000;
    const struct {
        bool isBios;
        UINT8 type;
        UINT32 offset;
        UINT32 size;
        bool isNoted;
    } cases[] = {
        // Inside the volume, but not between its items, and from inside the volume to behind it
        { false, AMD_FW_BIOS_RTM, volumeOffset + 0x1000, 0x900, true },
        { false, AMD_SEV_DRIVER, volumeOffset + 0x1000, 0x1800, true },
        { true, AMD_BIOS_BIN, volumeOffset + 0x1000, 0x1800, true },
        // From in front of the volume, other types, and the same number in the other kind of directory
        { false, AMD_FW_BIOS_RTM, volumeOffset - 0x800, 0x1000, false },
        { false, AMD_ABL0, volumeOffset + 0x1000, 0x1800, false },
        { true, AMD_BIOS_RTM_PUBKEY2, volumeOffset + 0x1000, 0x1800, false },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string bytes(0x40000, '\xFF');
        bytes.replace(volumeOffset, volume.size(), volume);
        const UINT64 address = 0xFFFC0000 + cases[i].offset;
        if (cases[i].isBios) {
            std::string entry(sizeof(AMD_BIOS_DIRECTORY_ENTRY), '\0');
            entry[offsetof(AMD_BIOS_DIRECTORY_ENTRY, Type)] = (char)cases[i].type;
            put(entry, offsetof(AMD_BIOS_DIRECTORY_ENTRY, Size), cases[i].size, 4);
            put(entry, offsetof(AMD_BIOS_DIRECTORY_ENTRY, AddressMode), address, 8);
            placeAmdDirectories(bytes, std::vector<std::string>(1, entry));
        }
        else {
            placeAmdDirectories(bytes, std::vector<std::string>());
            const std::string directory =
                amdDirectory(AMD_PSP_DIRECTORY_HEADER_SIGNATURE,
                             std::vector<std::string>(1, pspEntry(cases[i].type, cases[i].size, address)));
            bytes.replace(0x21000, directory.size(), directory);
        }
        const UByteArray image = toBytes(bytes);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(hasMessage(parser, " overlaps ") == !cases[i].isNoted);
        const UModelIndex found = model.findByBase(volumeOffset);
        REQUIRE(model.type(found) == Types::Volume);
        const std::string note = "directory file: offset " + str(usprintf("%Xh", cases[i].offset));
        CHECK((str(model.info(found)).find(note) != std::string::npos) == cases[i].isNoted);
        const UModelIndex listed = firstItem(model, Types::DirectoryTableEntry);
        REQUIRE(listed.isValid());
        const bool isNamed = str(model.info(listed)).find("\nIn volume: offset 30000h") != std::string::npos;
        CHECK(isNamed == cases[i].isNoted);
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("The parts a PSP file lists in its signed data are its children")
{
    for (int i = 0; i < 5; i++) {
        CAPTURE(i);
        const bool withMark = i != 1;
        const bool withSize = i != 2;
        // The table ends with a pair of zeros, or with the signed data
        const int tableSize = i == 3 ? 0x10 : 0x20;
        std::string table(tableSize, '\0');
        const UINT32 first = 0x200 + (UINT32)table.size();
        put(table, 0, 0, 4); // The first part has number 0
        put(table, 4, first, 4);
        put(table, 8, 0x101D, 4);
        put(table, 12, first + 0x600, 4);
        std::string parts = pspFileWithHeader(std::string(0x400, '\xA1'), withMark, withSize);
        put(parts, 0x48, 1, 4);
        put(parts, 0x50, 0x1234, 4);
        if (i == 4)
            parts = std::string(parts.size(), '\xFF');
        const std::string file = pspFileWithHeader(table, withMark, withSize)
            + parts
            + pspFileWithHeader(std::string(0x300, '\xA2'), withMark, withSize);
        const UINT32 entrySize = i == 0 ? 0x1000 : (UINT32)file.size();
        const UByteArray image = toBytes(amdImageWithPspFile(file, entrySize));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        const UModelIndex item = firstItem(model, Types::PspFile);
        REQUIRE(item.isValid());
        CHECK(model.base(item) == 0x24000);
        CHECK(model.fullSize(item) == file.size());
        CHECK(str(model.info(item)).find("Number of parts: 2\n") != std::string::npos);
        CHECK((str(model.info(item)).find("Entry size: 1000h (4096)") != std::string::npos) == (i == 0));
        REQUIRE(model.rowCount(item) == 3);
        const UModelIndex tableItem = model.index(0, 0, item);
        CHECK(model.type(tableItem) == Types::PspFile);
        CHECK(model.name(tableItem) == UString("Part table"));
        CHECK(model.fullSize(tableItem) == first);
        const UModelIndex firstPart = model.index(1, 0, item);
        CHECK(model.fullSize(firstPart) == 0x600);
        const Types::ItemTypes firstPartType = i == 4 ? Types::Padding : Types::PspFile;
        CHECK(model.type(firstPart) == firstPartType);
        if (i != 4) {
            CHECK(model.name(firstPart) == model.name(item));
            CHECK(model.text(firstPart) == UString("Part 0h"));
            CHECK(str(model.info(firstPart))
                      .find("Part number: 0h\nSigned size: 400h (1024)\nCompressed: Yes\n"
                            "Uncompressed size: 1234h (4660)\n")
                  != std::string::npos);
        }
        const UModelIndex secondPart = model.index(2, 0, item);
        CHECK(model.text(secondPart) == UString("Part 101Dh"));
        CHECK(model.fullSize(secondPart) == 0x500);
        CHECK(str(model.info(secondPart)).find("Part number: 101Dh\nSigned size: 300h (768)\nCompressed: No\n")
              != std::string::npos);
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("Signed data that isn't a table of parts leaves a PSP file whole")
{
    for (int i = 0; i < 4; i++) {
        CAPTURE(i);
        std::string table(0x20, '\0');
        put(table, 0, 0x10, 4);
        const int firstOffset = i == 0 ? 0x224 : 0x220;
        put(table, 4, firstOffset, 4); // Not where the first file ends
        put(table, 8, 0x11, 4);
        int secondOffset;
        if (i == 1)
            secondOffset = 0x220;
        else if (i == 2)
            secondOffset = 0xF80;
        else
            secondOffset = 0x820;
        put(table, 12, secondOffset, 4); // Doesn't grow, or no room for a header
        std::string file = pspFileWithHeader(table, true, true)
            + pspFileWithHeader(std::string(0x400, '\xA1'), true, true)
            + pspFileWithHeader(std::string(0x300, '\xA2'), true, true);
        if (i == 3)
            put(file, 0x820 + 0x6C, 0x10000, 4); // The last part runs out of the entry
        const UByteArray image = toBytes(amdImageWithPspFile(file, 0x1000));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        const UModelIndex item = firstItem(model, Types::PspFile);
        REQUIRE(item.isValid());
        CHECK(model.rowCount(item) == 0);
        CHECK(model.fullSize(item) == 0x220);
        CHECK(str(model.info(item)).find("Number of parts") == std::string::npos);
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("An entry of an AMD directory for a file of no size is a fact, and there is no item for it")
{
    const UINT32 imageAddress = 0xFFFC0000;
    for (UINT32 size = 0; size < 2; size++) {
        CAPTURE(size);
        // The PSP directory names a place of its own, and one that it shares with the BIOS directory
        std::string bytes = amdImageWithPspEntries({ pspEntry(AMD_ABL0, size, imageAddress + 0x24000),
                                                     pspEntry(AMD_ABL1, size, imageAddress + 0x25000) });
        const std::string directory = amdDirectory(
            AMD_BIOS_HEADER_SIGNATURE,
            { pspEntry(AMD_BIOS_APCB, size, imageAddress + 0x25000) + std::string(sizeof(UINT64), '\xFF') });
        bytes.replace(0x22000, directory.size(), directory);
        const UByteArray image = toBytes(bytes);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(countItems(model, Types::PspFile) == (int)size * 2);
        const std::vector<UModelIndex> skipped = itemsWithMessage(parser, PspMessages::FileWithoutSize);
        REQUIRE(skipped.size() == (size_t)(1 - size) * 2);
        if (size == 0) {
            CHECK(str(model.name(skipped[0])) == "1 - AGESA bootloader stage 0");
            CHECK(str(model.name(skipped[1])) == "1 - AMD Platform Configuration Block");
            CHECK(
                hasMessage(parser, "Skipping PSP directory regular file with no size: AGESA bootloader stage 0"));
            CHECK(hasMessage(parser, "Skipping PSP/BIOS directory regular file with no size: "));
        }
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("A compressed BIOS binary whose stream is broken is an error, and stays packed")
{
    for (int isBroken = 0; isBroken < 2; isBroken++) {
        CAPTURE(isBroken);
        std::string bytes = amdImageWithCompressedBios(0x9BFFFE0, false);
        REQUIRE(!bytes.empty());
        // The first byte of the stream names its method, which has to be Deflate
        const size_t stream = 0x23000 + sizeof(AMD_COMPRESSED_BIOS_HEADER);
        REQUIRE(bytes[stream] == '\x78');
        if (isBroken)
            bytes[stream] = '\x77';
        const UByteArray image = toBytes(bytes);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        const UModelIndex entry = firstItem(model, Types::DirectoryTableEntry);
        CHECK(itemsWithMessage(parser, PspMessages::FileUnpackFailed)
              == std::vector<UModelIndex>((size_t)isBroken, entry));
        const UModelIndex file = firstItem(model, Types::PspFile);
        REQUIRE(file.isValid());
        CHECK(model.base(file) == 0x23000);
        CHECK(countItems(model, Types::Volume, file) == 1 - isBroken);
        const std::string algorithm = isBroken ? "unknown" : "Zlib";
        CHECK(str(model.info(file)).find("Compression algorithm: " + algorithm + "\n") != std::string::npos);
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_SUITE_END();

}
