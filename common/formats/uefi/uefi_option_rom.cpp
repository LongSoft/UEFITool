/* uefi_option_rom.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of option ROMs, called through the table of formats.
 */

#include "uefi_option_rom.h"

#include "../../parsercontext.h"
#include "../../types.h"
#include "../../utility.h"
#include "../formats.h"
#include "../intel/intel_vbt.h"

static bool readPciDataStructure(const ByteReader & reader, const UINT32 offset, UINT16 & pcirOffset,
                                 PCI_DATA_STRUCTURE & pcir)
{
    return reader.read((UINT64)offset + PCI_EXPANSION_ROM_PCIR_OFFSET, pcirOffset)
        && reader.read((UINT64)offset + pcirOffset, pcir)
        && pcir.Signature == PCI_DATA_STRUCTURE_SIGNATURE;
}

// The names of the code types, by their numbers from PCI_CODE_TYPE_PC_AT to PCI_CODE_TYPE_EFI
static const char* const pciCodeTypeNames[] = { "PC-AT", "Open Firmware", "PA-RISC", "EFI" };

ItemInfo optionRomDeviceInfo(const ByteReader & reader, const UINT32 offset)
{
    ItemInfo info;
    UINT16 pcirOffset = 0;
    PCI_DATA_STRUCTURE pcir;
    if (!readPciDataStructure(reader, offset, pcirOffset, pcir))
        return info;
    info.hex("PCI data structure offset", pcirOffset);
    info.hex("Vendor ID", pcir.VendorId, 4);
    info.hex("Device ID", pcir.DeviceId, 4);
    info.text("Class code", usprintf("%02X%02X%02Xh", pcir.BaseClass, pcir.SubClass, pcir.Interface));
    if (pcir.CodeType <= PCI_CODE_TYPE_EFI)
        info.named("Code type", pcir.CodeType, UString(pciCodeTypeNames[pcir.CodeType]), 2);
    else
        info.hex("Code type", pcir.CodeType, 2);
    info.yesNo("Last image", (pcir.Indicator & PCI_INDICATOR_LAST_IMAGE) != 0);
    return info;
}

bool isVideoBios(const UByteArray & data)
{
    const ByteReader reader(data);
    UINT16 signature = 0;
    UINT16 pcirOffset = 0;
    PCI_DATA_STRUCTURE pcir;
    return reader.read(0, signature)
        && signature == PCI_EXPANSION_ROM_SIGNATURE
        && readPciDataStructure(reader, 0, pcirOffset, pcir)
        && pcir.BaseClass == PCI_BASE_CLASS_DISPLAY;
}

// The size of an EFI image behind another image of the same ROM, or 0 if there is none
static UINT32 efiRomImageSize(const ByteReader & reader, const UINT32 offset)
{
    PCI_EFI_IMAGE_HEADER header;
    if (!reader.read(offset, header) || header.EfiSignature != PCI_EFI_IMAGE_SIGNATURE)
        return 0;
    UINT16 pcirOffset = 0;
    PCI_DATA_STRUCTURE pcir;
    if (!readPciDataStructure(reader, offset, pcirOffset, pcir)
        || pcir.CodeType != PCI_CODE_TYPE_EFI
        || pcir.ImageLength != header.ImageLength)
        return 0;
    const UINT32 size = (UINT32)header.ImageLength * PCI_EXPANSION_ROM_BLOCK_SIZE;
    return reader.fits(offset, size) ? size : 0;
}

static UINT32 foundRomImage(RawAreaSearch & search, const UINT32 offset, const UINT32 size)
{
    UINT16 pcirOffset = 0;
    PCI_DATA_STRUCTURE pcir;
    const bool isLast = !readPciDataStructure(search.reader, offset, pcirOffset, pcir)
        || (pcir.Indicator & PCI_INDICATOR_LAST_IMAGE) != 0;
    search.nextRomImage = isLast ? 0 : offset + size;
    return size;
}

// The size stands in the ROM twice, and all its bytes sum up to 0, but for an EFI image that isn't the first one
// of its ROM. A ROM with a wrong sum covers the bytes read for it, so that they aren't summed up again for another
// one in it
UINT32 optionRomSize(RawAreaSearch & search, const UINT32 offset)
{
    if (offset != 0 && offset == search.nextRomImage) {
        const UINT32 size = efiRomImageSize(search.reader, offset);
        if (size != 0)
            return foundRomImage(search, offset, size);
    }
    const ByteReader & reader = search.reader;
    UINT8 blocks = 0;
    UINT16 pcirOffset = 0;
    PCI_DATA_STRUCTURE pcir;
    if (search.isCovered(CoveringFormats::OptionRom, offset)
        || !reader.read((UINT64)offset + sizeof(UINT16), blocks)
        || blocks == 0)
        return 0;
    if (!readPciDataStructure(reader, offset, pcirOffset, pcir) || pcir.ImageLength != blocks)
        return 0;
    const UINT32 size = (UINT32)blocks * PCI_EXPANSION_ROM_BLOCK_SIZE;
    if (!reader.fits(offset, size))
        return 0;
    const UINT8* bytes = reinterpret_cast<const UINT8*>(search.data.constData()) + offset;
    if (calculateSum8(bytes, size) == 0)
        return foundRomImage(search, offset, size);
    search.covered.ends[CoveringFormats::OptionRom] = offset + size;
    return 0;
}

USTATUS parseOptionRom(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                       const UModelIndex & parent)
{
    const ByteReader reader(data);
    UINT16 pcirOffset = 0;
    PCI_DATA_STRUCTURE pcir;
    if (!readPciDataStructure(reader, 0, pcirOffset, pcir))
        return U_INVALID_PARAMETER;
    const char* name = pcir.BaseClass == PCI_BASE_CLASS_DISPLAY ? "Video BIOS" : "Option ROM";
    const UString device = usprintf("%04X:%04X", pcir.VendorId, pcir.DeviceId);
    ItemInfo info = optionRomDeviceInfo(reader, 0);

    // The table in a video BIOS is a part of it, so it is no item of its own, and the info shows its place
    UINT32 tableOffset = 0;
    UString platform;
    if (findIntelVbt(data, tableOffset, platform))
        info.text("Video BIOS table", platform + usprintf(", at offset %Xh", tableOffset));
    context.model->addItem(localOffset, Types::OptionRom, 0, UString(name), device, info.toString(), UByteArray(),
                           data, UByteArray(), parent);
    return U_SUCCESS;
}
