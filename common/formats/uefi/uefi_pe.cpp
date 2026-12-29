/* uefi_pe.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parsers of PE32 and TE images.
 */

#include "uefi_pe.h"

#include <vector>

#include "../../bytereader.h"
#include "../../iteminfo.h"
#include "../../parsercontext.h"
#include "../../rawarea.h"
#include "../../records.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "../../utility.h"
#include "../amd/amd_microcode.h"
#include "../misc/pictures.h"
#include "../msi/msi_data.h"
#include "uefi_build_path.h"
#include "uefi_file.h"
#include "uefi_option_rom.h"
#include "uefi_trusted_key_hash.h"

static bool keptByScrambling(const UINT8 byte)
{
    for (size_t i = 0; i < sizeof(PE_SCRAMBLE_KEPT_BYTES); i++) {
        if (byte == PE_SCRAMBLE_KEPT_BYTES[i])
            return true;
    }
    return false;
}

// The same step applied again restores the bytes
static void unscramble(UINT8* data, const size_t size)
{
    for (size_t i = 0; i < size; i++) {
        const UINT8 byte = data[i];
        if (!keptByScrambling(byte))
            data[i] = (UINT8) ~((byte >> 4) | (byte << 4));
    }
}

// Any data can be unscrambled, so it is a PE image only if the header found leads to a PE signature
static bool isScrambledPeImage(const UByteArray & body)
{
    const ByteReader reader(body);
    EFI_IMAGE_DOS_HEADER dosHeader;
    if (!reader.read(0, dosHeader) || dosHeader.e_magic == EFI_IMAGE_DOS_SIGNATURE)
        return false;
    unscramble(reinterpret_cast<UINT8*>(&dosHeader), sizeof(dosHeader));
    EFI_IMAGE_PE_HEADER peHeader;
    if (!reader.read(dosHeader.e_lfanew, peHeader))
        return false;
    unscramble(reinterpret_cast<UINT8*>(&peHeader), sizeof(peHeader));
    return peHeader.Signature == EFI_IMAGE_PE_SIGNATURE;
}

// Whether an image runs in the firmware. Firmware also carries programs that it hands to an operating system
static bool isEfiSubsystem(const UINT16 subsystem)
{
    return subsystem >= EFI_IMAGE_SUBSYSTEM_EFI_APPLICATION && subsystem <= EFI_IMAGE_SUBSYSTEM_SAL_RUNTIME_DRIVER;
}

// The file an image section belongs to says whether it is SEC code, and only x86 SEC code needs a VTF. Coreboot
// images start from a boot block, and the SEC code in their files is that of an FSP
static void noteSecCoreMachine(ParserContext & context, const UModelIndex & index, const UINT16 machine)
{
    if (machine != EFI_IMAGE_FILE_MACHINE_I386 && machine != EFI_IMAGE_FILE_MACHINE_AMD64)
        return;
    if (context.model->findParentOfType(index, Types::CbfsFile).isValid())
        return;
    const UModelIndex file = context.model->findParentOfType(index, Types::File);
    if (file.isValid() && context.model->subtype(file) == EFI_FV_FILETYPE_SECURITY_CORE)
        context.imageState.x86SecCoreFound = true;
}

// Some vendors put a legacy option ROM into a PE32 section. Its size byte counts 512-byte blocks, and the PCI data
// structure it points to names the device
static void addLegacyOptionRom(ParserContext & context, const UModelIndex & index, const ByteReader & reader,
                               const UINT16 signature)
{
    UINT8 blocks = 0;
    (void)reader.read(sizeof(UINT16), blocks);
    const UINT32 size = (UINT32)blocks * PCI_EXPANSION_ROM_BLOCK_SIZE;
    UString romSize = usprintf("%02Xh (%Xh bytes)", blocks, size);
    if (!reader.fits(0, size))
        romSize += UString(", more than the section holds");
    ItemInfo info;
    info.text("DOS signature", usprintf("%04Xh, a legacy option ROM's", signature));
    info.phrases("Option ROM size", romSize);
    info.add(optionRomDeviceInfo(reader, 0));
    context.model->setText(index, UString("Legacy option ROM"));
    context.msgWarning(PeMessages::LegacyOptionRom, UString("PE32 image section holds a legacy option ROM"),
                       index);
    context.model->addInfo(index, info.below());
}

