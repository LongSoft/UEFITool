/* amd_efs_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the embedded firmware structure of AMD flash images.
 */

#include <cstddef>
#include <cstdlib>
#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffsparser.h"
#include "../../formats/amd/amd_psp_directory.h"
#include "../../messages.h"
#include "../../parserinvariants.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "../uefi/uefi_file.h"
#include "amd_efs.h"

namespace {

TEST_SUITE_BEGIN("amd_efs");

TEST_CASE("An AMD image's entry table and first-level directories are recovery paths")
{
    const std::string bytes = amdImageWithCompressedBios(0x9BFFFE0, false);
    REQUIRE(!bytes.empty());
    const UByteArray image = toBytes(bytes);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);

    // The directories are no larger than their tables, so the tables themselves carry the records
    REQUIRE_FALSE(firstItem(model, Types::DirectoryRegion).isValid());
    const UModelIndex fet = firstOfSubtype(model, Types::DirectoryTable, Subtypes::FirmwareEntryTable);
    const UModelIndex psp = firstOfSubtype(model, Types::DirectoryTable, Subtypes::PSPDirectory);
    const UModelIndex bios = firstOfSubtype(model, Types::DirectoryTable, Subtypes::BIOSDirectory);
    REQUIRE(fet.isValid());
    REQUIRE(psp.isValid());
    REQUIRE(bios.isValid());
    CHECK(recoveryPathCount(model, fet, RecoveryPathReasons::AmdEmbeddedFirmware) == 1);
    CHECK(model.records(fet, RecordKinds::RecoveryPath).size() == 1);
    CHECK(recoveryPathCount(model, psp, RecoveryPathReasons::AmdDirectory) == 1);
    CHECK(recoveryPathCount(model, bios, RecoveryPathReasons::AmdDirectory) == 1);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("A BIOS directory missing in a backup of the structure is no error, and one in the image is")
{
    const UINT32 directoryPlace = 0x1000;
    const UINT32 missingDirectory = 0xFF118000;
    std::string directory = amdDirectory(AMD_PSP_DIRECTORY_HEADER_SIGNATURE, std::vector<std::string>());
    // With a right checksum it would be found as a directory of the image that no table names
    put(directory, offsetof(AMD_PSPBIOS_COMMON_HEADER, Checksum), 0, 4);
    std::string backup(0x2000, '\xFF');
    backup.replace(directoryPlace, directory.size(), directory);
    put(backup, 0, AMD_EMBEDDED_FIRMWARE_SIGNATURE, 4);
    put(backup, offsetof(AMD_EMBEDDED_FIRMWARE, PSP_Directory), AMD_FLASH_MAPPING_BASE + directoryPlace, 4);
    put(backup, offsetof(AMD_EMBEDDED_FIRMWARE, BIOS0_Entry), missingDirectory, 4);
    std::string image = amdImageWithPspFile(backup, (UINT32)backup.size(), AMD_EFS_BACKUP);
    image.replace(0x30000, 4, "none"); // Where the BIOS directory of the image should be
    for (int i = 0; i < 2; i++) {
        CAPTURE(i);
        if (i == 1)
            put(image, AMD_EMBEDDED_FIRMWARE_OFFSET + offsetof(AMD_EMBEDDED_FIRMWARE, BIOS1_Entry), 0xFFFF0000, 4);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(image)) == U_SUCCESS);
        CHECK(countItems(model, Types::DirectoryTable) == 4); // Two of the image and two of the backup
        CHECK_FALSE(hasMessage(parser, "BIOS0 directory table is invalid"));
        CHECK(hasMessage(parser, "BIOS1 directory table is invalid (FFFF0000h)") == (i == 1));
    }
}

