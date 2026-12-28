/* phoenix_evsa.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The EVSA stores of Phoenix firmware, which hold the UEFI variables.
 */

#ifndef PHOENIX_EVSA_H
#define PHOENIX_EVSA_H

#include "../../basetypes.h"
#include "../../messages.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

struct ParserContext;

struct RawAreaSearch;

// A file with the default settings, which firmware only reads
extern const UByteArray PHOENIX_EVSA_FILE_GUID; // DAB78572-E8D1-4C3F-9A1E-F27E9CAF686D

namespace EvsaMessages {
enum EvsaMessage {
    GuidAndNameInvalid = MessageFormats::Evsa + 1,
    GuidInvalid = MessageFormats::Evsa + 2,
    NameInvalid = MessageFormats::Evsa + 3,
    Unreadable = MessageFormats::Evsa + 4,
    ChecksumInvalid = MessageFormats::Evsa + 5,
    EntryChecksumInvalid = MessageFormats::Evsa + 6,
};
}

// Make sure we use right packing rules
#pragma pack(push, 1)

// Every entry begins with this header. So does the store, whose header looks like a first entry. Any other type
// ends the entries
typedef struct EVSA_ENTRY_HEADER_ {
    UINT8 Type;
    UINT8 Checksum; // Makes the sum of the bytes behind it zero
    LE_UINT16 Size; // Of the entry, or anything if it has an extended header
} EVSA_ENTRY_HEADER;
#define EVSA_ENTRY_TYPE_STORE        0xEC
#define EVSA_ENTRY_TYPE_GUID1        0xED
#define EVSA_ENTRY_TYPE_GUID2        0xE1
#define EVSA_ENTRY_TYPE_NAME1        0xEE
#define EVSA_ENTRY_TYPE_NAME2        0xE2
#define EVSA_ENTRY_TYPE_DATA1        0xEF
#define EVSA_ENTRY_TYPE_DATA2        0xE3
#define EVSA_ENTRY_TYPE_DATA_INVALID 0x83

typedef struct EVSA_STORE_ENTRY_ {
    EVSA_ENTRY_HEADER Header;
    LE_UINT32 Signature;
    LE_UINT32 Attributes;
    LE_UINT32 StoreSize;
    LE_UINT32 Reserved;
} EVSA_STORE_ENTRY;
#define EVSA_STORE_SIGNATURE 0x41535645UL // EVSA
// The type and the size of the first entry, which the search looks for
#define EVSA_STORE_START      0x001400ECUL
#define EVSA_STORE_START_MASK 0xFFFF00FFUL

typedef struct EVSA_GUID_ENTRY_ {
    EVSA_ENTRY_HEADER Header;
    LE_UINT16 GuidId;
    // The GUID follows
} EVSA_GUID_ENTRY;

typedef struct EVSA_NAME_ENTRY_ {
    EVSA_ENTRY_HEADER Header;
    LE_UINT16 VarId;
    // The name follows in UCS-2
} EVSA_NAME_ENTRY;

// The GUID and the name of a variable are entries of their own, wherever they are in the store
typedef struct EVSA_DATA_ENTRY_ {
    EVSA_ENTRY_HEADER Header;
    LE_UINT16 GuidId;
    LE_UINT16 VarId;
    LE_UINT32 Attributes;
} EVSA_DATA_ENTRY;
#define EVSA_DATA_EXTENDED_HEADER 0x10000000UL // The attribute of an entry with this header

typedef struct EVSA_DATA_ENTRY_EXTENDED_ {
    EVSA_DATA_ENTRY Entry;
    LE_UINT32 DataSize;
} EVSA_DATA_ENTRY_EXTENDED;

// Restore previous packing rules
#pragma pack(pop)

// The size of the store at the offset, or 0 if there is none or it is damaged
UINT32 phoenixEvsaSize(RawAreaSearch & search, const UINT32 offset);
USTATUS parsePhoenixEvsa(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                         const UModelIndex & parent);

#endif // PHOENIX_EVSA_H