// MSI keeps pictures and data of its boards in PE32 sections
static bool addOtherContent(ParserContext & context, const UModelIndex & index, const UByteArray & body)
{
    UString text;
    ItemInfo info;
    if (!isMsiData(body, text, info) && !isPicture(body, text, info))
        return false;
    context.model->setText(index, text);
    context.model->addInfo(index, info.below());
    return true;
}

// A header that is broken or not in the data ends the parse, with what was read of the image in its info. A probe
// only learns that it isn't an image
static USTATUS endWithError(ParserContext & context, const UModelIndex & index, const ItemInfo & info,
                            const bool probe, const UINT32 message, const char* text)
{
    if (probe)
        return U_INVALID_IMAGE;
    context.msgError(message, UString(text), index);
    context.model->addInfo(index, info.below());
    return U_SUCCESS;
}

// Some vendors keep data in a PE32 section of a file that isn't for a program, so nothing would run it. In any
// other file a program is missing
static void reportNoDosSignature(ParserContext & context, const UModelIndex & index)
{
    const UModelIndex file = context.model->findParentOfType(index, Types::File);
    UINT8 level = MessageLevels::Error;
    if (file.isValid() && context.model->subtype(file) == EFI_FV_FILETYPE_FREEFORM)
        level = MessageLevels::Warning;
    const Message message = { level, PeMessages::DosSignatureInvalid,
                              UString("PE32 image with invalid DOS signature"), index };
    context.addMessage(message);
}

// The fields shown of an optional header, which has one of two layouts
struct OptionalHeader {
    UINT16 magic;
    UINT16 subsystem;
    UINT32 entryPoint;
    UINT32 baseOfCode;
    UINT64 imageBase;
    EFI_IMAGE_DATA_DIRECTORY relocations;
    EFI_IMAGE_DATA_DIRECTORY debug;
};

template <typename T> static void takeOptionalHeader(const T & header, OptionalHeader & fields)
{
    fields.subsystem = header.Subsystem;
    fields.entryPoint = header.AddressOfEntryPoint;
    fields.baseOfCode = header.BaseOfCode;
    fields.imageBase = header.ImageBase;
    if (header.NumberOfRvaAndSizes > EFI_IMAGE_DIRECTORY_ENTRY_BASERELOC)
        fields.relocations = header.DataDirectory[EFI_IMAGE_DIRECTORY_ENTRY_BASERELOC];
    if (header.NumberOfRvaAndSizes > EFI_IMAGE_DIRECTORY_ENTRY_DEBUG)
        fields.debug = header.DataDirectory[EFI_IMAGE_DIRECTORY_ENTRY_DEBUG];
}

// The header of a PE32+ image is longer than that of a PE32 one, and the signature says which one must fit. With
// an unknown signature the shorter one must, and its fields stay unset, as their layout would be a guess
static bool readOptionalHeader(const ByteReader & reader, const UINT64 offset, OptionalHeader & fields)
{
    if (!reader.read(offset, fields.magic))
        return false;
    if (fields.magic == EFI_IMAGE_PE_OPTIONAL_HDR64_MAGIC) {
        EFI_IMAGE_OPTIONAL_HEADER64 header64;
        if (!reader.read(offset, header64))
            return false;
        takeOptionalHeader(header64, fields);
        return true;
    }
    EFI_IMAGE_OPTIONAL_HEADER32 header32;
    if (!reader.read(offset, header32))
        return false;
    if (fields.magic == EFI_IMAGE_PE_OPTIONAL_HDR32_MAGIC)
        takeOptionalHeader(header32, fields);
    return true;
}