TEST_CASE("An embedded firmware structure ends where xHCI firmware begins behind its first 20h bytes")
{
    std::string image = amdImageWithPspFile(std::string(0x100, 'f'), 0x100);
    const UINT32 efs = AMD_EMBEDDED_FIRMWARE_OFFSET;
    put(image, efs + 0x1C, 0, 4);
    // Read as pointers and as the generation, these bytes would lead to three directories
    const std::string xhci("\xAA\x55\x0E\x00\x06\x00\x1C\x00\x10\x00\xFD\xFF\x20\x00\xFD\xFF", 16);
    image.replace(efs + 0x20, xhci.size(), xhci);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(image)) == U_SUCCESS);
    const UModelIndex fet = firstOfSubtype(model, Types::DirectoryTable, Subtypes::FirmwareEntryTable);
    REQUIRE(fet.isValid());
    CHECK(model.fullSize(fet) == 0x20);
    CHECK(str(model.info(fet)).find("EFS generation: not present") != std::string::npos);
    CHECK(str(model.info(fet)).find("Stripped by: xHCI firmware at offset 20020h") != std::string::npos);
    CHECK_FALSE(hasMessage(parser, "directory table is invalid"));
    CHECK_FALSE(hasMessage(parser, "of a directory table"));
    CHECK(ParserInvariants(&model).verify(toBytes(image)).empty());

    // Any other bytes there are pointers
    put(image, efs + 0x20, 0xFFFD0008, 4);
    TreeModel otherModel;
    FfsParser otherParser(&otherModel);
    REQUIRE(otherParser.parse(toBytes(image)) == U_SUCCESS);
    CHECK(hasMessage(otherParser, "Invalid offset 10008h of a directory table"));
}

