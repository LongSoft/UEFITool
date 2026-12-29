/* hp_boot_block_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the parser of HP's boot block backups.
 */

#include <algorithm>
#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../amd/amd_efs.h"
#include "../amd/amd_psp_directory.h"
#include "../../ffsparser.h"
#include "../../messages.h"
#include "../../parserinvariants.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "hp_boot_block.h"
#include "../intel/intel_fit.h"
#include "../uefi/uefi_file.h"
#include "../uefi/uefi_section.h"

namespace {

TEST_SUITE_BEGIN("hp_boot_block");

TEST_CASE("HP's signed backup of the boot block is found with the files or the volume in it")
{
    // The files follow each other without alignment, the first one has 1Bh bytes
    const std::string files =
        ffsFile(0x51, EFI_FV_FILETYPE_FREEFORM, "abc") + ffsFile(0x52, EFI_FV_FILETYPE_FREEFORM, "defgh");
    std::string damaged = files;
    damaged[1] ^= 1;
    const std::string lzma = compressedFixedFile();
    // A section with an area of the flash instead of sections: 20h other bytes, then a volume with a file
    std::string area(5, '\0');
    put(area, 0, 0x220, 4);
    area[4] = EFI_STANDARD_COMPRESSION;
    area += bytesOfHex("590000002002000000384C56D99FF7DBFE529D46852244AED1BB43A573C02D4A03B52B5E0220D1E8572944898E"
                       "4087FB1E2DBC5C390034E5F40CDD5CEA709ABC68BEDBB39F405DCF654C54789028436E7624752179EEB33F2404"
                       "81BB4D1FDF0000");
    const std::string packed = ffsFile(0x53, EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_COMPRESSION, area));
    struct Case {
        std::string block;
        bool found;
        int files;
        int volumes;
        int children;
    };
    const Case cases[] = {
        { hpBootBlock("$FVBBSIG", files, 0x1000), true, 2, 1, 3 },
        { hpBootBlock("HP BB BFR OK", files, 0x2000), true, 2, 1, 3 },
        { hpBootBlock("$FVBBSIG", lzma, 0x2000), true, 1, 2, 2 },
        { hpBootBlock("$FVBBSIG", std::string(), 0x1000), true, 0, 1, 0 },
        { hpBootBlock("$FVBBSIG", packed, 0x1000), true, 2, 2, 2 },
        { hpBootBlock("$FVBBSIG", damaged, 0x1000), false, 0, 1, 0 },
        { hpBootBlock("HP BB BFR KO", files, 0x1000), false, 0, 1, 0 },
        { std::string("HP BB BFR OK\xFF\xFF\xFF\xFF", 16) + std::string(0x1000, '\xFF'), false, 0, 1, 0 },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        TreeModel model;
        FfsParser parser(&model);
        const UByteArray image = toBytes(ffsVolume(std::vector<std::string>())
                                         + std::string(0x20, '\x11')
                                         + cases[i].block
                                         + std::string(0x40, '\x22'));
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        CHECK(countItems(model, Types::File) == cases[i].files);
        CHECK(countItems(model, Types::Volume) == cases[i].volumes);
        const UModelIndex item = firstItem(model, Types::HpBootBlock);
        REQUIRE(item.isValid() == cases[i].found);
        if (!cases[i].found)
            continue;
        const UINT8 subtype = i == 3 ? Subtypes::SignatureHpBootBlock : Subtypes::BackupHpBootBlock;
        CHECK(model.subtype(item) == subtype);
        const char* blockName = i == 3 ? "HP boot block signature" : "HP boot block backup";
        CHECK(str(model.name(item)) == blockName);
        CHECK(model.fullSize(item) == cases[i].block.size());
        CHECK(model.headerSize(item) == 0x110);
        CHECK(model.rowCount(item) == cases[i].children);
        const std::string info = str(model.info(item));
        CHECK((info.find("Marker: $FVBBSIG\nNumber: 5050505h") != std::string::npos) == (i != 1));
        CHECK((info.find("Marker: HP BB BFR OK") != std::string::npos) == (i == 1));
        CHECK(!hasMessage(parser, "Unaligned file"));
        CHECK(hasMessage(parser, "Non-UEFI data found in sections area") == (i < 2));
        // What was packed lies right below the item that held it
        CHECK(countItems(model, Types::HpBootBlock) == 1);
        if (i == 2 || i == 4) {
            const UModelIndex packedItem = i == 2 ? item : model.index(0, 0, model.index(0, 0, item));
            REQUIRE(model.rowCount(packedItem) == 2);
            CHECK(model.type(model.index(0, 0, packedItem)) == Types::Padding);
            CHECK(model.type(model.index(1, 0, packedItem)) == Types::Volume);
        }
    }
}

