/* insyde_dmi_store.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Insyde's store of changes to the SMBIOS tables, such as serial numbers.
 */

#ifndef INSYDE_DMI_STORE_H
#define INSYDE_DMI_STORE_H

#include "../../basetypes.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

struct ParserContext;
struct RawAreaSearch;

// Make sure we use right packing rules
#pragma pack(push, 1)

#define INSYDE_DMI_STORE_SIGNATURE 0x494D4424UL // $DMI
#define INSYDE_DMI_STORE_SIZE      0x1000
#define INSYDE_DMI_RECORDS_END     0xFF // In place of the structure type behind the last record
#define INSYDE_DMI_RECORD_VALID    0xFF
#define INSYDE_DMI_RECORD_REPLACED 0x00

// A record names a field by the type of its SMBIOS structure and the offset in it. A new value is a new record,
// and the old one is marked as replaced
typedef struct INSYDE_DMI_RECORD_ {
    UINT8 StructureType;
    UINT8 FieldOffset;
    UINT8 State;
    LE_UINT16 Size; // With this header
} INSYDE_DMI_RECORD;

// Restore previous packing rules
#pragma pack(pop)

// The types of SMBIOS structures that records are about
#define SMBIOS_BIOS        0
#define SMBIOS_SYSTEM      1
#define SMBIOS_BOARD       2
#define SMBIOS_CHASSIS     3
#define SMBIOS_OEM_STRINGS 11
#define SMBIOS_SYSTEM_UUID 0x08 // The offset of the UUID in the structure of the system

// The size of the store at the offset, or 0 if there is none
UINT32 insydeDmiStoreSize(RawAreaSearch & search, const UINT32 offset);
USTATUS parseInsydeDmiStore(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                            const UModelIndex & parent);

#endif // INSYDE_DMI_STORE_H
