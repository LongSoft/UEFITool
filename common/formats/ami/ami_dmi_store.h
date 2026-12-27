/* ami_dmi_store.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 AMI's store of the SMBIOS fields that were changed for one machine.
 */

#ifndef AMI_DMI_STORE_H
#define AMI_DMI_STORE_H

#include "../../basetypes.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

struct ParserContext;
struct RawAreaSearch;

// Make sure we use right packing rules
#pragma pack(push, 1)

#define AMI_DMI_STORE_SIGNATURE 0x5F415342UL // BSA_
#define AMI_DMI_RECORDS_END     0xFF         // In place of the structure type behind the last record

typedef struct AMI_DMI_STORE_HEADER_ {
    LE_UINT32 Signature;
    LE_UINT32 Size; // Of the records and the blank space behind them, without this header
} AMI_DMI_STORE_HEADER;

// A record names a field by the type of its SMBIOS structure and the offset in it, or the number of the string for
// OEM strings. Its data follow it
typedef struct AMI_DMI_RECORD_ {
    UINT8 StructureType;
    UINT8 FieldOffset;
    UINT8 Reserved;
    UINT8 Flags;      // Of the bits below
    UINT8 HeaderSize; // Of this structure
    LE_UINT16 DataSize;
    LE_UINT16 Handle; // Of the structure
} AMI_DMI_RECORD;
#define AMI_DMI_WRITE_ONCE       0x01
#define AMI_DMI_DELETE_STRUCTURE 0x02
#define AMI_DMI_ADD_STRUCTURE    0x04
#define AMI_DMI_LONGER_HEADER    0x80 // Than in the older layouts

// Older firmware has records with shorter headers, which nothing in them tells apart: a store is in the one layout
// that reads all of it. The UINT16 in two of them isn't the structure's handle, as one value stands for several
typedef struct AMI_DMI_RECORD_4_ {
    UINT8 StructureType;
    UINT8 FieldOffset;
    LE_UINT16 DataSize;
} AMI_DMI_RECORD_4;

typedef struct AMI_DMI_RECORD_6_ {
    UINT8 StructureType;
    LE_UINT16 Unknown;
    UINT8 FieldOffset;
    LE_UINT16 DataSize;
} AMI_DMI_RECORD_6;

typedef struct AMI_DMI_RECORD_7_ {
    UINT8 StructureType;
    LE_UINT16 Unknown;
    UINT8 FieldOffset;
    LE_UINT16 DataSize;
    UINT8 Flags;
} AMI_DMI_RECORD_7;

// Restore previous packing rules
#pragma pack(pop)

// The size of the store at the offset, or 0 if there is none
UINT32 amiDmiStoreSize(RawAreaSearch & search, const UINT32 offset);
USTATUS parseAmiDmiStore(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                         const UModelIndex & parent);

#endif // AMI_DMI_STORE_H
