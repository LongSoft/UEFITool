/* coreboot_gbb.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The block with the root key of Google's verified boot.
 */

#ifndef COREBOOT_GBB_H
#define COREBOOT_GBB_H

#include "../../basetypes.h"
#include "../../bytereader.h"
#include "../../crypto/sha2.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"
#include "coreboot_vboot.h"

struct ParserContext;
struct RawAreaSearch;

// Make sure we use right packing rules
#pragma pack(push, 1)

#define VBOOT_GBB_SIGNATURE     0x42424724UL // $GBB
#define VBOOT_GBB_MAJOR_VERSION 1

// The first minor version that has the hash of the hardware ID
#define VBOOT_GBB_HASH_VERSION 2

// The parts follow the header, in any order. Their offsets count from the start of the block
typedef struct VBOOT_GBB_HEADER_ {
    LE_UINT32 Signature;
    LE_UINT16 MajorVersion;
    LE_UINT16 MinorVersion;
    LE_UINT32 HeaderSize;
    LE_UINT32 Flags;
    LE_UINT32 HardwareIdOffset;
    LE_UINT32 HardwareIdSize;
    LE_UINT32 RootKeyOffset;
    LE_UINT32 RootKeySize;
    LE_UINT32 PicturesOffset;
    LE_UINT32 PicturesSize;
    LE_UINT32 RecoveryKeyOffset;
    LE_UINT32 RecoveryKeySize;
    UINT8 HardwareIdHash[SHA256_HASH_SIZE]; // Of its text without the zeros behind it
    UINT8 Reserved[48];
} VBOOT_GBB_HEADER;

// Restore previous packing rules
#pragma pack(pop)

// The size of the block at the offset with all of its parts, or 0 if there is none
UINT32 vbootGbbSize(RawAreaSearch & search, const UINT32 offset);
USTATUS parseVbootGbb(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                      const UModelIndex & parent);

// The root key of the block at the offset. Returns false if there is no block
bool readVbootRootKey(const ByteReader & reader, const UINT64 offset, VbootPublicKey & key);

#endif // COREBOOT_GBB_H
