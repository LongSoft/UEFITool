/* uefi_pe_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the parsers of PE32 and TE images.
 */

#include <cstddef>
#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffsparser.h"
#include "../../parserinvariants.h"
#include "../../records.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "uefi_file.h"
#include "uefi_pe.h"
#include "uefi_section.h"

namespace {

TEST_SUITE_BEGIN("uefi_pe");

// Scrambles a PE image the way some vendors hide one: the DOS signature is erased, then each byte is inverted and
// its nibbles are swapped, except for 33h, 55h, AAh and CCh, which stay as they are
static std::string scrambledPe(std::string pe)
{
    pe.replace(0, 2, 2, '\0');
    for (size_t i = 0; i < pe.size(); i++) {
        const UINT8 byte = (UINT8)pe[i];
        if (byte != 0x33 && byte != 0x55 && byte != 0xAA && byte != 0xCC)
            pe[i] = (char)(UINT8)(0xFF - ((byte >> 4) | (byte << 4)));
    }
    return pe;
}

// A legacy option ROM of 400h bytes: 55 AA, its size in 512-byte blocks, and with pcir a PCI data structure at
// 40h for a network controller, vendor 10ECh and device 8125h
static std::string legacyOptionRom(const bool pcir)
{
    std::string rom(0x400, '\0');
    rom[0] = 0x55;
    rom[1] = (char)0xAA;
    rom[2] = 2;
    if (pcir) {
        put(rom, 0x18, 0x40, 2);
        rom.replace(0x40, 4, "PCIR");
        put(rom, 0x44, 0x10EC, 2);
        put(rom, 0x46, 0x8125, 2);
        rom[0x4F] = 2;
    }
    return rom;
}

TEST_CASE("A scrambled PE image shows the headers it has once unscrambled")
{
    // The image base holds all four byte values that stay as they are
    const std::string pe = pe32Section(0x3355AACC, 0x0102, 0x10).substr(4);
    const std::string body = scrambledPe(pe);
    REQUIRE(body.substr(0, 2) == "\xFF\xFF");
    std::vector<std::string> files(1,
                                   ffsFile(0x41, EFI_FV_FILETYPE_APPLICATION, ffsSection(EFI_SECTION_PE32, body)));
    const UByteArray image = toBytes(ffsVolume(files));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex section = firstItem(model, Types::Section);
    REQUIRE(section.isValid());
    const std::string info = str(model.info(section));
    CHECK(info.find("Scrambled: Yes, bytes inverted and their nibbles swapped\n"
                    "  Bytes left as they are: 33h, 55h, AAh, CCh\n"
                    "DOS signature: 0000h, erased\nPE signature: 00004550h\nMachine type: x86\n")
          != std::string::npos);
    CHECK(info.find("Characteristics: 0102h") != std::string::npos);
    CHECK(info.find("Image base: 3355AACCh") != std::string::npos);
    CHECK_FALSE(hasMessage(parser, "invalid DOS signature"));
    // The item keeps the bytes of the image, and nothing says it can be rebased, which would break them
    CHECK(model.body(section) == toBytes(body));
    CHECK(model.records(section, RecordKinds::Pe32ImageSection).empty());
    CHECK(model.records(section, RecordKinds::ImageRelocations).empty());
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("A PE32 section is scrambled only if its header leads to a PE signature in it")
{
    const std::string pe = pe32Section(0, 0x0102, 0x10).substr(4);
    std::string otherSignature = pe;
    put(otherSignature, 0x40, EFI_IMAGE_PE_SIGNATURE + 1, 4);
    std::string outside = pe;
    put(outside, offsetof(EFI_IMAGE_DOS_HEADER, e_lfanew), 0xFFFFFFFE, 4);
    const std::string bodies[] = { scrambledPe(otherSignature), scrambledPe(outside),
                                   scrambledPe(pe).substr(0, 0x42) };
    for (size_t i = 0; i < sizeof(bodies) / sizeof(bodies[0]); i++) {
        CAPTURE(i);
        std::vector<std::string> files(
            1, ffsFile(0x41, EFI_FV_FILETYPE_APPLICATION, ffsSection(EFI_SECTION_PE32, bodies[i])));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(ffsVolume(files))) == U_SUCCESS);
        const UModelIndex section = firstItem(model, Types::Section);
        REQUIRE(section.isValid());
        CHECK(hasMessage(parser, "PE32 image with invalid DOS signature"));
        CHECK(str(model.info(section)).find("DOS signature: FFFFh, invalid") != std::string::npos);
        CHECK(str(model.info(section)).find("Scrambled") == std::string::npos);
    }
}

