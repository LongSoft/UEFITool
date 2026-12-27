/* hp_rom_layout_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the parser of HP's ROM layout table.
 */

#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffsparser.h"
#include "../../parserinvariants.h"
#include "../../records.h"
#include "../../resolver.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "../uefi/uefi_file.h"
#include "hp_rom_layout.h"

namespace {

TEST_SUITE_BEGIN("hp_rom_layout");

TEST_CASE("HP's ROM layout table shows its entries, whose addresses are references to the regions they name")
{
    // A data file at 48h with its body at 60h, then the layout file at 70h with the table in its body at 88h:
    // one entry names the data file's body, one an address below the image
    std::vector<std::string> files;
    files.push_back(ffsFile(0x41, EFI_FV_FILETYPE_RAW, std::string(16, 'x')));
    files.push_back(hpLayoutFile(hpLayoutEntry(0x05, topAddress(0x10000, 0x60), 0x10)
                                 + hpLayoutEntry(0x12, 0xFF000000, 0x1000)
                                 + std::string(16, '\0')));
    const UByteArray image = toBytes(topVolume(files));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex volume = firstItem(model, Types::Volume);
    const UModelIndex dataFile = model.index(0, 0, volume);
    const UModelIndex layoutFile = model.index(1, 0, volume);
    CHECK(str(model.text(layoutFile)) == "HP ROM layout");
    REQUIRE(model.rowCount(layoutFile) == 1);
    const UModelIndex table = model.index(0, 0, layoutFile);
    CHECK(model.type(table) == Types::HpRomLayout);
    CHECK(str(model.name(table)) == "HP ROM layout table");
    CHECK(model.header(table) == toBytes(std::string("$HPROMLAYOUTDXE", 16)));
    CHECK(model.bodySize(table) == 0x20);
    CHECK(model.tail(table) == toBytes(std::string(16, '\0')));
    CHECK(str(model.info(table)).find("Entry count: 2") != std::string::npos);

    REQUIRE(model.rowCount(table) == 2);
    const UModelIndex first = model.index(0, 0, table);
    CHECK(model.type(first) == Types::HpRomLayoutEntry);
    CHECK(str(model.name(first)) == "Type 05h");
    CHECK(model.header(first).size() == 16);
    CHECK(str(model.info(first)).find("Type: 05h\nAddress: FFFF0060h\nSize: 10h (16)\nReserved: 00000000h")
          != std::string::npos);

    // The addresses resolve once the image's place in the address space is known
    const std::vector<REFERENCE_RECORD> references = referencesOf(model, first);
    REQUIRE(references.size() == 1);
    CHECK(references[0].field == 4);
    CHECK(references[0].width == 4);
    CHECK(references[0].encoding == ReferenceEncodings::PhysicalAddress);
    CHECK(references[0].value == topAddress(0x10000, 0x60));
    CHECK(references[0].notFound == 0);
    ReferenceTarget target;
    REQUIRE(resolveReference(&model, first, references[0], target));
    CHECK(target.item == dataFile);
    CHECK(target.offset == 0x18);
    const std::vector<REFERENCE_RECORD> outside = referencesOf(model, model.index(1, 0, table));
    REQUIRE(outside.size() == 1);
    CHECK(outside[0].notFound != 0);
    CHECK_FALSE(hasMessage(parser, "HP ROM layout"));
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("The entries of HP's ROM layout are named after what their type leads to, where that is known")
{
    std::vector<std::string> files;
    files.push_back(hpLayoutFile(hpLayoutEntry(0x01, 0xFF000000, 0x1000)
                                 + hpLayoutEntry(0x04, 0xFF001000, 0x1000)
                                 + hpLayoutEntry(0x21, 0xFF002000, 0x1000)
                                 + hpLayoutEntry(0x2F, 0xFF003000, 0x1000)
                                 + std::string(16, '\0')));
    const UByteArray image = toBytes(topVolume(files));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex table = firstItem(model, Types::HpRomLayout);
    REQUIRE(model.rowCount(table) == 4);
    const struct {
        const char* name;
        const char* type;
    } expected[] = {
        { "Main volume", "Type: 01h (Main volume)\n" },
        { "First boot block", "Type: 04h (First boot block)\n" },
        { "First PD firmware", "Type: 21h (First PD firmware)\n" },
        { "Type 2Fh", "Type: 2Fh\n" },
    };
    for (int i = 0; i < 4; i++) {
        CAPTURE(i);
        const UModelIndex entry = model.index(i, 0, table);
        CHECK(str(model.name(entry)) == expected[i].name);
        CHECK(str(model.info(entry)).find(expected[i].type) != std::string::npos);
    }
}

TEST_CASE("HP's ROM layout counts from the end of the BIOS region if only the IBB loader has addresses")
{
    // The BIOS region from 1000h on is a volume with the table, then a boot partition with the loader
    std::vector<std::string> files;
    files.push_back(ffsFile(0x41, EFI_FV_FILETYPE_RAW, std::string(16, 'x')));
    files.push_back(hpLayoutFile(
        hpLayoutEntry(0x05, 0xFFFF9060, 0x10) + hpLayoutEntry(0x12, 0xFFFF8FFF, 0x1000) + std::string(16, '\0')));
    std::vector<std::vector<UINT16>> regions;
    regions.push_back(region(0, 0, 0));
    regions.push_back(region(1, 1, 7));
    const UByteArray image = toBytes(intelDescriptor(regions)
                                     + ffsVolume(files, 0x1000)
                                     + splitBootPartition(bootPartition(std::vector<std::string>(1, "IBBL")), 0));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(image).empty());
    REQUIRE(parser.getIndexesAddressDiffs().size() == 1);
    const UModelIndex table = firstItem(model, Types::HpRomLayout);
    REQUIRE(model.rowCount(table) == 2);
    const UModelIndex first = model.index(0, 0, table);
    const std::vector<REFERENCE_RECORD> references = referencesOf(model, first);
    REQUIRE(references.size() == 1);
    CHECK(references[0].encoding == ReferenceEncodings::BiosRegionAddress);
    CHECK(references[0].value == 0xFFFF9060);
    CHECK(references[0].notFound == 0);
    ReferenceTarget target;
    REQUIRE(resolveReference(&model, first, references[0], target));
    CHECK(model.type(target.item) == Types::File);
    CHECK(model.base(target.item) == 0x1048);
    CHECK(target.offset == 0x18);
    // One byte before the region
    const std::vector<REFERENCE_RECORD> outside = referencesOf(model, model.index(1, 0, table));
    REQUIRE(outside.size() == 1);
    CHECK(outside[0].notFound != 0);
}

TEST_CASE("An HP ROM layout table without a zero entry ends with its last whole entry, and says so")
{
    std::vector<std::string> files;
    files.push_back(hpLayoutFile(hpLayoutEntry(0x05, 0xFFFF0060, 0x10) + std::string(8, 'z')));
    const UByteArray image = toBytes(topVolume(files));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex layoutFile = model.index(0, 0, firstItem(model, Types::Volume));
    REQUIRE(model.rowCount(layoutFile) == 2);
    const UModelIndex table = model.index(0, 0, layoutFile);
    CHECK(model.bodySize(table) == 0x10);
    CHECK(model.tail(table).isEmpty());
    CHECK(model.rowCount(table) == 1);
    CHECK(model.type(model.index(1, 0, layoutFile)) == Types::Padding);
    CHECK(hasMessage(parser, "HP ROM layout table has no zero entry at its end"));
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("In an AMD image, HP's ROM layout addresses are those the PSP reads the flash at")
{
    // A 256 KB AMD image at FFFC0000h with its PSP directory at 21000h, and a volume at 30000h holding the layout
    // file, whose entry names the directory. The image has no VTF, so no address mapping
    std::string bytes(0x40000, '\xFF');
    placeAmdDirectories(bytes, std::vector<std::string>());
    const std::string volume = ffsVolume(std::vector<std::string>(
        1, hpLayoutFile(hpLayoutEntry(0x05, 0xFFFE1000, 0x1000) + std::string(16, '\0'))));
    bytes.replace(0x30000, volume.size(), volume);
    const UByteArray image = toBytes(bytes);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex layoutFile = firstItem(model, Types::File);
    REQUIRE(model.rowCount(layoutFile) == 1);
    const UModelIndex entry = model.index(0, 0, model.index(0, 0, layoutFile));
    const std::vector<REFERENCE_RECORD> references = referencesOf(model, entry);
    REQUIRE(references.size() == 1);
    CHECK(str(model.name(entry)) == "First PSP data"); // Other images have a volume there
    CHECK(references[0].encoding == ReferenceEncodings::AmdPhysicalAddress);
    CHECK(references[0].value == 0xFFFE1000);
    CHECK(references[0].notFound == 0);
    ReferenceTarget target;
    REQUIRE(resolveReference(&model, entry, references[0], target));
    CHECK(model.base(target.item) + target.offset == 0x21000);
    CHECK(model.type(target.item) == Types::DirectoryTable);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("The directories of an AMD structure are parsed in the copy HP's ROM layout names of their region")
{
    const UByteArray image = toBytes(amdImageWithHpCopy(0x2000));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    REQUIRE(directoryTableAt(model, 0x21000).isValid());
    const UModelIndex pspCopy = directoryTableAt(model, 0x24000);
    const UModelIndex biosCopy = directoryTableAt(model, 0x25000);
    REQUIRE(pspCopy.isValid());
    REQUIRE(biosCopy.isValid());
    CHECK(str(model.text(pspCopy)) == "Copy of FET PSP");
    CHECK(str(model.text(biosCopy)) == "Copy of FET BIOS1");
    CHECK(hasMessage(parser, "Copy of the PSP directory table at offset 21000h at offset 24000h"));
    CHECK_FALSE(hasMessage(parser, "checksum is invalid"));
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("A file of the HP ROM layout GUID without the table's signature is parsed as other raw files are")
{
    std::vector<std::string> files;
    files.push_back(hpLayoutFile(hpLayoutEntry(0x05, 0xFFFF0060, 0x10), "$HPROMLAYOUTPEI"));
    const UByteArray image = toBytes(topVolume(files));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex layoutFile = model.index(0, 0, firstItem(model, Types::Volume));
    CHECK(model.text(layoutFile).isEmpty());
    CHECK(countItems(model, Types::HpRomLayout) == 0);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("An HP ROM layout with far too many entries isn't one")
{
    for (UINT32 i = 0; i < 2; i++) {
        CAPTURE(i);
        std::string entries;
        for (UINT32 entry = 0; entry < HP_ROM_LAYOUT_MAX_ENTRIES + i; entry++)
            entries += hpLayoutEntry(0x05, 0xFFFF0060, 0x10);
        const UByteArray table = toBytes(std::string(HP_ROM_LAYOUT_SIGNATURE, HP_ROM_LAYOUT_SIGNATURE_SIZE)
                                         + entries
                                         + std::string(sizeof(HP_ROM_LAYOUT_ENTRY), '\0'));
        std::vector<HP_ROM_LAYOUT_ENTRY> found;
        bool terminated = false;
        CHECK(readHpRomLayout(table, 0, (UINT32)table.size(), found, terminated) == (i == 0));
        CHECK(terminated);
    }
}

TEST_SUITE_END();

}
