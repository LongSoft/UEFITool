/* dell_record_table.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Dell's record table.
 */

#ifndef DELL_RECORD_TABLE_H
#define DELL_RECORD_TABLE_H

#include "../../basetypes.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

struct ParserContext;
struct RawAreaSearch;

// Make sure we use right packing rules
#pragma pack(push, 1)

// Dell's volume of hash tables
extern const UByteArray DELL_HASH_TABLE_VOLUME_GUID; // 41218296-CE80-41FC-BDF3-001CBD0395C7

// The records aren't known. The table has no signature, but holds the GUID of the volume it lies in
#define DELL_RECORD_TABLE_GUID_VALUE  0x41218296UL // The first field of the GUID
#define DELL_RECORD_TABLE_GUID_OFFSET 0x3E
#define DELL_RECORD_SIZE              0x30

typedef struct DELL_RECORD_TABLE_HEADER_ {
    UINT8 Unknown[DELL_RECORD_TABLE_GUID_OFFSET];
    EFI_GUID VolumeGuid;
    UINT8 Unknown2[0x10];
    LE_UINT32 RecordOffset; // In the flash
    LE_UINT32 RecordsSize;
    UINT8 Unknown3[0x0C];
    LE_UINT16 RecordCount;
    UINT8 Unknown4[0x0A];
} DELL_RECORD_TABLE_HEADER;

// Restore previous packing rules
#pragma pack(pop)

// The size of the table at the offset, or 0 if there is none
UINT32 dellRecordTableSize(RawAreaSearch & search, const UINT32 offset);
USTATUS parseDellRecordTable(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                             const UModelIndex & parent);

#endif // DELL_RECORD_TABLE_H
