/* hp_volume_blocks.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of the $HS2, $HCS and $HSS blocks of HP: two signatures and a checksum of the volume they stand in.
 */

#ifndef HP_VOLUME_BLOCKS_H
#define HP_VOLUME_BLOCKS_H

#include "../../basetypes.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"
#include "hp_signature.h"

struct ParserContext;
struct RawAreaSearch;

// Make sure we use right packing rules
#pragma pack(push, 1)

// The files with the public keys: 100h bytes with the lowest one first for $HS2, and PEM texts for $HSS
extern const UByteArray HP_HS2_KEY_FILE_GUID;   // 69B6D35F-F052-4E73-9D07-19442EEB3F38
extern const UByteArray HP_HSS_KEY_FILE_GUID;   // 298CAC74-76C2-4705-8DD2-26E44664E93D
extern const UByteArray HP_HSS_KEY_FILE_GUID_2; // 9FF956FE-7E07-487B-ACAC-185EE6367EAC

#define HP_HS2_SIGNATURE 0x32534824UL // $HS2
#define HP_HCS_SIGNATURE 0x53434824UL // $HCS
#define HP_HSS_SIGNATURE 0x53534824UL // $HSS

// $HS2 and $HSS
typedef struct HP_VOLUME_SIGNATURE_BLOCK_ {
    LE_UINT32 Signature;
    UINT8 Zeros[12];
    EFI_GUID Guid; // Zeros in $HSS
    UINT8 RsaSignature[HP_SIGNATURE_SIZE];
} HP_VOLUME_SIGNATURE_BLOCK;

#define HP_VOLUME_CHECKSUM_NOT_SET 0

// $HCS
typedef struct HP_VOLUME_CHECKSUM_BLOCK_ {
    LE_UINT32 Signature;
    LE_UINT32 Checksum; // Makes the 32-bit words of the volume add up to 0
    UINT8 Zeros[8];
} HP_VOLUME_CHECKSUM_BLOCK;

// Restore previous packing rules
#pragma pack(pop)

// Finds the checksum block at the end of the volume that the bytes are, behind which only $HSS can stand
bool findHpVolumeChecksum(const UByteArray & volume, UINT32 & offset, HP_VOLUME_CHECKSUM_BLOCK & block);

// The size of the block at the offset, or 0 if there is none
UINT32 hpVolumeBlockSize(RawAreaSearch & search, const UINT32 offset);
USTATUS parseHpVolumeBlock(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                           const UModelIndex & parent);

// Verifies the blocks found, once the volumes are unpacked and the files with the keys are known
void verifyHpVolumeBlocks(ParserContext & context, const UModelIndex & root);

#endif // HP_VOLUME_BLOCKS_H
