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
#include "../../messages.h"
#include "../../parsercontext.h"
#include "../../parserinvariants.h"
#include "../../rawarea.h"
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

TEST_CASE("Other data in a PE32 section is an error in a file for a program, and a warning in one for data")
{
    const std::pair<UINT8, int> cases[] = {
        std::make_pair((UINT8)EFI_FV_FILETYPE_FREEFORM, (int)MessageLevels::Warning),
        std::make_pair((UINT8)EFI_FV_FILETYPE_DRIVER, (int)MessageLevels::Error),
        std::make_pair((UINT8)EFI_FV_FILETYPE_SECURITY_CORE, (int)MessageLevels::Error),
    };
    for (const std::pair<UINT8, int> & file : cases) {
        CAPTURE(file.first);
        const std::string section = ffsSection(EFI_SECTION_PE32, std::string(0x100, 'd'));
        const std::vector<std::string> files(1, ffsFile(0x41, file.first, section));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(ffsVolume(files))) == U_SUCCESS);
        CHECK(messageLevel(parser, "PE32 image with invalid DOS signature") == file.second);
        const UModelIndex index = firstItem(model, Types::Section);
        REQUIRE(index.isValid());
        CHECK(str(model.info(index)).find("DOS signature: 6464h, invalid") != std::string::npos);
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
    // Each of the headers in turn is cut by a byte
    const std::string shortDosHeader = pe.substr(0, sizeof(EFI_IMAGE_DOS_HEADER) - 1);
    const std::string shortSignature = pe.substr(0, peSignature + sizeof(UINT32) - 1);
    const std::string shortFileHeader = pe.substr(0, optionalHeader - 1);
    struct Case {
        std::string body;
        UINT32 number;
        const char* message;
        const char* info;
    };
    const Case cases[] = {
        { shortDosHeader, PeMessages::SmallerThanDosHeader, "Section body size is smaller than DOS header size",
          "Type: 10h" },
        { shortSignature, PeMessages::DosHeaderInvalid, "PE32 image with invalid DOS header",
          "\nDOS header: invalid" },
        { shortFileHeader, PeMessages::PeHeaderInvalid, "PE32 image with invalid PE header",
          "\nPE header: invalid" },
        { otherSignature, PeMessages::PeSignatureInvalid, "PE32 image with invalid PE signature",
          "\nPE signature: 12345678h, invalid" },
        { shortOptionalHeader, PeMessages::OptionalHeaderInvalid, "PE32 image with invalid PE optional header",
          "\nDOS signature: 5A4Dh\nPE signature: 00004550h\nMachine type: x86\nNumber of sections: 0\n"
          "Characteristics: 0102h\nPE optional header: invalid" },
        { unknownLayout, PeMessages::OptionalHeaderSignatureInvalid,
          "PE32 image with invalid optional PE header signature",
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
        CHECK(itemsWithMessage(parser, cases[i].number) == std::vector<UModelIndex>(1, section));
        CHECK(model.body(section) == toBytes(cases[i].body));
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

TEST_CASE("A TE image without a whole header or with another signature is an error")
{
    const std::string te = teSection(0, 0x28, 0).substr(sizeof(EFI_COMMON_SECTION_HEADER));
    std::string otherSignature = te;
    put(otherSignature, 0, 0x5A57, 2);
    const struct {
        std::string body;
        UINT32 number; // Of the message, or 0
        const char* info;
    } cases[] = {
        { te.substr(0, sizeof(EFI_IMAGE_TE_HEADER) - 1), PeMessages::SmallerThanTeHeader, "Type: 12h" },
        { te.substr(0, sizeof(EFI_IMAGE_TE_HEADER)), 0, "\nSignature: 5A56h\n" },
        { te, 0, "\nSignature: 5A56h\n" },
        { otherSignature, PeMessages::TeSignatureInvalid, "\nSignature: 5A57h, invalid" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const UByteArray image = toBytes(
            ffsVolume({ ffsFile(0x41, EFI_FV_FILETYPE_PEIM, ffsSection(EFI_SECTION_TE, cases[i].body)) }, 0x1000));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        const UModelIndex section = firstItem(model, Types::Section);
        const size_t messages = cases[i].number == 0 ? 0 : 1;
        CHECK(itemsWithMessage(parser, cases[i].number) == std::vector<UModelIndex>(messages, section));
        CHECK(parser.getMessages().size() == messages);
        const std::string info = str(model.info(section));
        CHECK(info.find(cases[i].info) != std::string::npos);
        CHECK((info.find("Machine type: ") != std::string::npos) == (messages == 0));
        CHECK(model.body(section) == toBytes(cases[i].body));
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("A PE32 or TE image that is cut short is an error")
{
    const std::string images[] = { peWithSection(std::string(0x100, 'd')),
                                   teWithSection(std::string(0x100, 'd')) };
    const UINT8 types[] = { EFI_SECTION_PE32, EFI_SECTION_TE };
    for (size_t i = 0; i < 2; i++) {
        const size_t headers = images[i].size() - 0x110; // The section has 10h bytes of code in front of the data
        // Whole, with more behind it, without a byte, without its section and with half of its section table
        const size_t sizes[] = { images[i].size(), images[i].size() + 8, images[i].size() - 1, headers,
                                 headers - sizeof(EFI_IMAGE_SECTION_HEADER) / 2 };
        for (size_t k = 0; k < 5; k++) {
            CAPTURE(i);
            CAPTURE(k);
            std::string body = images[i];
            body.resize(sizes[k], '\0');
            const std::string file = ffsFile(0x41, EFI_FV_FILETYPE_APPLICATION, ffsSection(types[i], body));
            const UByteArray image = toBytes(ffsVolume({ file }, 0x1000));
            TreeModel model;
            FfsParser parser(&model);
            REQUIRE(parser.parse(image) == U_SUCCESS);
            const UModelIndex section = firstItem(model, Types::Section);
            const size_t messages = k < 2 ? 0 : 1;
            CHECK(itemsWithMessage(parser, PeMessages::ImageCutShort)
                  == std::vector<UModelIndex>(messages, section));
            CHECK(parser.getMessages().size() == messages);
            CHECK(str(model.info(section)).find("Machine type: ") != std::string::npos);
            CHECK(ParserInvariants(&model).verify(image).empty());
        }
    }
    const std::string cut = images[0].substr(0, images[0].size() - 0x20);
    const std::string file = ffsFile(0x41, EFI_FV_FILETYPE_APPLICATION, ffsSection(EFI_SECTION_PE32, cut));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(ffsVolume({ file }, 0x1000))) == U_SUCCESS);
    CHECK(hasMessage(parser,
                     str(usprintf("Image size %Xh is cut short by 20h bytes at the end of the section",
                                  (UINT32)images[0].size()))
                         .c_str()));
}

// A parsed volume with one raw file that holds these data, or with a raw section that does
struct Holder {
    TreeModel model;
    UModelIndex index;
    std::vector<Message> messages;

    Holder(const std::string & data, const bool isFile)
    {
        const UByteArray image = toBytes(volumeWithRawData(data, isFile));
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        messages = parser.getMessages();
        const UModelIndex file = firstItem(model, Types::File);
        index = file;
        if (!isFile)
            index = model.index(0, 0, file);
        REQUIRE(index.isValid());
    }
    bool showsHeaders(const UModelIndex & item) const
    {
        return str(model.info(item)).find("Machine type: ") != std::string::npos;
    }
};

TEST_CASE("An image that a raw file or section holds is an item, with padding for what is behind it")
{
    const std::string images[] = { peWithSection(), teWithSection() };
    // An update that the parser would find elsewhere is no item there
    const std::string behind[] = { "", std::string(1, 'x'), std::string(0x20, '\xFF') + "data",
                                   microcodeUpdate(0x3D0, 0x400) };
    for (int i = 0; i < 16; i++) {
        const bool isTe = i % 2 != 0;
        const bool isFile = i / 2 % 2 != 0;
        const std::string & rest = behind[i / 4];
        CAPTURE(isTe);
        CAPTURE(isFile);
        CAPTURE(rest);
        const Holder holder(images[i % 2] + rest, isFile);
        const TreeModel & model = holder.model;
        CHECK(holder.messages.empty());
        const int items = rest.empty() ? 1 : 2;
        REQUIRE(model.rowCount(holder.index) == items);
        const UModelIndex image = model.index(0, 0, holder.index);
        CHECK(model.type(image) == Types::ExecutableImage);
        const UINT8 subtype = isTe ? Subtypes::TeExecutableImage : Subtypes::Pe32ExecutableImage;
        CHECK(model.subtype(image) == subtype);
        CHECK(model.header(image).isEmpty());
        CHECK(model.body(image) == toBytes(images[i % 2]));
        CHECK(model.rowCount(image) == 0);
        if (!rest.empty()) {
            CHECK(model.type(model.index(1, 0, holder.index)) == Types::Padding);
            CHECK(model.body(model.index(1, 0, holder.index)) == toBytes(rest));
        }

        // What is known about the image is said once, where it is
        const UINT16 kind = isTe ? RecordKinds::TeImageSection : RecordKinds::Pe32ImageSection;
        CHECK(model.records(image, kind).size() == 1);
        CHECK(model.records(image, RecordKinds::ImageRelocations).size() == 1);
        CHECK(model.records(holder.index, kind).empty());
        CHECK(model.records(holder.index, RecordKinds::ImageRelocations).empty());
        CHECK(holder.showsHeaders(image));
        CHECK_FALSE(holder.showsHeaders(holder.index));
        CHECK(str(model.text(holder.index)).empty());
        if (!isFile)
            CHECK(str(model.name(holder.index)) == "Raw section");
    }
}

TEST_CASE("An image without a known end in its raw file or section stays the data of that")
{
    const std::string pe = peWithSection();
    const std::string te = teWithSection();
    const struct {
        std::string data;
        bool isTe;
    } cases[] = {
        { pe.substr(0, pe.size() - 1), false },
        { pe32Section(0, 0x0102, 0x10).substr(4), false }, // Has no sections
        { te.substr(0, te.size() - 1), true },
        { teSection(0, 0x28, 0).substr(4), true },
    };
    for (size_t i = 0; i < 2 * sizeof(cases) / sizeof(cases[0]); i++) {
        const bool isFile = i % 2 != 0;
        const bool isTe = cases[i / 2].isTe;
        CAPTURE(i);
        const Holder holder(cases[i / 2].data, isFile);
        const TreeModel & model = holder.model;
        CHECK(model.rowCount(holder.index) == 0);
        const UINT16 kind = isTe ? RecordKinds::TeImageSection : RecordKinds::Pe32ImageSection;
        CHECK(model.records(holder.index, kind).size() == 1);
        CHECK(holder.showsHeaders(holder.index));
        const std::string name = isTe ? "TE image" : "PE32 image";
        if (isFile)
            CHECK(str(model.text(holder.index)) == name);
        else
            CHECK(str(model.name(holder.index)) == "Raw section with " + name);
    }
}

TEST_CASE("Only an image at the start of the data becomes an item")
{
    const std::string images[] = { peWithSection(), teWithSection() };
    for (int i = 0; i < 4; i++) {
        CAPTURE(i);
        const bool isFile = i / 2 != 0;
        const Holder behindData("x" + images[i % 2], isFile);
        CHECK(countItems(behindData.model, Types::ExecutableImage) == 0);
    }
}

TEST_CASE("An image in packed data is an item of the raw section there")
{
    const std::string section = ffsSection(EFI_SECTION_RAW, peWithSection() + "behind");
    const UByteArray image =
        toBytes(ffsVolume({ ffsFile(0x41, EFI_FV_FILETYPE_FREEFORM, lzmaSectionOf(section)) }));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(image).empty());
    const UModelIndex executable = firstItem(model, Types::ExecutableImage);
    REQUIRE(executable.isValid());
    CHECK(model.subtype(model.parent(executable)) == EFI_SECTION_RAW);
    CHECK(model.compressed(executable));
    CHECK_FALSE(model.inImage(executable));
    CHECK(model.rowCount(model.parent(executable)) == 2);
}

TEST_CASE("The image in a raw section that lies too deep is not parsed, with one message")
{
    TreeModel model;
    ParserContext context(&model);
    const UByteArray data = toBytes(peWithSection());
    UModelIndex index;
    for (int level = 0; level < 64; level++) {
        CAPTURE(level);
        index = model.addItem(0, Types::Section, EFI_SECTION_RAW, "Section", UString(), UString(), UByteArray(),
                              data, UByteArray(), index);
    }
    CHECK(parseExecutableBody(context, index));
    CHECK(model.rowCount(index) == 1);
    CHECK(context.messageCount() == 0);
    const UModelIndex deeper = model.addItem(0, Types::Section, EFI_SECTION_RAW, "Section", UString(), UString(),
                                             UByteArray(), data, UByteArray(), model.parent(index));
    const UModelIndex deepest = model.addItem(0, Types::Section, EFI_SECTION_RAW, "Section", UString(), UString(),
                                              UByteArray(), data, UByteArray(), deeper);
    CHECK(parseExecutableBody(context, deepest));
    CHECK(model.rowCount(deepest) == 0);
    REQUIRE(context.messageCount() == 1);
    CHECK(context.getMessages()[0].number == ImageMessages::NestedTooDeep);
}

TEST_SUITE_END();

}
