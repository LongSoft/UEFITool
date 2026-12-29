/* dell_dvar.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Dell's stores of variables (DVAR).
 */

#ifndef DELL_DVAR_H
#define DELL_DVAR_H

#include "../../basetypes.h"
#include "../../messages.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

struct ParserContext;
struct RawAreaSearch;

namespace DvarMessages {
enum DvarMessage {
    EntryStateUnknown = MessageFormats::Dvar + 1,
    EntryFlagsUnknown = MessageFormats::Dvar + 2,
    EntryTypeUnknown = MessageFormats::Dvar + 3,
    NamespaceGuidInvalid = MessageFormats::Dvar + 4,
    EntryCutShort = MessageFormats::Dvar + 5,
};
}

// Make sure we use right packing rules
#pragma pack(push, 1)

#define DVAR_STORE_SIGNATURE 0x52415644 // DVAR

// All numbers are stored inverted, so a blank flash reads as zeros: those whose names end with C
typedef struct _DVAR_STORE_HEADER {
    LE_UINT32 Signature;
    LE_UINT32 StoreSizeC; // Of the store, with this header
    UINT8 StateC;
    // The entries follow, each with a DVAR_ENTRY_HEADER
} DVAR_STORE_HEADER;

// An image can have two stores: the active one, and an inactive one with an older copy
#define DVAR_STORE_STATE_ERASED       0x80
#define DVAR_STORE_STATE_ACTIVATING   0x81
#define DVAR_STORE_STATE_ACTIVE       0x83
#define DVAR_STORE_STATE_DEACTIVATING 0x87
#define DVAR_STORE_STATE_INACTIVE     0x8F

// A blank byte in place of the state ends the entries
typedef struct _DVAR_ENTRY_HEADER {
    UINT8 StateC;
    UINT8 FlagsC;
    UINT8 TypeC;
    UINT8 AttributesC;
    UINT8 NamespaceIdC;
    // The rest is variable depending on Flags and Types
    // EFI_GUID NamespaceGuid;
    // UINT8 or UINT16 NameId, or UINT8 NameSize and NameSize characters;
    // UINT8 or UINT16 DataSize;
    // UINT8 Data[DataSize];
} DVAR_ENTRY_HEADER;

#define DVAR_ENTRY_STATE_STORING  0x01
#define DVAR_ENTRY_STATE_STORED   0x05
#define DVAR_ENTRY_STATE_DELETING 0x15
#define DVAR_ENTRY_STATE_DELETED  0x55

// The name is an ID, or a string of plain characters after a UINT8 length
#define DVAR_ENTRY_FLAG_NAME_STRING 0x01
#define DVAR_ENTRY_FLAG_NAME_ID     0x02
// This kind of variables is used to store namespace guids, the "deleted" state for them is ignored
#define DVAR_ENTRY_FLAG_NAMESPACE_GUID 0x04
// The data isn't current. The layout stays the same
#define DVAR_ENTRY_FLAG_DATA_STALE 0x10

// Bit 0 stands for a data size of 16 bits, bit 2 for a name ID of 16 bits. Entries with a string for a name have
// the first two of these types
#define DVAR_ENTRY_TYPE_NAME_ID_8_DATA_SIZE_8   0x00 // Both NameId and DataSize are UINT8
#define DVAR_ENTRY_TYPE_DATA_SIZE_16            0x01 // DataSize is UINT16, there is no NameId
#define DVAR_ENTRY_TYPE_NAME_ID_16_DATA_SIZE_8  0x04 // NameId is UINT16, DataSize is UINT8
#define DVAR_ENTRY_TYPE_NAME_ID_16_DATA_SIZE_16 0x05 // Both NameId and DataSize are UINT16

// Restore previous packing rules
#pragma pack(pop)

// What the variable with an ID for a name is, or an empty text when that isn't known. The ID of a namespace
// differs from image to image, so only its GUID tells which one it is
const char* dellDvarName(const EFI_GUID & space, const UINT32 nameId);

// The size of the store at the offset, or 0 if there is none
UINT32 dellDvarSize(RawAreaSearch & search, const UINT32 offset);
USTATUS parseDellDvar(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                      const UModelIndex & parent);

#endif // DELL_DVAR_H