TEST_CASE("The state of a file in HP's backup of the boot block is read by its own erase polarity")
{
    const UByteArray image =
        toBytes(ffsVolume(std::vector<std::string>())
                + hpBootBlock("$FVBBSIG", ffsFile(0x51, EFI_FV_FILETYPE_FREEFORM, "abc"), 0x1000));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex file = firstItem(model, Types::File);
    REQUIRE(file.isValid());
    CHECK(str(model.info(file)).find("State: F8h\n") != std::string::npos);
}

TEST_CASE("The end of an AMD flash in HP's backup of the boot block shows the directories in it")
{
    // The last 4000h bytes of a 16 MB flash: a PSP directory with the addresses of a file at 2000h and of one in
    // the part that isn't there, and a BIOS directory with the flash offset of a file at 3000h
    std::string area(0x4000, '\xFF');
    std::vector<std::string> pspEntries;
    pspEntries.push_back(pspEntry(AMD_ABL0, 0x100, 0xFFFFE000));
    pspEntries.push_back(pspEntry(AMD_FW_PSP_BOOTLOADER, 0x100, 0xFFFF0000));
    const std::string pspDirectory = amdDirectory(AMD_PSP_DIRECTORY_HEADER_SIGNATURE, pspEntries);
    std::string biosEntry(24, '\0');
    biosEntry[0] = AMD_BIOS_APCB;
    put(biosEntry, 4, 0x200, 4);
    put(biosEntry, 8, 0xFFF000, 4);
    const std::string biosDirectory =
        amdDirectory(AMD_BIOS_HEADER_SIGNATURE, std::vector<std::string>(1, biosEntry), 0x20000000);
    area.replace(0, pspDirectory.size(), pspDirectory);
    area.replace(0x1000, biosDirectory.size(), biosDirectory);
    area.replace(0x2000, 0x100, std::string(0x100, '\x31'));
    area.replace(0x3000, 0x200, std::string(0x200, '\x32'));
    const std::string packed =
        bytesOfHex("5D000001000040000000000000001214066510E6C025AE5E9D78E26B3AA32D76554EEB2737BECB0D07BFC85AF3"
                   "EFD9690B5EB23C3F4A293B281DBCB077D6DE34D2807CF79217127166FD7BEE3682A49A593E89F754AC5CA024F4"
                   "0FD8A80556F26BA7287DFEA3F37AA0B6113180C3C03DB9BC480CD91DF5FC4287DE21021B707B9FFFFF95B4D780");
    const std::string guid(HP_BOOT_BLOCK_BIOS_FILE_GUID.constData(), sizeof(EFI_GUID));
    const std::string file = ffsFileWithGuid(guid, EFI_FV_FILETYPE_FREEFORM, lzmaSection(packed));
    const UByteArray image =
        toBytes(ffsVolume(std::vector<std::string>()) + hpBootBlock("$FVBBSIG", file, 0x1000));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(image).empty());
    CHECK(messageCount(parser, "") == 0);

    const UModelIndex flash = firstOfSubtype(model, Types::Image, Subtypes::AmdImage);
    REQUIRE(flash.isValid());
    CHECK(str(model.name(flash)) == "AMD image");
    CHECK(model.body(flash) == toBytes(area));
    CHECK(str(model.info(flash)).find("Flash offset: FFC000h") != std::string::npos);
    const UModelIndex section = model.parent(flash);
    CHECK(model.type(section) == Types::Section);
    CHECK(model.rowCount(section) == 1);

    // Both tables, their files and the paddings between them lie next to each other
    const struct {
        UINT8 type;
        UINT32 offset;
    } expected[] = { { Types::DirectoryTable, 0 }, { Types::Padding, 0x30 },   { Types::DirectoryTable, 0x1000 },
                     { Types::Padding, 0x1028 },   { Types::PspFile, 0x2000 }, { Types::Padding, 0x2100 },
                     { Types::PspFile, 0x3000 },   { Types::Padding, 0x3200 } };
    const int count = (int)(sizeof(expected) / sizeof(expected[0]));
    REQUIRE(model.rowCount(flash) == count);
    for (int i = 0; i < count; i++) {
        CAPTURE(i);
        CHECK(model.type(model.index(i, 0, flash)) == expected[i].type);
        CHECK(model.offset(model.index(i, 0, flash)) == expected[i].offset);
    }
    const UModelIndex table = model.index(0, 0, flash);
    CHECK(str(model.info(model.index(0, 0, table))).find("File location: FFFFE000h, offset: 2000h\n")
          != std::string::npos);
    CHECK(
        str(model.info(model.index(1, 0, table))).find("File location: FFFF0000h, not in this part of the flash\n")
        != std::string::npos);

    // In a dump of a 16 MB flash with some bytes behind it, the copy still begins at the same place of the flash
    std::string dump(0x1000010, '\xFF');
    const std::string pspTable = amdDirectory(AMD_PSP_DIRECTORY_HEADER_SIGNATURE, std::vector<std::string>());
    put(dump, AMD_EMBEDDED_FIRMWARE_OFFSET, AMD_EMBEDDED_FIRMWARE_SIGNATURE, 4);
    put(dump, AMD_EMBEDDED_FIRMWARE_OFFSET + offsetof(AMD_EMBEDDED_FIRMWARE, PSP_Directory), 0xFF021000, 4);
    dump.replace(0x21000, pspTable.size(), pspTable);
    dump.replace(0x100000, image.size(), std::string(image.constData(), image.size()));
    TreeModel dumpModel;
    FfsParser dumpParser(&dumpModel);
    REQUIRE(dumpParser.parse(toBytes(dump)) == U_SUCCESS);
    const UModelIndex dumpFile = firstOfSubtype(dumpModel, Types::File, EFI_FV_FILETYPE_FREEFORM);
    REQUIRE(dumpFile.isValid());
    const UModelIndex dumpFlash = firstOfSubtype(dumpModel, Types::Image, Subtypes::AmdImage, dumpFile);
    REQUIRE(dumpFlash.isValid());
    CHECK(str(dumpModel.info(dumpFlash)).find("Flash offset: FFC000h") != std::string::npos);
}

