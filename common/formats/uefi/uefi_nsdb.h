/* uefi_nsdb.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 EDK2's stores of default settings (NSDB).
 */

#ifndef UEFI_NSDB_H
#define UEFI_NSDB_H

#include "../../basetypes.h"
#include "../../iteminfo.h"
#include "../../messages.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

class ByteReader;
struct ParserContext;
struct RawAreaSearch;

namespace NsdbMessages {
enum NsdbMessage {
    RecordInvalid = MessageFormats::Nsdb + 1,
};
}

// Make sure we use right packing rules
#pragma pack(push, 1)

#define NSDB_STORE_SIGNATURE 0x4244534E // NSDB

typedef struct NSDB_STORE_HEADER_ {
    LE_UINT32 Signature;
    LE_UINT32 Length;    // Size of the store, including this header
    LE_UINT32 MaxLength; // Size of the buffer the store was built for
    LE_UINT32 Reserved;
    // NSDB_RECORD_HEADER Records[]; each aligned to 8 bytes
} NSDB_STORE_HEADER;

// A record gives the settings of a SKU for one set of defaults. The first one holds a variable store with all of
// them, the others hold the changes to it as UINT32s: an offset in that store in bits 23:0, its new byte in 31:24
#define NSDB_CHANGE_OFFSET_MASK 0xFFFFFF
#define NSDB_CHANGE_VALUE_SHIFT 24
typedef struct NSDB_RECORD_HEADER_ {
    LE_UINT32 DataSize; // Size of the record, including this header
    UINT8 HeaderSize;   // Size of the header after DataSize
    UINT8 Reserved[3];
    LE_UINT64 SkuId;
    LE_UINT16 DefaultId;
    UINT8 Reserved1[6];
} NSDB_RECORD_HEADER;

// A record can name more SKUs in a longer header, but no image is known to do that
#define NSDB_RECORD_HEADER_SIZE (sizeof(NSDB_RECORD_HEADER) - sizeof(UINT32))

// Restore previous packing rules
#pragma pack(pop)

// The size of the store at the offset, or 0 if there is none
UINT32 nsdbStoreSize(RawAreaSearch & search, const UINT32 offset);
USTATUS parseNsdbStore(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                       const UModelIndex & parent);

// For both forms of default settings: the size of the variable store at the offset, or 0 if there is none
UINT32 settingsStoreSize(const ByteReader & reader, const UINT64 offset);
// Parses the variable store at the start of an item's body and returns its item
UModelIndex parseSettingsStore(ParserContext & context, const UModelIndex & settings);
// The line below the changes that a list doesn't show, with a line break in front, or nothing
UString restOfChanges(const RowLimit & rows);
// A change to the byte at an offset of the store, with the variable it belongs to
UString settingsChangeText(const TreeModel* model, const UModelIndex & store, const UINT32 offset,
                           const UINT32 value);

#endif // UEFI_NSDB_H