// The image base and the relocations say whether a builder may move the image, once the second pass knows where it
// lies; an image whose linker stripped the relocations can't be rebased, whatever directory is left
static void addPeRecords(ParserContext & context, const UModelIndex & index, const UINT16 characteristics,
                         const OptionalHeader & optional)
{
    PE32_IMAGE_SECTION_RECORD peRecord = { };
    peRecord.imageBase = optional.imageBase;
    (void)context.addRecord(index, peRecord);
    IMAGE_RELOCATIONS_RECORD relocationsRecord = { };
    if (characteristics & EFI_IMAGE_FILE_RELOCS_STRIPPED)
        relocationsRecord.relocations = ImageRelocations::Stripped;
    else if (optional.relocations.Size != 0)
        relocationsRecord.relocations = ImageRelocations::Present;
    (void)context.addRecord(index, relocationsRecord);
}

// What else the data of an image holds, whether its headers could be read or not
static void parseImageData(ParserContext & context, const UModelIndex & index, const UByteArray & image)
{
    checkTrustedKeyHashes(context, index, image);
    // Some images keep AMD microcode
    searchForAmdMicrocode(context, index);
    splitExecutableAtBiosInfo(context, index);
}

// Firmware loads no image that lacks a part of its headers, sections or certificates. What a brute-force search
// found has a message of its own when it's cut
static void checkImageEnd(ParserContext & context, const UModelIndex & index, const UINT64 end, const UINT64 size)
{
    if (end <= size || context.model->type(index) != Types::Section)
        return;
    context.msgError(PeMessages::ImageCutShort,
                     usprintf("Image size %llXh is cut short by %llXh bytes at the end of the section",
                              (unsigned long long)end, (unsigned long long)(end - size)),
                     index);
}

