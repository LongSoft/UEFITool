/* amd_efs.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The embedded firmware structure of AMD flash images, which leads to their directories.
 */

#ifndef AMD_EFS_H
#define AMD_EFS_H

#include "../../basetypes.h"
#include "../../iteminfo.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"
#include "amd_image.h"
#include "amd_psp_directory.h"

struct ParserContext;

// Make sure we use right packing rules
#pragma pack(push, 1)

#define AMD_EMBEDDED_FIRMWARE_SIGNATURE 0x55AA55AA
// The first place a structure is looked for, and the size of a copy of it that a PSP directory entry holds
#define AMD_EMBEDDED_FIRMWARE_OFFSET    0x20000
#define AMD_EMBEDDED_FIRMWARE_COPY_SIZE 0x1000
// The offset of the early structure of AM5 ROMs, which counts only at the start of a 16 MB page
#define AMD_EARLY_EFS_OFFSET 0x1000

// The embedded firmware structure, where the PSP starts. The SPI settings of each processor family lie in its
// reserved fields, from AMD_EFS_SPI_SETTINGS_OFFSET on
typedef struct AMD_EMBEDDED_FIRMWARE_ {
    LE_UINT32 Signature;        // 0x55AA55AA
    LE_UINT32 IMC_Firmware;     // Pointer to IMC blob
    LE_UINT32 GEC_Firmware;     // Pointer to GEC blob
    LE_UINT32 xHCI_Firmware;    // Pointer to xHCI blob
    LE_UINT32 PSP_Directory;    // Use NewPSP_Directory when 0 or erased
    LE_UINT32 NewPSP_Directory; // Could be upper 32-bit of PSP_Directory
    LE_UINT32 BIOS0_Entry;      // Unused?
    LE_UINT32 BIOS1_Entry;      // Used by EFS1.0
    // Might be a BIOS directory or Combo directory table
    LE_UINT32 BIOS2_Entry;    // Unused?
    LE_UINT32 EFS_Generation; // only used after RAVEN/PICASSO
    // EFS 1.0
    //  PLATFORM_CARRIZO      15h (60-6fh)  10220B00h
    //  PLATFORM_STONEYRIDGE  15h (60-6fh)  10220B00h
    //  PLATFORM_RAVEN        17h (00-0fh)  BC0A0000h
    //  PLATFORM_PICASSO      17h (10-2fh)  BC0A0000h
    // EFS 2.0
    //  PLATFORM_RENOIR       17h (10-1fh)  BC0C0000h
    //  PLATFORM_LUCIENNE     17h (60-6fh)  BC0C0000h
    //  PLATFORM_CEZANNE      19h (50-5fh)  BC0C0140h
    //  PLATFORM_MENDOCINO    17h (A0-Afh)  BC0D0900h
    //  PLATFORM_PHOENIX      19h (70-7fh)  BC0D0400h
    //  PLATFORM_GLINDA       17h
    //  PLATFORM_GENOA        19h           BC0C0111h
    //  PLATFORM_FAEGAN       19h           BC0E1000h
    LE_UINT32 BIOS3_Entry; // only used when not using A/B recovery
    // Might be a BIOS directory or Combo directory table
    LE_UINT32 BackupPSP_Directory;
    LE_UINT32 Promontory_Firmware;
    LE_UINT32 Reserved_1[7];
} AMD_EMBEDDED_FIRMWARE;

// Restore previous packing rules
#pragma pack(pop)

// The SPI settings of the processor families follow the pointers
#define AMD_EFS_SPI_SETTINGS_OFFSET 0x40

// AMD embedded firmware structure, to add to the tree once the files of its directories are added
struct AmdEfsItem {
    UINT32 offset;
    UINT32 endOffset;
    UINT64 maxPspOffset;
    UString strippedBy; // The directory table inside the structure that ends it, if there is one
    ItemInfo pointers;  // Its firmware and directory pointers, a line each
};

// The offsets in the flash where an embedded firmware structure may be
extern const UINT32 amdEfsOffsets[8];

bool amdEfsMayPointToDirectory(const UByteArray & image, const UINT32 start, const UINT32 span,
                               const UINT32 efsOffset, const bool validChecksum = false);
USTATUS pspParseEFSDirectories(ParserContext & context, const UByteArray & amdImage, const UINT32 offset,
                               const UModelIndex & parent, UModelIndex & index, AmdEfsItem & efs,
                               const bool probe = false);
void pspAddEFSTable(ParserContext & context, const UByteArray & amdImage, const AmdEfsItem & efs,
                    const UModelIndex & index);
USTATUS pspParseEFStructure(ParserContext & context, const UByteArray & amdImage, const UINT32 offset,
                            const UModelIndex & parent, UModelIndex & index);
bool amdRomAt(ParserContext & context, const UByteArray & image, const UINT32 efsOffset);

#endif // AMD_EFS_H
