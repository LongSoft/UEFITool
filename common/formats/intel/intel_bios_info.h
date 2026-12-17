/* intel_bios_info.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.
 */

#ifndef INTEL_BIOS_INFO_H
#define INTEL_BIOS_INFO_H

#include "../../basetypes.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

struct ParserContext;

// Make sure we use right packing rules
#pragma pack(push, 1)

// A module of the BIOS holds the table, and tells the rest of the BIOS with it which parts of the flash are what.
// It uses the types of the FIT, which is built from the same list
#define BIOS_INFO_SIGNATURE      "$BIOSIF$"
#define BIOS_INFO_SIGNATURE_SIZE 8
// Real tables have up to 25 entries
#define BIOS_INFO_MAX_ENTRIES 64

typedef struct BIOS_INFO_HEADER_ {
    UINT8 Signature[BIOS_INFO_SIGNATURE_SIZE];
    LE_UINT32 EntryCount;
    LE_UINT32 Reserved; // 0
} BIOS_INFO_HEADER;

typedef struct BIOS_INFO_ENTRY_ {
    UINT8 Type; // One of the FIT, such as INTEL_FIT_TYPE_MICROCODE
    UINT8 Attributes;
    LE_UINT16 Version;
    LE_UINT32 Size; // In bytes for every type, unlike in the FIT
    LE_UINT64 Address;
} BIOS_INFO_ENTRY;

// Restore previous packing rules
#pragma pack(pop)

// The attributes of an entry. A bit can mean something else for microcode
#define BIOS_INFO_NOT_IN_FIT             0x01
#define BIOS_INFO_POST_IBB               0x10
#define BIOS_INFO_MICROCODE_WHOLE_REGION 0x10
#define BIOS_INFO_NON_IBB                0x20

// Finds the next table at or behind the offset, and sets the offset and the size to its own
bool findBiosInfoTable(const UByteArray & data, UINT32 & offset, UINT32 & size);

// Adds the table and its entries
void parseBiosInfoTable(ParserContext & context, const UByteArray & table, const UINT32 localOffset,
                        const UModelIndex & parent);

#endif // INTEL_BIOS_INFO_H