USTATUS parsePeImageSectionBody(ParserContext & context, const UModelIndex & index, const bool probe)
{
    TreeModel* model = context.model;
    if (!index.isValid())
        return U_INVALID_PARAMETER;

    UByteArray body = model->wholeBody(index);
    const bool scrambled = isScrambledPeImage(body);
    if (scrambled)
        unscramble(reinterpret_cast<UINT8*>(body.data()), (size_t)body.size());
    const ByteReader reader(body);
    ItemInfo info;
    EFI_IMAGE_DOS_HEADER dosHeader;
    if (!reader.read(0, dosHeader)) {
        return endWithError(context, index, info, probe, PeMessages::SmallerThanDosHeader,
                            "Section body size is smaller than DOS header size");
    }
    if (dosHeader.e_magic == PCI_EXPANSION_ROM_SIGNATURE && !probe) {
        addLegacyOptionRom(context, index, reader, dosHeader.e_magic);
        return U_SUCCESS;
    }
    if (dosHeader.e_magic != EFI_IMAGE_DOS_SIGNATURE && !scrambled) {
        if (probe)
            return U_INVALID_IMAGE;
        if (addOtherContent(context, index, body))
            return U_SUCCESS;
        info.text("DOS signature", usprintf("%04Xh, invalid", dosHeader.e_magic));
        reportNoDosSignature(context, index);
        model->addInfo(index, info.below());
        return U_SUCCESS;
    }

    EFI_IMAGE_PE_HEADER peHeader;
    if (!reader.read(dosHeader.e_lfanew, peHeader)) {
        info.result("DOS header", false);
        return endWithError(context, index, info, probe, PeMessages::DosHeaderInvalid,
                            "PE32 image with invalid DOS header");
    }
    if (peHeader.Signature != EFI_IMAGE_PE_SIGNATURE) {
        info.text("PE signature", usprintf("%08Xh, invalid", peHeader.Signature));
        return endWithError(context, index, info, probe, PeMessages::PeSignatureInvalid,
                            "PE32 image with invalid PE signature");
    }
    const UINT64 imageFileHeaderOffset = (UINT64)dosHeader.e_lfanew + sizeof(EFI_IMAGE_PE_HEADER);
    EFI_IMAGE_FILE_HEADER imageFileHeader;
    if (!reader.read(imageFileHeaderOffset, imageFileHeader)) {
        info.result("PE header", false);
        return endWithError(context, index, info, probe, PeMessages::PeHeaderInvalid,
                            "PE32 image with invalid PE header");
    }
    noteSecCoreMachine(context, index, imageFileHeader.Machine);

    if (scrambled) {
        std::vector<UString> kept;
        for (size_t i = 0; i < sizeof(PE_SCRAMBLE_KEPT_BYTES); i++)
            kept.push_back(usprintf("%02Xh", PE_SCRAMBLE_KEPT_BYTES[i]));
        info.text("Scrambled", UString("Yes, bytes inverted and their nibbles swapped"));
        info.numbers("  Bytes left as they are", kept);
    }
    UString dosSignature = usprintf("%04Xh", dosHeader.e_magic);
    if (dosHeader.e_magic == 0)
        dosSignature += UString(", erased");
    info.text("DOS signature", dosSignature);
    info.hex("PE signature", peHeader.Signature, 8);
    info.text("Machine type", machineTypeToUString(imageFileHeader.Machine));
    info.number("Number of sections", imageFileHeader.NumberOfSections);
    info.hex("Characteristics", imageFileHeader.Characteristics, 4);

    const UINT64 optionalHeaderOffset = imageFileHeaderOffset + sizeof(EFI_IMAGE_FILE_HEADER);
    OptionalHeader optional = { };
    if (!readOptionalHeader(reader, optionalHeaderOffset, optional)) {
        info.result("PE optional header", false);
        return endWithError(context, index, info, probe, PeMessages::OptionalHeaderInvalid,
                            "PE32 image with invalid PE optional header");
    }
    const bool pe32 = optional.magic == EFI_IMAGE_PE_OPTIONAL_HDR32_MAGIC;
    const bool knownLayout = pe32 || optional.magic == EFI_IMAGE_PE_OPTIONAL_HDR64_MAGIC;
    if (knownLayout) {
        info.hex("Optional header signature", optional.magic, 4);
        info.hex("Subsystem", optional.subsystem, 4);
        info.hex("Address of entry point", optional.entryPoint);
        info.hex("Base of code", optional.baseOfCode);
        info.hex("Image base", optional.imageBase);
    }
    else {
        if (probe)
            return U_INVALID_IMAGE;
        info.text("Optional header signature", usprintf("%04Xh, unknown", optional.magic));
        context.msgError(PeMessages::OptionalHeaderSignatureInvalid,
                         UString("PE32 image with invalid optional PE header signature"), index);
    }
    model->addInfo(index, info.below());
    addBuildPath(context, index,
                 buildPathOfPe(reader, optionalHeaderOffset + imageFileHeader.SizeOfOptionalHeader,
                               imageFileHeader.NumberOfSections, optional.debug));

    if (knownLayout && isEfiSubsystem(optional.subsystem))
        context.verifyLater(ItemLists::EfiExecutables, index);
    // In a scrambled image the relocations don't apply to the bytes it has
    if (!scrambled && knownLayout)
        addPeRecords(context, index, imageFileHeader.Characteristics, optional);
    if (!probe) {
        UINT64 headersEnd = 0;
        const UINT64 end = peImageEnd(body, 0, headersEnd);
        checkImageEnd(context, index, std::max(end, headersEnd), (UINT64)body.size());
    }
    parseImageData(context, index, body);
    return U_SUCCESS;
}

