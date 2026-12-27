/* qualcomm_var2.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Qualcomm's VAR2 stores of UEFI variables.
 */

#ifndef QUALCOMM_VAR2_H
#define QUALCOMM_VAR2_H

#include "../../basetypes.h"
#include "../../messages.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

struct ParserContext;
struct RawAreaSearch;

namespace Var2Messages {
enum Var2Message {
    PageChecksumInvalid = MessageFormats::Var2 + 1,
    StoreChecksumInvalid = MessageFormats::Var2 + 2,
    PagesDiffer = MessageFormats::Var2 + 3,
    GroupInvalid = MessageFormats::Var2 + 4,
    EntryInvalid = MessageFormats::Var2 + 5,
    StoreUnusable = MessageFormats::Var2 + 6,
};
}

// Make sure we use right packing rules
#pragma pack(push, 1)

#define DSTR_PAGE_SIGNATURE    0x72745344UL // DStr
#define DSTR_PAGE_SIZE         0x1000       // The flash is counted in pages of this size too
#define DSTR_UNKNOWN_DATA_SIZE 0x40

// The page in front of a store, which stands behind it once more
typedef struct DSTR_PAGE_HEADER_ {
    LE_UINT32 Signature;
    UINT8 VersionMinor;
    UINT8 VersionMajor;
    LE_UINT16 GenerationModulo4;
    LE_UINT32 Unknown; // 1 in all known pages
    LE_UINT16 StorePages;
    LE_UINT16 UsedPages;
    LE_UINT32 Generation; // Counts how often the store was written
    LE_UINT32 StoreCrc32; // Of the used bytes of the store
    LE_UINT32 Reserved[4];
    LE_UINT32 HeaderCrc32;                     // Of all fields in front of it
    UINT8 UnknownData[DSTR_UNKNOWN_DATA_SIZE]; // From version 1.5 on, and all zero when the store is empty
} DSTR_PAGE_HEADER;

#define VAR2_STORE_SIGNATURE     0x32524156UL // VAR2
#define VAR2_STORE_VERSION_MAJOR 2
#define VAR2_STORE_VERSION_MINOR 1

typedef struct VAR2_STORE_HEADER_ {
    LE_UINT32 Signature;
    LE_UINT16 VersionMajor;
    LE_UINT16 VersionMinor;
    LE_UINT32 UsedSize;   // With this header
    LE_UINT32 Size;       // Of the whole store
    LE_UINT32 Attributes; // Of all its variables
} VAR2_STORE_HEADER;

// The variables with one vendor GUID
typedef struct VAR2_GROUP_HEADER_ {
    LE_UINT32 Size; // With this header
    EFI_GUID VendorGuid;
    // The variables
} VAR2_GROUP_HEADER;

typedef struct VAR2_VARIABLE_HEADER_ {
    LE_UINT32 Size;     // With this header and all that follows
    UINT8 Leftovers[8]; // Of other data. The firmware doesn't clear them
    LE_UINT32 DataSize;
    LE_UINT16 NameSize; // In bytes, with the zero at the end
    // CHAR16 Name[];
    // UINT8 Data[DataSize]; aligned to 4 bytes from the start of the variable
    // VAR2_TIME Time; aligned in the same way, when the attributes ask for a time
} VAR2_VARIABLE_HEADER;

// The size of a variable counts this much of its name twice
#define VAR2_COUNTED_TWICE 2

typedef struct VAR2_TIME_ {
    UINT8 Reserved;
    UINT8 Second;
    UINT8 Minute;
    UINT8 Hour;
    UINT8 Day;
    UINT8 Month;
    LE_UINT16 Year;
} VAR2_TIME;

// Restore previous packing rules
#pragma pack(pop)

// The size of a store at the offset with the pages around it, or 0 if there is none. It begins with the page in
// front, or with the store itself where that page is damaged
UINT32 qualcommVar2Size(RawAreaSearch & search, const UINT32 offset);
USTATUS parseQualcommVar2(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                          const UModelIndex & parent);

#endif // QUALCOMM_VAR2_H
