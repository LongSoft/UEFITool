/* uefi_ftw.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The stores for fault tolerant writes (FTW).
 */

#ifndef UEFI_FTW_H
#define UEFI_FTW_H

#include "../../basetypes.h"
#include "../../messages.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

struct ParserContext;
struct RawAreaSearch;

namespace FtwMessages {
enum FtwMessage {
    SizeUnknown = MessageFormats::Ftw + 1,
    RunsPastVolume = MessageFormats::Ftw + 2,
    CutShort = MessageFormats::Ftw + 3,
    ChecksumInvalid = MessageFormats::Ftw + 4,
};
}

// Make sure we use right packing rules
#pragma pack(push, 1)

// A store begins with one of these GUIDs, or with the one of its volume, NVRAM_MAIN_STORE_VOLUME_GUID
extern const UByteArray EDKII_WORKING_BLOCK_SIGNATURE_GUID; // 9E58292B-7C68-497D-0ACE-6500FD9F1B95
extern const UByteArray VSS2_WORKING_BLOCK_SIGNATURE_GUID;  // 9E58292B-7C68-497D-A0CE-6500FD9F1B95
// The first four bytes of the GUIDs
#define FTW_WORKING_BLOCK_VALUE 0x9E58292BUL
#define FTW_MAIN_STORE_VALUE    0xFFF12B8DUL

// The bits of State: 0 makes the block valid, or marks it as invalid before it is replaced. The rest is reserved
#define EFI_FAULT_TOLERANT_WORKING_BLOCK_VALID   0x1
#define EFI_FAULT_TOLERANT_WORKING_BLOCK_INVALID 0x2

// The size of the queue has 4 or 8 bytes, and nothing says which. The header and the queue fill whole units of 16
// bytes, so the size itself tells the header it is for
typedef struct EFI_FAULT_TOLERANT_WORKING_BLOCK_HEADER32_ {
    EFI_GUID Signature;
    LE_UINT32 Crc; // Crc32 of the header with all bits of Crc and the two bits of State set
    UINT8 State;
    UINT8 Reserved[3];
    LE_UINT32 WriteQueueSize; // Size of the FTW block without the header
    //UINT8   WriteQueue[WriteQueueSize];
} EFI_FAULT_TOLERANT_WORKING_BLOCK_HEADER32;

typedef struct EFI_FAULT_TOLERANT_WORKING_BLOCK_HEADER64_ {
    EFI_GUID Signature;
    LE_UINT32 Crc; // Crc32 of the header with all bits of Crc and the two bits of State set
    UINT8 State;
    UINT8 Reserved[3];
    LE_UINT64 WriteQueueSize; // Size of the FTW block without the header
    //UINT8   WriteQueue[WriteQueueSize];
} EFI_FAULT_TOLERANT_WORKING_BLOCK_HEADER64;
#define FTW_SIZE_UNIT 0x10

// Restore previous packing rules
#pragma pack(pop)

// The size of the store at the offset up to the end of the data, or 0 if there is none
UINT32 ftwStoreSize(RawAreaSearch & search, const UINT32 offset);
USTATUS parseFtwStore(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                      const UModelIndex & parent);

#endif // UEFI_FTW_H
