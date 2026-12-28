/* uefi_option_rom.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 PCI option ROMs, among them video BIOSes.
 */

#ifndef UEFI_OPTION_ROM_H
#define UEFI_OPTION_ROM_H

#include "../../basetypes.h"
#include "../../bytereader.h"
#include "../../iteminfo.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

struct ParserContext;
struct RawAreaSearch;

// Make sure we use right packing rules
#pragma pack(push, 1)

// An image starts with 55 AA and the number of its blocks, and keeps the offset of its PCI data structure at 18h
#define PCI_EXPANSION_ROM_SIGNATURE      0xAA55
#define PCI_EXPANSION_ROM_SIGNATURE_MASK 0xFFFF
#define PCI_EXPANSION_ROM_PCIR_OFFSET    0x18
#define PCI_EXPANSION_ROM_BLOCK_SIZE     512

// The start of a PCI data structure
#define PCI_DATA_STRUCTURE_SIGNATURE 0x52494350 // "PCIR"
#define PCI_BASE_CLASS_DISPLAY       0x03
typedef struct PCI_DATA_STRUCTURE_ {
    LE_UINT32 Signature;
    LE_UINT16 VendorId;
    LE_UINT16 DeviceId;
    LE_UINT16 DeviceListOffset;
    LE_UINT16 Length;
    UINT8 Revision;
    UINT8 Interface;
    UINT8 SubClass;
    UINT8 BaseClass;
    LE_UINT16 ImageLength; // In blocks, as the byte behind the ROM's signature
    LE_UINT16 CodeRevision;
    UINT8 CodeType;
    UINT8 Indicator;
} PCI_DATA_STRUCTURE;

// The kinds of code an image of a ROM holds. A ROM can hold several images behind each other, and the last one
// has the highest bit of its indicator set
#define PCI_CODE_TYPE_PC_AT         0x00
#define PCI_CODE_TYPE_OPEN_FIRMWARE 0x01
#define PCI_CODE_TYPE_PA_RISC       0x02
#define PCI_CODE_TYPE_EFI           0x03
#define PCI_INDICATOR_LAST_IMAGE    0x80

// An EFI image has its size in two bytes, and another signature behind it. Nothing asks for a sum of its bytes
#define PCI_EFI_IMAGE_SIGNATURE 0x00000EF1
typedef struct PCI_EFI_IMAGE_HEADER_ {
    LE_UINT16 Signature;
    LE_UINT16 ImageLength; // In blocks
    LE_UINT32 EfiSignature;
} PCI_EFI_IMAGE_HEADER;

// Restore previous packing rules
#pragma pack(pop)

// The size of the ROM at the offset, or 0 if there is none
UINT32 optionRomSize(RawAreaSearch & search, const UINT32 offset);
USTATUS parseOptionRom(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                       const UModelIndex & parent);

// The lines on the device a ROM is for, or none if the ROM doesn't say
ItemInfo optionRomDeviceInfo(const ByteReader & reader, const UINT32 offset);

// Whether the data are a ROM for a display controller
bool isVideoBios(const UByteArray & data);

#endif // UEFI_OPTION_ROM_H
