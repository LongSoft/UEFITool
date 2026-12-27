/* hp_rom_layout.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 HP's ROM layout table.
 */

#ifndef HP_ROM_LAYOUT_H
#define HP_ROM_LAYOUT_H

#include <vector>

#include "../../basetypes.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

struct ParserContext;

// Make sure we use right packing rules
#pragma pack(push, 1)

//
// HP ROM layout file
//
extern const UByteArray HP_ROM_LAYOUT_FILE_GUID; // A2C45DA7-D068-48F7-8916-8D0573E7D850

// The body of HP's ROM layout file: the signature, then an entry for each flash region up to an entry of zeros
#define HP_ROM_LAYOUT_SIGNATURE      "$HPROMLAYOUTDXE"
#define HP_ROM_LAYOUT_SIGNATURE_SIZE 16
#define HP_ROM_LAYOUT_MAX_ENTRIES    256 // A table with more of them is damaged, or none

typedef struct HP_ROM_LAYOUT_ENTRY_ {
    LE_UINT32 Type;
    LE_UINT32 Address;
    LE_UINT32 Size;
    LE_UINT32 Reserved;
} HP_ROM_LAYOUT_ENTRY;

// The types that mean the same in every image, or in all AMD ones. Others lead to different kinds of items
// clang-format off
#define HP_ROM_LAYOUT_TYPE_MAIN_VOLUME         0x01 // The volume the $FVMNSIG page signs
#define HP_ROM_LAYOUT_TYPE_SIGNATURE_PAGE      0x02 // The $FVMNSIG page
#define HP_ROM_LAYOUT_TYPE_BOOT_BLOCK_BACKUP   0x03
#define HP_ROM_LAYOUT_TYPE_BOOT_BLOCK          0x04
#define HP_ROM_LAYOUT_TYPE_PSP_DATA            0x05 // A volume in Intel images
#define HP_ROM_LAYOUT_TYPE_NVRAM               0x06
#define HP_ROM_LAYOUT_TYPE_NVRAM_2             0x07 // Can be blank
#define HP_ROM_LAYOUT_TYPE_MACHINE_DATA        0x08 // With the flash log
#define HP_ROM_LAYOUT_TYPE_EC_FIRMWARE         0x09
#define HP_ROM_LAYOUT_TYPE_FET                 0x0A // AMD images only
#define HP_ROM_LAYOUT_TYPE_BOOT_BLOCK_2        0x10 // Can be blank
#define HP_ROM_LAYOUT_TYPE_PSP_DATA_2          0x12 // AMD images only
#define HP_ROM_LAYOUT_TYPE_EC_FIRMWARE_2       0x14 // Another copy of the size of the first
#define HP_ROM_LAYOUT_TYPE_PCB                 0x15 // AMD images only
#define HP_ROM_LAYOUT_TYPE_FLASH_LOG           0x18 // A page in the machine's data
#define HP_ROM_LAYOUT_TYPE_PD_FIRMWARE         0x21 // AMD images only, as all below
#define HP_ROM_LAYOUT_TYPE_PD_FIRMWARE_2       0x22 // Another copy
#define HP_ROM_LAYOUT_TYPE_PSP_DIRECTORY       0x23
#define HP_ROM_LAYOUT_TYPE_PSP_DIRECTORY_2     0x24
#define HP_ROM_LAYOUT_TYPE_APOB                0x25
#define HP_ROM_LAYOUT_TYPE_PSP_DIRECTORY_3     0x26
// clang-format on

// Restore previous packing rules
#pragma pack(pop)

// Reads the entries of a table from size bytes at the offset, without the one of zeros. Without that one, the
// entries end with the last whole one that fits
bool readHpRomLayout(const UByteArray & data, const UINT32 offset, const UINT32 size,
                     std::vector<HP_ROM_LAYOUT_ENTRY> & entries, bool & terminated);

// Adds the table below the file it fills, or fails without changing anything
USTATUS parseHpRomLayoutFile(ParserContext & context, const UModelIndex & index);

#endif // HP_ROM_LAYOUT_H