TEST_CASE("A packed backup of HP's boot block that can't be unpacked is an error, and stays packed")
{
    std::string changed = compressedFixedFile();
    changed[13] = '\x5A'; // The first byte of an LZMA stream, behind its header, is always 0
    const std::string streams[] = { compressedFixedFile(), changed };
    for (size_t i = 0; i < 2; i++) {
        CAPTURE(i);
        const UByteArray image =
            toBytes(ffsVolume(std::vector<std::string>()) + hpBootBlock("$FVBBSIG", streams[i], 0x1000));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        const UModelIndex block = firstItem(model, Types::HpBootBlock);
        REQUIRE(block.isValid());
        CHECK(itemsWithMessage(parser, HpMessages::BootBlockUnpackFailed) == std::vector<UModelIndex>(i, block));
        CHECK(model.compressed(block) == (i == 0));
        CHECK((model.rowCount(block) == 0) == (i == 1));
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("Only so many blocks of packed data are unpacked, and one message says that there are more")
{
    std::string blocks;
    for (int i = 0; i < MAX_UNPACKED_BLOCKS; i++)
        blocks += hpBootBlock("$FVBBSIG", compressedFixedFile(), 0x1000);
    for (size_t more = 0; more <= 2; more++) {
        CAPTURE(more);
        const UByteArray image = toBytes(ffsVolume(std::vector<std::string>()) + blocks);
        blocks += hpBootBlock("$FVBBSIG", compressedFixedFile(), 0x1000);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(countItems(model, Types::HpBootBlock) == (int)(MAX_UNPACKED_BLOCKS + more));
        std::vector<UModelIndex> packed;
        for (const UModelIndex & item : childrenOf(model, model.index(0, 0))) {
            if (model.type(item) == Types::HpBootBlock && !model.compressed(item))
                packed.push_back(item);
        }
        CHECK(packed.size() == more);
        packed.resize(std::min<size_t>(more, 1));
        CHECK(itemsWithMessage(parser, RawAreaMessages::TooMuchPackedData) == packed);
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("No more files of HP's boot block become items than an image may have")
{
    std::string files;
    for (UINT8 i = 0; i < 60; i++)
        files += ffsFile(i, EFI_FV_FILETYPE_FREEFORM, "abc");
    const std::string image = ffsVolume(std::vector<std::string>()) + hpBootBlock("$FVBBSIG", files, 0x1000);
    CHECK(itemsWithLimit(image, 20) <= 26);
    CHECK(itemsWithLimit(image, 1000) > 60);
}

TEST_SUITE_END();

}
