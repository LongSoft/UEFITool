/* ami_microcode_table.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The table at the end of the microcode file of AMI's firmware.
 */

#ifndef AMI_MICROCODE_TABLE_H
#define AMI_MICROCODE_TABLE_H

#include "../../basetypes.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

struct ParserContext;
struct RawAreaSearch;

// Make sure we use right packing rules
#pragma pack(push, 1)

#define AMI_MICROCODE_TABLE_SIGNATURE 0x5444504DUL // "MPDT"
#define AMI_MICROCODE_TABLE_REVISION  0

// Updates start at multiples of the alignment, counted from the start of the file. It can be the size of a slot
// for one update, so it isn't always a power of two
typedef struct AMI_MICROCODE_TABLE_ {
    LE_UINT32 Signature;
    UINT8 Revision;
    UINT8 Flags; // AMI_MICROCODE_TABLE_FLAG_*
    UINT8 CpuVendor;
    UINT8 Reserved0;
    LE_UINT32 Alignment;
    LE_UINT16 Reserved1;
    LE_UINT16 TableSize;
} AMI_MICROCODE_TABLE;
#define AMI_MICROCODE_TABLE_FLAG_BOOT_BLOCK 0x01
#define AMI_MICROCODE_TABLE_CPU_INTEL       0

// Restore previous packing rules
#pragma pack(pop)

// The size of the table at the offset, or 0 if there is none
UINT32 amiMicrocodeTableSize(RawAreaSearch & search, const UINT32 offset);
USTATUS parseAmiMicrocodeTable(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                               const UModelIndex & parent);

#endif // AMI_MICROCODE_TABLE_H
