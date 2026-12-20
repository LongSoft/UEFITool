/* hp_hash_table_signature.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The signatures of HP's flash hash table, two pages behind it.
 */

#ifndef HP_HASH_TABLE_SIGNATURE_H
#define HP_HASH_TABLE_SIGNATURE_H

#include "../../basetypes.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"
#include "hp_controller_firmware.h"
#include "hp_range_table.h"

struct ParserContext;
struct RawAreaSearch;

// Make sure we use right packing rules
#pragma pack(push, 1)

// Two signatures and a public key follow the header. The HSS one stands in it like in the controller firmware,
// big-endian, and the RSA one and its key with the lowest byte first
#define HP_HASH_TABLE_SIGNATURE_STORES 3
typedef struct HP_HASH_TABLE_SIGNATURE_HEADER_ {
    LE_UINT32 Reserved[3];
    CHAR8 Platform[16];
    LE_UINT32 Year;
    LE_UINT16 Month;
    LE_UINT16 Day;
    LE_UINT32 VersionMiddle;
    LE_UINT32 VersionLast;
    LE_UINT32 Unknown;
    LE_UINT32 VersionFirst;
    CHAR8 Revision[40]; // Hexadecimal digits
    HP_RANGE UnknownRange;
    UINT8 Unknown2;
    HP_RANGE UnknownRange2;
    UINT8 Unknown3[81];
    HP_RANGE Stores[HP_HASH_TABLE_SIGNATURE_STORES];
    UINT8 Unknown4[4];
    UINT8 HssKeyMask; // Its bits 0 to 2 are for the keys 2 to 4 of the controller firmware
} HP_HASH_TABLE_SIGNATURE_HEADER;

// Restore previous packing rules
#pragma pack(pop)

#define HP_HASH_TABLE_SIGNATURE_DISTANCE 0x2000 // It stands this far behind the start of its table
#define HP_HASH_TABLE_SIGNATURE_SIZE                                                                              \
    (UINT32)(                                                                                                     \
        sizeof(HP_HASH_TABLE_SIGNATURE_HEADER) + HP_CONTROLLER_HSS_SIGNATURE_SIZE + 2 * HP_RANGE_SIGNATURE_3072)
// The type of the one-time signature is what marks it, behind the number of levels and that of the leaf
#define HP_HASH_TABLE_SIGNATURE_VALUE        0x02000000U
#define HP_HASH_TABLE_SIGNATURE_VALUE_OFFSET (UINT32)(sizeof(HP_HASH_TABLE_SIGNATURE_HEADER) + 8)

// The size of the signatures with their header at the offset, or 0 if there are none
UINT32 hpHashTableSignatureSize(RawAreaSearch & search, const UINT32 offset);
USTATUS parseHpHashTableSignature(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                                  const UModelIndex & parent);

// Verifies the signatures of all tables with the keys of the controller firmware in the image
void verifyHpHashTableSignatures(ParserContext & context);

#endif // HP_HASH_TABLE_SIGNATURE_H