TEST_CASE("A PE32 section holding a legacy option ROM says so, with the ROM's size and PCI IDs")
{
    std::vector<std::string> files(
        1, ffsFile(0x41, EFI_FV_FILETYPE_DRIVER, ffsSection(EFI_SECTION_PE32, legacyOptionRom(true))));
    const UByteArray image = toBytes(ffsVolume(files));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex section = firstItem(model, Types::Section);
    REQUIRE(section.isValid());
    CHECK(model.text(section) == UString("Legacy option ROM"));
    CHECK(str(model.info(section))
              .find("DOS signature: AA55h, a legacy option ROM's\nOption ROM size: 02h (400h bytes)\n"
                    "PCI data structure offset: 40h\nVendor ID: 10ECh\nDevice ID: 8125h\nClass code: 020000h")
          != std::string::npos);
    CHECK(hasMessage(parser, "PE32 image section holds a legacy option ROM"));
    CHECK_FALSE(hasMessage(parser, "invalid DOS signature"));
    CHECK(ParserInvariants(&model).verify(image).empty());

    // Without a PCI data structure only the size is known, here more than the section holds
    std::vector<std::string> shortFiles(
        1,
        ffsFile(0x41, EFI_FV_FILETYPE_DRIVER,
                ffsSection(EFI_SECTION_PE32, legacyOptionRom(false).substr(0, 0x100))));
    TreeModel shortModel;
    FfsParser shortParser(&shortModel);
    REQUIRE(shortParser.parse(toBytes(ffsVolume(shortFiles))) == U_SUCCESS);
    const std::string shortInfo = str(shortModel.info(firstItem(shortModel, Types::Section)));
    CHECK(shortInfo.find("Option ROM size: 02h (400h bytes)\n  more than the section holds") != std::string::npos);
    CHECK(shortInfo.find("Vendor ID") == std::string::npos);
}

TEST_CASE("The relocation directory of a TE image tells none to apply from stripped ones")
{
    const struct {
        const char* name;
        UINT32 address;
        UINT32 size;
        UINT8 relocations;
    } cases[] = {
        { "relocations", 0x1F8, 0x10, ImageRelocations::Present },
        { "none to apply", 0x1F8, 0, ImageRelocations::None },
        { "stripped", 0, 0, ImageRelocations::Stripped },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(cases[i].name);
        const std::string te = teSection(0, 0x1C0, cases[i].size, cases[i].address);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(topVolume({ ffsFile(0x61, EFI_FV_FILETYPE_FREEFORM, te) }))) == U_SUCCESS);
        const UModelIndex section = firstItem(model, Types::Section);
        IMAGE_RELOCATIONS_RECORD relocationsRecord = { };
        REQUIRE(model.record(section, relocationsRecord));
        CHECK(relocationsRecord.relocations == cases[i].relocations);
        const bool present = cases[i].relocations == ImageRelocations::Present;
        CHECK((str(model.info(section)).find("Link address: 0h, no relocations") == std::string::npos) == present);
        CHECK(hasMessage(parser, "TE image is linked at 0, but has relocations") == present);
    }
}

TEST_CASE("A PE32 image with a broken PE or optional header shows what was read before it")
{
    const std::string pe = pe32Section(0x10000, 0x0102, 0x10).substr(4);
    const size_t peSignature = 0x40;
    const size_t optionalHeader = peSignature + sizeof(UINT32) + sizeof(EFI_IMAGE_FILE_HEADER);
    std::string otherSignature = pe;
    put(otherSignature, peSignature, 0x12345678, 4);
    const std::string shortOptionalHeader = pe.substr(0, optionalHeader + sizeof(EFI_IMAGE_OPTIONAL_HEADER32) - 1);
    std::string unknownLayout = pe;
    put(unknownLayout, optionalHeader + offsetof(EFI_IMAGE_OPTIONAL_HEADER32, Magic), 0x0107, 2);
    struct Case {
        std::string body;
        const char* message;
        const char* info;
    };
    const Case cases[] = {
        { otherSignature, "PE32 image with invalid PE signature", "\nPE signature: 12345678h, invalid" },
        { shortOptionalHeader, "PE32 image with invalid PE optional header",
          "\nDOS signature: 5A4Dh\nPE signature: 00004550h\nMachine type: x86\nNumber of sections: 0\n"
          "Characteristics: 0102h\nPE optional header: invalid" },
        { unknownLayout, "PE32 image with invalid optional PE header signature",
          "\nCharacteristics: 0102h\nOptional header signature: 0107h, unknown" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::vector<std::string> files(
            1, ffsFile(0x41, EFI_FV_FILETYPE_APPLICATION, ffsSection(EFI_SECTION_PE32, cases[i].body)));
        const UByteArray image = toBytes(ffsVolume(files));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        const UModelIndex section = firstItem(model, Types::Section);
        REQUIRE(section.isValid());
        CHECK(hasMessage(parser, cases[i].message));
        const std::string info = str(model.info(section));
        CHECK(info.find(cases[i].info) != std::string::npos);
        // Without a known layout of the optional header nothing of it is shown, and nothing says where the image
        // may go
        CHECK(info.find("Subsystem") == std::string::npos);
        CHECK(model.records(section, RecordKinds::Pe32ImageSection).empty());
        CHECK(model.records(section, RecordKinds::ImageRelocations).empty());
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_SUITE_END();

}