TEST_CASE("A 16 MB AMD image with its only structure at 820000h is one ROM, not an 8 MB bank")
{
    // The directories lie in the second half, and an APCB entry names physical address FF100000h, in the first
    std::string bytes(0x1000000, '\xFF');
    bytes.replace(0x100000, 0x1000, std::string(0x1000, 'a'));
    std::string entry(24, '\0');
    entry[0] = (char)AMD_BIOS_APCB;
    put(entry, 4, 0x1000, 4);
    put(entry, 8, 0xFF100000, 8);
    put(entry, 16, 0xFFFFFFFFFFFFFFFFULL, 8);
    const std::string pspDirectory = amdDirectory(AMD_PSP_DIRECTORY_HEADER_SIGNATURE, std::vector<std::string>());
    const std::string biosDirectory = amdDirectory(AMD_BIOS_HEADER_SIGNATURE, std::vector<std::string>(1, entry));
    bytes.replace(0xC21000, pspDirectory.size(), pspDirectory);
    bytes.replace(0xC22000, biosDirectory.size(), biosDirectory);
    const UINT32 efs = 0x820000;
    put(bytes, efs, AMD_EMBEDDED_FIRMWARE_SIGNATURE, 4);
    put(bytes, efs + offsetof(AMD_EMBEDDED_FIRMWARE, PSP_Directory), 0xFFC21000, 4);
    put(bytes, efs + offsetof(AMD_EMBEDDED_FIRMWARE, BIOS1_Entry), 0xFFC22000, 4);
    const UByteArray image = toBytes(bytes);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(countItems(model, Types::Image) == 1);
    const UModelIndex apcb = itemNamed(model, UString("AMD Platform Configuration Block"));
    REQUIRE(apcb.isValid());
    CHECK(model.base(apcb) == 0x100000);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("A backup of the structure that ends before its first directory pointer is an error")
{
    // The pointer takes four bytes from 10h on. A file without room for the fields in front of it isn't a backup
    for (UINT32 size = 0x0F; size <= 0x14; size++) {
        CAPTURE(size);
        std::string backup(size, '\xFF');
        put(backup, 0, AMD_EMBEDDED_FIRMWARE_SIGNATURE, 4);
        const UByteArray image = toBytes(amdImageWithPspFile(backup, size, AMD_EFS_BACKUP));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        const UModelIndex file = firstItem(model, Types::PspFile);
        REQUIRE(file.isValid());
        CHECK(model.fullSize(file) == size);
        const bool isCut = size >= 0x10 && size < 0x14;
        CHECK(itemsWithMessage(parser, AmdImageMessages::EmbeddedFirmwareTooSmall)
              == std::vector<UModelIndex>((size_t)isCut, file));
        CHECK((model.rowCount(file) == 0) == (size < 0x14));
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("A backup of the structure in a volume has items for all of its bytes")
{
    const UINT32 directoryPlace = 0x1000;
    std::string directory = amdDirectory(AMD_PSP_DIRECTORY_HEADER_SIGNATURE, std::vector<std::string>());
    // With a right checksum it would be found as a directory of the image that no table names
    put(directory, offsetof(AMD_PSPBIOS_COMMON_HEADER, Checksum), 0, 4);
    std::string backup(0x2000, '\xFF');
    backup.replace(directoryPlace, directory.size(), directory);
    put(backup, 0, AMD_EMBEDDED_FIRMWARE_SIGNATURE, 4);
    put(backup, offsetof(AMD_EMBEDDED_FIRMWARE, PSP_Directory), AMD_FLASH_MAPPING_BASE + directoryPlace, 4);
    // In a file of the volume, and at the end of its free space
    const std::string file = ffsFile(0x53, EFI_FV_FILETYPE_RAW, std::string(0xFA0, 'x') + backup);
    std::string freeSpace = ffsVolume(std::vector<std::string>(), 0x1000 + backup.size());
    freeSpace.replace(0x1000, backup.size(), backup);
    const std::string volumes[] = { ffsVolume(std::vector<std::string>(1, file)), freeSpace };
    for (size_t i = 0; i < sizeof(volumes) / sizeof(volumes[0]); i++) {
        CAPTURE(i);
        std::string bytes = amdImageWithPspFile(backup, (UINT32)backup.size(), AMD_EFS_BACKUP);
        bytes.replace(0x23000, volumes[i].size(), volumes[i]);
        const UByteArray image = toBytes(bytes);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        REQUIRE(countItems(model, Types::Volume) == 1);
        const UModelIndex pspFile = firstItem(model, Types::PspFile);
        REQUIRE(pspFile.isValid());
        CHECK(model.base(pspFile) == 0x24000);
        const UModelIndex copy = model.index(0, 0, pspFile);
        CHECK(model.type(copy) == Types::Image);
        CHECK(model.rowCount(copy) == 4); // The two tables, and a padding behind each
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("A structure whose directories lie behind the end of its bank is an error, and stays padding")
{
    // The structure at 30000h belongs to a ROM from 10000h on, which ends the one from 0 on. The structure at
    // 1000h of that one names a directory at 32000h, which only an image without the second ROM has in one bank
    const std::string directory = amdDirectory(AMD_PSP_DIRECTORY_HEADER_SIGNATURE, std::vector<std::string>());
    for (int banks = 1; banks <= 2; banks++) {
        CAPTURE(banks);
        std::string bytes(0x50000, '\xFF');
        bytes.replace(0x32000, directory.size(), directory);
        put(bytes, 0x1000, AMD_EMBEDDED_FIRMWARE_SIGNATURE, 4);
        put(bytes, 0x1000 + offsetof(AMD_EMBEDDED_FIRMWARE, PSP_Directory), 0xFFF80000 + 0x32000, 4);
        if (banks == 2) {
            put(bytes, 0x30000, AMD_EMBEDDED_FIRMWARE_SIGNATURE, 4);
            put(bytes, 0x30000 + offsetof(AMD_EMBEDDED_FIRMWARE, PSP_Directory), 0xFFFC0000 + 0x22000, 4);
        }
        const UByteArray image = toBytes(bytes);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(countItems(model, Types::DirectoryTable) == 2);
        const std::vector<UModelIndex> notParsed =
            itemsWithMessage(parser, AmdImageMessages::EmbeddedFirmwareIncomplete);
        REQUIRE(notParsed.size() == (size_t)(banks - 1));
        const UModelIndex structure = model.findByBase(0x1000);
        CHECK((model.type(structure) == Types::DirectoryTable) == (banks == 1));
        if (banks == 2) {
            CHECK(str(model.name(notParsed[0])) == "Bank 0");
            CHECK(hasMessage(parser, "structure at offset 1000h was not fully parsed (bank 0)"));
            CHECK(model.type(structure) == Types::Padding);
        }
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_SUITE_END();

}