USTATUS parseTeImageSectionBody(ParserContext & context, const UModelIndex & index, const bool probe)
{
    TreeModel* model = context.model;
    if (!index.isValid())
        return U_INVALID_PARAMETER;

    const UByteArray body = model->body(index);
    EFI_IMAGE_TE_HEADER teHeader;
    if (!ByteReader(body).read(0, teHeader)) {
        if (probe)
            return U_INVALID_IMAGE;
        context.msgError(PeMessages::SmallerThanTeHeader,
                         UString("Section body size is smaller than TE header size"), index);
        return U_SUCCESS;
    }
    const bool valid = teHeader.Signature == EFI_IMAGE_TE_SIGNATURE;
    if (!valid && probe)
        return U_INVALID_IMAGE;

    // The addresses in the image count from the start of the PE32 image it was made from, so its TE header lies
    // where the bytes it replaced ended
    const UINT64 adjustedImageBase = teHeader.ImageBase + teHeader.StrippedSize - sizeof(EFI_IMAGE_TE_HEADER);
    TE_IMAGE_SECTION_RECORD teRecord = { };
    teRecord.originalImageBase = (UINT32)teHeader.ImageBase;
    teRecord.adjustedImageBase = (UINT32)adjustedImageBase;
    model->addRecord(index, teRecord);
    ItemInfo info;
    if (!valid) {
        info.text("Signature", usprintf("%04Xh, invalid", teHeader.Signature));
        context.msgError(PeMessages::TeSignatureInvalid, UString("TE image with invalid TE signature"), index);
        model->addInfo(index, info.below());
        parseImageData(context, index, body);
        return U_SUCCESS;
    }

    noteSecCoreMachine(context, index, teHeader.Machine);
    // The header has no flag for stripped relocations. An image without any to apply keeps the address of their
    // directory, with a size of 0, and one that lost them has neither
    const EFI_IMAGE_DATA_DIRECTORY relocations = teHeader.DataDirectory[EFI_IMAGE_TE_DIRECTORY_ENTRY_BASERELOC];
    IMAGE_RELOCATIONS_RECORD relocationsRecord = { };
    if (relocations.Size != 0)
        relocationsRecord.relocations = ImageRelocations::Present;
    else if (relocations.VirtualAddress == 0)
        relocationsRecord.relocations = ImageRelocations::Stripped;
    (void)context.addRecord(index, relocationsRecord);

    info.hex("Signature", teHeader.Signature, 4);
    info.text("Machine type", machineTypeToUString(teHeader.Machine));
    info.number("Number of sections", teHeader.NumberOfSections);
    info.hex("Subsystem", teHeader.Subsystem, 2);
    info.size("Stripped size", teHeader.StrippedSize);
    info.hex("Base of code", teHeader.BaseOfCode);
    info.hex("Address of entry point", teHeader.AddressOfEntryPoint);
    info.hex("Image base", teHeader.ImageBase);
    info.hex("Adjusted image base", adjustedImageBase);
    model->addInfo(index, info.below());
    addBuildPath(context, index, buildPathOfTe(ByteReader(body), teHeader));
    if (isEfiSubsystem(teHeader.Subsystem))
        context.verifyLater(ItemLists::EfiExecutables, index);
    if (!probe) {
        UINT64 headersEnd = 0;
        const UINT64 end = teImageEnd(body, 0, headersEnd);
        checkImageEnd(context, index, std::max(end, headersEnd), (UINT64)body.size());
    }
    parseImageData(context, index, body);
    return U_SUCCESS;
}

// The PE format allows 96 sections, and real images hold a few
static const UINT32 PE_MAX_SECTIONS = 96;

