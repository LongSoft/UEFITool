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

#include "../../bytereader.h"
#include "../../ffs.h"
#include "../../iteminfo.h"
#include "../../parsercontext.h"
#include "../../peimage.h"
#include "../../records.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "../../utility.h"
#include "../amd/amd_microcode.h"
#include "../misc/pictures.h"
#include "../msi/msi_data.h"
#include "uefi_build_path.h"
#include "uefi_option_rom.h"
#include "uefi_trusted_key_hash.h"

// Some vendors scramble a PE image to hide it: they erase its DOS signature, then invert each byte and swap its
// nibbles, except for four values that stay as they are. The same step applied again restores the bytes
static void unscramble(UINT8* data, const size_t size)
{
    for (size_t i = 0; i < size; i++) {
        const UINT8 byte = data[i];
        if (byte != 0x33 && byte != 0x55 && byte != 0xAA && byte != 0xCC)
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

// The file an image section belongs to says whether it is SEC code, and only x86 SEC code needs a VTF
static void noteSecCoreMachine(ParserContext & context, const UModelIndex & index, const UINT16 machine)
{
    TreeModel* model = context.model;
    if (machine != EFI_IMAGE_FILE_MACHINE_I386 && machine != EFI_IMAGE_FILE_MACHINE_AMD64)
        return;
    for (UModelIndex parent = index.parent(); parent.isValid(); parent = parent.parent()) {
        if (model->type(parent) == Types::File) {
            if (model->subtype(parent) == EFI_FV_FILETYPE_SECURITY_CORE)
                context.imageState.x86SecCoreFound = true;
            return;
        }
    }
}

USTATUS parsePeImageSectionBody(ParserContext & context, const UModelIndex & index, const bool probe)
{
    TreeModel* model = context.model;
    // Sanity check
    if (!index.isValid())
        return U_INVALID_PARAMETER;

    // Get section body
    UByteArray body = model->wholeBody(index);
    const bool scrambled = isScrambledPeImage(body);
    if (scrambled)
        unscramble(reinterpret_cast<UINT8*>(body.data()), (size_t)body.size());
    const ByteReader reader(body);
    EFI_IMAGE_DOS_HEADER dosHeader;
    if (!reader.read(0, dosHeader)) {
        if (probe)
            return U_INVALID_IMAGE;
        context.msgError(PeMessages::SmallerThanDosHeader,
                         UString("Section body size is smaller than DOS header size"), index);
        return U_SUCCESS;
    }

    UString info;
    if (dosHeader.e_magic == PCI_EXPANSION_ROM_SIGNATURE && !probe) {
        // Some vendors put a legacy option ROM into a PE32 section. Its size byte counts 512-byte blocks, and
        // the PCI data structure it points to names the device
        UINT8 blocks = 0;
        (void)reader.read(2, blocks);
        UString romSize = usprintf("%02Xh (%Xh bytes)", blocks, blocks * 512u);
        if (blocks * 512u > (UINT32)body.size())
            romSize += UString(", more than the section holds");
        ItemInfo romInfo;
        romInfo.text("DOS signature", usprintf("%04Xh, a legacy option ROM's", dosHeader.e_magic));
        romInfo.phrases("Option ROM size", romSize);
        info += romInfo.below();
        info += optionRomDeviceInfo(reader, 0).below();
        model->setText(index, UString("Legacy option ROM"));
        context.msgWarning(PeMessages::LegacyOptionRom, UString("PE32 image section holds a legacy option ROM"),
                           index);
        model->addInfo(index, info);
        return U_SUCCESS;
    }
    if (dosHeader.e_magic != EFI_IMAGE_DOS_SIGNATURE && !scrambled) {
        if (probe)
            return U_INVALID_IMAGE;
        // MSI keeps pictures and data on its boards in PE32 sections
        UString text;
        ItemInfo contentInfo;
        if (isMsiData(body, text, contentInfo) || isPicture(body, text, contentInfo)) {
            model->setText(index, text);
            model->addInfo(index, contentInfo.below());
            return U_SUCCESS;
        }
        info += usprintf("\nDOS signature: %04Xh, invalid", dosHeader.e_magic);
        context.msgError(PeMessages::DosSignatureInvalid, UString("PE32 image with invalid DOS signature"), index);
        model->addInfo(index, info);
        return U_SUCCESS;
    }

    EFI_IMAGE_PE_HEADER peHeader;
    if (!reader.read(dosHeader.e_lfanew, peHeader)) {
        if (probe)
            return U_INVALID_IMAGE;
        info += UString("\nDOS header: invalid");
        context.msgError(PeMessages::DosHeaderInvalid, UString("PE32 image with invalid DOS header"), index);
        model->addInfo(index, info);
        return U_SUCCESS;
    }

    if (peHeader.Signature != EFI_IMAGE_PE_SIGNATURE) {
        if (probe)
            return U_INVALID_IMAGE;
        info += usprintf("\nPE signature: %08Xh, invalid", peHeader.Signature);
        context.msgError(PeMessages::PeSignatureInvalid, UString("PE32 image with invalid PE signature"), index);
        model->addInfo(index, info);
        return U_SUCCESS;
    }

    const UINT64 imageFileHeaderOffset = (UINT64)dosHeader.e_lfanew + sizeof(EFI_IMAGE_PE_HEADER);
    EFI_IMAGE_FILE_HEADER imageFileHeader;
    if (!reader.read(imageFileHeaderOffset, imageFileHeader)) {
        if (probe)
            return U_INVALID_IMAGE;
        info += UString("\nPE header: invalid");
        context.msgError(PeMessages::PeHeaderInvalid, UString("PE32 image with invalid PE header"), index);
        model->addInfo(index, info);
        return U_SUCCESS;
    }
    noteSecCoreMachine(context, index, imageFileHeader.Machine);

    if (scrambled) {
        ItemInfo scrambledInfo;
        scrambledInfo.text("Scrambled", UString("Yes, bytes inverted and their nibbles swapped"));
        scrambledInfo.text("  Bytes left as they are", UString("33h, 55h, AAh, CCh"));
        info += scrambledInfo.below();
    }
    info += usprintf("\nDOS signature: %04Xh%s\nPE signature: %08Xh", dosHeader.e_magic,
                     dosHeader.e_magic == 0 ? ", erased" : "", peHeader.Signature)
        + UString("\nMachine type: ")
        + machineTypeToUString(imageFileHeader.Machine)
        + usprintf("\nNumber of sections: %u\nCharacteristics: %04Xh", imageFileHeader.NumberOfSections,
                   imageFileHeader.Characteristics);

    // The optional header of a PE32+ image is longer than that of a PE32 one, its magic says which one must fit
    const UINT64 optionalHeaderOffset = imageFileHeaderOffset + sizeof(EFI_IMAGE_FILE_HEADER);
    UINT16 magic = 0;
    EFI_IMAGE_OPTIONAL_HEADER32 optionalHeader32;
    EFI_IMAGE_OPTIONAL_HEADER64 optionalHeader64;
    if (!reader.read(optionalHeaderOffset, magic)
        || (magic == EFI_IMAGE_PE_OPTIONAL_HDR64_MAGIC ? !reader.read(optionalHeaderOffset, optionalHeader64)
                                                       : !reader.read(optionalHeaderOffset, optionalHeader32))) {
        if (probe)
            return U_INVALID_IMAGE;
        info += UString("\nPE optional header: invalid");
        context.msgError(PeMessages::OptionalHeaderInvalid, UString("PE32 image with invalid PE optional header"),
                         index);
        model->addInfo(index, info);
        return U_SUCCESS;
    }

    UINT64 imageBase = 0;
    EFI_IMAGE_DATA_DIRECTORY relocationDirectory = { };
    EFI_IMAGE_DATA_DIRECTORY debugDirectory = { };
    if (magic == EFI_IMAGE_PE_OPTIONAL_HDR32_MAGIC) {
        imageBase = optionalHeader32.ImageBase;
        if (optionalHeader32.NumberOfRvaAndSizes > EFI_IMAGE_DIRECTORY_ENTRY_BASERELOC)
            relocationDirectory = optionalHeader32.DataDirectory[EFI_IMAGE_DIRECTORY_ENTRY_BASERELOC];
        if (optionalHeader32.NumberOfRvaAndSizes > EFI_IMAGE_DIRECTORY_ENTRY_DEBUG)
            debugDirectory = optionalHeader32.DataDirectory[EFI_IMAGE_DIRECTORY_ENTRY_DEBUG];
        info += usprintf("\nOptional header signature: %04Xh\nSubsystem: %04Xh\nAddress of entry point: %Xh\n"
                         "Base of code: %Xh\nImage base: %Xh",
                         optionalHeader32.Magic, optionalHeader32.Subsystem, optionalHeader32.AddressOfEntryPoint,
                         optionalHeader32.BaseOfCode, optionalHeader32.ImageBase);
    }
    else if (magic == EFI_IMAGE_PE_OPTIONAL_HDR64_MAGIC) {
        imageBase = optionalHeader64.ImageBase;
        if (optionalHeader64.NumberOfRvaAndSizes > EFI_IMAGE_DIRECTORY_ENTRY_BASERELOC)
            relocationDirectory = optionalHeader64.DataDirectory[EFI_IMAGE_DIRECTORY_ENTRY_BASERELOC];
        if (optionalHeader64.NumberOfRvaAndSizes > EFI_IMAGE_DIRECTORY_ENTRY_DEBUG)
            debugDirectory = optionalHeader64.DataDirectory[EFI_IMAGE_DIRECTORY_ENTRY_DEBUG];
        info += usprintf("\nOptional header signature: %04Xh\nSubsystem: %04Xh\nAddress of entry point: %Xh\n"
                         "Base of code: %Xh\nImage base: %" PRIX64 "h",
                         optionalHeader64.Magic, optionalHeader64.Subsystem, optionalHeader64.AddressOfEntryPoint,
                         optionalHeader64.BaseOfCode, optionalHeader64.ImageBase);
    }
    else {
        if (probe)
            return U_INVALID_IMAGE;
        info += usprintf("\nOptional header signature: %04Xh, unknown", magic);
        context.msgError(PeMessages::OptionalHeaderSignatureInvalid,
                         UString("PE32 image with invalid optional PE header signature"), index);
    }

    model->addInfo(index, info);
    addBuildPath(context, index,
                 buildPathOfPe(reader, optionalHeaderOffset + imageFileHeader.SizeOfOptionalHeader,
                               imageFileHeader.NumberOfSections, debugDirectory));

    // The image base and the relocations say whether a builder may move the image, once the second pass knows
    // where it lies; an image whose linker stripped the relocations can't be rebased, whatever directory is left,
    // and in a scrambled one they don't apply to the bytes it has
    if (!scrambled && (magic == EFI_IMAGE_PE_OPTIONAL_HDR32_MAGIC || magic == EFI_IMAGE_PE_OPTIONAL_HDR64_MAGIC)) {
        PE32_IMAGE_SECTION_RECORD peRecord = { };
        peRecord.imageBase = imageBase;
        (void)context.addRecord(index, peRecord);
        IMAGE_RELOCATIONS_RECORD relocationsRecord = { };
        if (imageFileHeader.Characteristics & EFI_IMAGE_FILE_RELOCS_STRIPPED)
            relocationsRecord.relocations = ImageRelocations::Stripped;
        else if (relocationDirectory.Size != 0)
            relocationsRecord.relocations = ImageRelocations::Present;
        (void)context.addRecord(index, relocationsRecord);
    }

    checkTrustedKeyHashes(context, index, body);

    // Search for AMD Microcode in certain PE images
    searchForAmdMicrocode(context, index);

    context.splitExecutableAtBiosInfo(index);

    return U_SUCCESS;
}

USTATUS parseTeImageSectionBody(ParserContext & context, const UModelIndex & index, const bool probe)
{
    TreeModel* model = context.model;
    // Check sanity
    if (!index.isValid())
        return U_INVALID_PARAMETER;

    // Get section body
    UByteArray body = model->body(index);
    EFI_IMAGE_TE_HEADER teHeader;
    if (!ByteReader(body).read(0, teHeader)) {
        if (probe)
            return U_INVALID_IMAGE;
        context.msgError(PeMessages::SmallerThanTeHeader,
                         UString("Section body size is smaller than TE header size"), index);
        return U_SUCCESS;
    }

    UString info;
    if (teHeader.Signature != EFI_IMAGE_TE_SIGNATURE) {
        if (probe)
            return U_INVALID_IMAGE;
        info += usprintf("\nSignature: %04Xh, invalid", teHeader.Signature);
        context.msgError(PeMessages::TeSignatureInvalid, UString("TE image with invalid TE signature"), index);
    }
    else {
        noteSecCoreMachine(context, index, teHeader.Machine);
        info += usprintf("\nSignature: %04Xh", teHeader.Signature)
            + UString("\nMachine type: ")
            + machineTypeToUString(teHeader.Machine)
            + usprintf("\nNumber of sections: %u\nSubsystem: %02Xh\nStripped size: %Xh (%u)\n"
                       "Base of code: %Xh\nAddress of entry point: %Xh\nImage base: %" PRIX64
                       "h\nAdjusted image base: %" PRIX64 "h",
                       teHeader.NumberOfSections, teHeader.Subsystem, teHeader.StrippedSize, teHeader.StrippedSize,
                       teHeader.BaseOfCode, teHeader.AddressOfEntryPoint, teHeader.ImageBase,
                       teHeader.ImageBase + teHeader.StrippedSize - sizeof(EFI_IMAGE_TE_HEADER));
    }

    // Add the TE record
    TE_IMAGE_SECTION_RECORD teRecord = { };
    teRecord.originalImageBase = (UINT32)teHeader.ImageBase;
    teRecord.adjustedImageBase =
        (UINT32)(teHeader.ImageBase + teHeader.StrippedSize - sizeof(EFI_IMAGE_TE_HEADER));
    model->addRecord(index, teRecord);
    if (teHeader.Signature == EFI_IMAGE_TE_SIGNATURE) {
        IMAGE_RELOCATIONS_RECORD relocationsRecord = { };
        relocationsRecord.relocations =
            teHeader.DataDirectory[0].Size != 0 ? ImageRelocations::Present : ImageRelocations::None;
        (void)context.addRecord(index, relocationsRecord);
    }

    // Add TE info
    model->addInfo(index, info);
    if (teHeader.Signature == EFI_IMAGE_TE_SIGNATURE)
        addBuildPath(context, index, buildPathOfTe(ByteReader(body), teHeader));

    checkTrustedKeyHashes(context, index, body);

    // Search for AMD Microcode in certain TE images
    searchForAmdMicrocode(context, index);

    context.splitExecutableAtBiosInfo(index);

    return U_SUCCESS;
}
