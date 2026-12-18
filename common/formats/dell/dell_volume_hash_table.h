/* dell_volume_hash_table.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The hashes of the volumes in Dell's images.
 */

#ifndef DELL_VOLUME_HASH_TABLE_H
#define DELL_VOLUME_HASH_TABLE_H

#include "../../basetypes.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

struct ParserContext;
struct RawAreaSearch;

// Make sure we use right packing rules
#pragma pack(push, 1)

// The signature, then the hashes of one volume after another. Bytes FFh follow the last ones
#define DELL_VOLUME_HASH_TABLE_SIGNATURE 0x5F5F5354484D5F5FULL // __MHTS__

typedef struct DELL_VOLUME_HASHES_ {
    UINT8 Sha1[20];
    UINT8 Sha256[32];
    UINT8 Sha384[48];
    UINT8 Sha512[64];
} DELL_VOLUME_HASHES;

// Restore previous packing rules
#pragma pack(pop)

// The size of the table at the offset, or 0 if there is none
UINT32 dellVolumeHashTableSize(RawAreaSearch & search, const UINT32 offset);
USTATUS parseDellVolumeHashTable(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                                 const UModelIndex & parent);

// Finds the volumes that the tables hold the hashes of
void verifyDellVolumeHashTables(ParserContext & context);

#endif // DELL_VOLUME_HASH_TABLE_H
