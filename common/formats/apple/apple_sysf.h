/* apple_sysf.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Apple's SysF and Diag stores, which keep variables outside of the UEFI ones.
 */

#ifndef APPLE_SYSF_H
#define APPLE_SYSF_H

#include "../../basetypes.h"
#include "../../messages.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

struct ParserContext;
struct RawAreaSearch;

namespace SysfMessages {
enum SysfMessage {
    Unreadable = MessageFormats::Sysf + 1,
    ChecksumInvalid = MessageFormats::Sysf + 2,
};
}

// Make sure we use right packing rules
#pragma pack(push, 1)

#define APPLE_SYSF_STORE_SIGNATURE 0x73797346 // Fsys
#define APPLE_DIAG_STORE_SIGNATURE 0x64696147 // Gaid
// The variables follow the header, then zeros, and the CRC32 of all that in the last 4 bytes of the store
typedef struct APPLE_SYSF_STORE_HEADER_ {
    LE_UINT32 Signature;
    UINT8 Unknown;
    LE_UINT32 Unknown1;
    LE_UINT16 Size; // Of the whole store
} APPLE_SYSF_STORE_HEADER;

// A variable is a byte with the length of its name, the name, the size of its data in 2 bytes and the data. The
// last one is named "EOF" and ends with its name
#define APPLE_SYSF_NAME_LENGTH_MASK 0x7F
#define APPLE_SYSF_INVALID_FLAG     0x80
#define APPLE_SYSF_LAST_NAME        "EOF"

// Restore previous packing rules
#pragma pack(pop)

// The size of the store at the offset, or 0 if there is none or it is damaged
UINT32 appleSysfStoreSize(RawAreaSearch & search, const UINT32 offset);
USTATUS parseAppleSysfStore(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                            const UModelIndex & parent);

#endif // APPLE_SYSF_H