// A PE image ends where the last of its headers, section data and certificates ends, and 0 says the bytes hold
// none. The ends are taken in 64 bits, as each adds up two 32-bit fields, and section data can't start in the
// headers
UINT64 peImageEnd(const UByteArray & data, const UINT32 offset, UINT64 & headersEnd)
{
    const ByteReader reader(data);
    EFI_IMAGE_DOS_HEADER dosHeader;
    UINT32 peSignature;
    EFI_IMAGE_FILE_HEADER fileHeader;
    if (!reader.read(offset, dosHeader) || dosHeader.e_magic != EFI_IMAGE_DOS_SIGNATURE)
        return 0;
    if (!reader.read((UINT64)offset + dosHeader.e_lfanew, peSignature) || peSignature != EFI_IMAGE_PE_SIGNATURE)
        return 0;
    if (!reader.read((UINT64)offset + dosHeader.e_lfanew + sizeof(peSignature), fileHeader)
        || fileHeader.NumberOfSections == 0
        || fileHeader.NumberOfSections > PE_MAX_SECTIONS)
        return 0;

    const UINT64 optionalHeaderOffset =
        (UINT64)offset + dosHeader.e_lfanew + sizeof(peSignature) + sizeof(fileHeader);
    UINT16 magic = 0;
    EFI_IMAGE_OPTIONAL_HEADER32 optionalHeader32;
    EFI_IMAGE_OPTIONAL_HEADER64 optionalHeader64;
    UINT32 sizeOfHeaders;
    UINT32 directoryCount;
    EFI_IMAGE_DATA_DIRECTORY security;
    if (!reader.read(optionalHeaderOffset, magic))
        return 0;
    if (magic == EFI_IMAGE_PE_OPTIONAL_HDR32_MAGIC && reader.read(optionalHeaderOffset, optionalHeader32)) {
        sizeOfHeaders = optionalHeader32.SizeOfHeaders;
        directoryCount = optionalHeader32.NumberOfRvaAndSizes;
        security = optionalHeader32.DataDirectory[EFI_IMAGE_DIRECTORY_ENTRY_SECURITY];
    }
    else if (magic == EFI_IMAGE_PE_OPTIONAL_HDR64_MAGIC && reader.read(optionalHeaderOffset, optionalHeader64)) {
        sizeOfHeaders = optionalHeader64.SizeOfHeaders;
        directoryCount = optionalHeader64.NumberOfRvaAndSizes;
        security = optionalHeader64.DataDirectory[EFI_IMAGE_DIRECTORY_ENTRY_SECURITY];
    }
    else {
        return 0;
    }

    const UINT64 sectionTableOffset = optionalHeaderOffset + fileHeader.SizeOfOptionalHeader;
    headersEnd =
        sectionTableOffset - offset + (UINT64)fileHeader.NumberOfSections * sizeof(EFI_IMAGE_SECTION_HEADER);
    UINT64 end = headersEnd > sizeOfHeaders ? headersEnd : sizeOfHeaders;
    for (UINT32 i = 0; i < fileHeader.NumberOfSections; i++) {
        EFI_IMAGE_SECTION_HEADER section;
        if (!reader.read(sectionTableOffset + (UINT64)i * sizeof(section), section))
            return 0;
        if (section.SizeOfRawData == 0)
            continue;
        if (section.PointerToRawData < headersEnd)
            return 0;
        end = std::max(end, (UINT64)section.PointerToRawData + section.SizeOfRawData);
    }
    if (directoryCount > EFI_IMAGE_DIRECTORY_ENTRY_SECURITY && security.Size > 0)
        end = std::max(end, (UINT64)security.VirtualAddress + security.Size);
    return end;
}

