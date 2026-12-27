/* lenovo_lenv.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Lenovo's LENV stores of settings.
 */

#ifndef LENOVO_LENV_H
#define LENOVO_LENV_H

#include "../../basetypes.h"
#include "../../messages.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"
#include "../../ustring.h"

struct ParserContext;
struct RawAreaSearch;

namespace LenvMessages {
enum LenvMessage {
    ChecksumInvalid = MessageFormats::Lenv + 1,
    RecordTooBig = MessageFormats::Lenv + 2,
    RecordCountDiffers = MessageFormats::Lenv + 3,
};
}

// Make sure we use right packing rules
#pragma pack(push, 1)

#define LENV_STORE_SIGNATURE 0x564E454C // LENV
#define LENV_STORE_COPY_SIZE 0x1000     // The copy has no field for it

// The records after the header are XORed with Key, and Checksum is the 16-bit sum of the stored bytes after the
// header. A store never written holds a header of zeros after the signature, then erased bytes
typedef struct LENV_STORE_HEADER_ {
    LE_UINT32 Signature;
    LE_UINT32 Sequence;
    LE_UINT16 OldCount; // The number of records in stores of the older form, another number in the newer one
    LE_UINT16 NewCount; // The number of records in stores of the newer form, 0 in the older one
    UINT8 Reserved;
    UINT8 Key;
    LE_UINT16 Checksum;
} LENV_STORE_HEADER;

#define LENV_RECORD_LOCKED 0x00000001 // The firmware refuses to change the record

typedef struct LENV_RECORD_HEADER_ {
    EFI_GUID Guid;
    LE_UINT32 DataSize;
    LE_UINT32 Attributes;
    // UINT8 Data[DataSize];
} LENV_RECORD_HEADER;

// Software licensing data as Microsoft's MSDM ACPI table holds it, a Windows product key
#define MSDM_DATA_VERSION    1
#define MSDM_DATA_TYPE_KEY   1
#define MSDM_DATA_KEY_LENGTH 29
typedef struct MSDM_DATA_ {
    LE_UINT32 Version;
    LE_UINT32 Reserved;
    LE_UINT32 DataType;
    LE_UINT32 DataReserved;
    LE_UINT32 DataLength;
    CHAR8 Data[MSDM_DATA_KEY_LENGTH];
} MSDM_DATA;

// Restore previous packing rules
#pragma pack(pop)

// What a record holds by its GUID, or an empty text when that isn't known
UString lenvRecordName(const EFI_GUID & guid);

// The size of the copy of a store at the offset, or 0 if there is none
UINT32 lenovoLenvStoreSize(RawAreaSearch & search, const UINT32 offset);
USTATUS parseLenovoLenvStore(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                             const UModelIndex & parent);

#endif // LENOVO_LENV_H