// A TE image is a PE image with most of its headers stripped, so its section data lies StrippedSize bytes, less
// its own header, before where the section table says. Only the machines and subsystems of firmware are taken,
// as its signature is short
UINT64 teImageEnd(const UByteArray & data, const UINT32 offset, UINT64 & headersEnd)
{
    const ByteReader reader(data);
    EFI_IMAGE_TE_HEADER teHeader;
    if (!reader.read(offset, teHeader) || teHeader.Signature != EFI_IMAGE_TE_SIGNATURE)
        return 0;
    switch (teHeader.Machine) {
        case EFI_IMAGE_FILE_MACHINE_I386:
        case EFI_IMAGE_FILE_MACHINE_AMD64:
        case EFI_IMAGE_FILE_MACHINE_ARM:
        case EFI_IMAGE_FILE_MACHINE_THUMB:
        case EFI_IMAGE_FILE_MACHINE_ARMNT:
        case EFI_IMAGE_FILE_MACHINE_AARCH64:
        case EFI_IMAGE_FILE_MACHINE_EBC:
        case EFI_IMAGE_FILE_MACHINE_IA64:
        case EFI_IMAGE_FILE_MACHINE_RISCV64:
        case EFI_IMAGE_FILE_MACHINE_LOONGARCH64: break;
        default:                                 return 0;
    }
    const bool subsystemValid = teHeader.Subsystem >= EFI_IMAGE_SUBSYSTEM_EFI_APPLICATION
        && teHeader.Subsystem <= EFI_IMAGE_SUBSYSTEM_SAL_RUNTIME_DRIVER;
    const bool sectionsValid = teHeader.NumberOfSections != 0 && teHeader.NumberOfSections <= PE_MAX_SECTIONS;
    if (!subsystemValid || !sectionsValid || teHeader.StrippedSize < sizeof(teHeader))
        return 0;

    headersEnd = sizeof(teHeader) + (UINT64)teHeader.NumberOfSections * sizeof(EFI_IMAGE_SECTION_HEADER);
    const UINT64 stripped = teHeader.StrippedSize - sizeof(teHeader);
    UINT64 end = headersEnd;
    for (UINT32 i = 0; i < teHeader.NumberOfSections; i++) {
        EFI_IMAGE_SECTION_HEADER section;
        if (!reader.read((UINT64)offset + sizeof(teHeader) + (UINT64)i * sizeof(section), section))
            return 0;
        if (section.SizeOfRawData == 0)
            continue;
        if (section.PointerToRawData < headersEnd + stripped)
            return 0;
        end = std::max(end, (UINT64)section.PointerToRawData + section.SizeOfRawData - stripped);
    }
    return end;
}

UString machineTypeToUString(UINT16 machineType)
{
    switch (machineType) {
        case EFI_IMAGE_FILE_MACHINE_AMD64:       return UString("x86-64");
        case EFI_IMAGE_FILE_MACHINE_ARM:         return UString("ARM");
        case EFI_IMAGE_FILE_MACHINE_ARMNT:       return UString("ARMv7");
        case EFI_IMAGE_FILE_MACHINE_APPLE_ARM:   return UString("Apple ARM");
        case EFI_IMAGE_FILE_MACHINE_AARCH64:     return UString("AArch64");
        case EFI_IMAGE_FILE_MACHINE_EBC:         return UString("EBC");
        case EFI_IMAGE_FILE_MACHINE_I386:        return UString("x86");
        case EFI_IMAGE_FILE_MACHINE_IA64:        return UString("IA64");
        case EFI_IMAGE_FILE_MACHINE_POWERPC:     return UString("PowerPC");
        case EFI_IMAGE_FILE_MACHINE_POWERPCFP:   return UString("PowerPC FP");
        case EFI_IMAGE_FILE_MACHINE_THUMB:       return UString("ARM Thumb");
        case EFI_IMAGE_FILE_MACHINE_RISCV32:     return UString("RISC-V 32-bit");
        case EFI_IMAGE_FILE_MACHINE_RISCV64:     return UString("RISC-V 64-bit");
        case EFI_IMAGE_FILE_MACHINE_RISCV128:    return UString("RISC-V 128-bit");
        case EFI_IMAGE_FILE_MACHINE_LOONGARCH32: return UString("LoongArch 32-bit");
        case EFI_IMAGE_FILE_MACHINE_LOONGARCH64: return UString("LoongArch 64-bit");
    }
    return usprintf("Unknown %04Xh", machineType);
}
