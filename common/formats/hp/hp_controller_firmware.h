/* hp_controller_firmware.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The firmware of embedded controllers and Super I/O chips in HP's business PCs.
 */

#ifndef HP_CONTROLLER_FIRMWARE_H
#define HP_CONTROLLER_FIRMWARE_H

#include "../../basetypes.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

struct ParserContext;
struct RawAreaSearch;
// Make sure we use right packing rules
#pragma pack(push, 1)

// Every block starts with this signature and a type, which decides the layout
#define HP_CONTROLLER_SIGNATURE   0x16788761UL
#define HP_CONTROLLER_TYPE_LOADER 0x0000CCCCUL

// The loader of the newest type stands in front of the signed block it starts, and has no signature itself
typedef struct HP_CONTROLLER_LOADER_HEADER_ {
    LE_UINT32 Signature;
    LE_UINT32 Type;
    LE_UINT32 Unknown[2];
    LE_UINT32 LoadAddress;
    LE_UINT32 EntryPoint;
    LE_UINT32 CodeSize;
    LE_UINT32 Unknown2[9];
} HP_CONTROLLER_LOADER_HEADER;

// The load table of a signed block. Behind the code follow a small block and data, and the three sizes together
// with the header's give the size of the whole block
typedef struct HP_CONTROLLER_LOAD_TABLE_ {
    LE_UINT32 Version;
    LE_UINT32 LoadAddress;
    LE_UINT32 EntryPoint;
    LE_UINT32 CodeSize;
    LE_UINT32 SmallBlockSize;
    LE_UINT32 DataSize;
} HP_CONTROLLER_LOAD_TABLE;

// Four HSS public keys (RFC 8554) stand in the header of the newest type, and two HSS signatures, each made with
// one of them: one of the header up to the end of the keys, one of the load table and all behind it. Both sign
// the SHA-512 of their data
#define HP_CONTROLLER_HSS_UNKNOWN        0x18C // A UINT16 whose meaning isn't known
#define HP_CONTROLLER_HSS_KEY_OFFSET     0x18E
#define HP_CONTROLLER_HSS_KEY_SIZE       60
#define HP_CONTROLLER_HSS_KEYS           4
#define HP_CONTROLLER_HSS_KEYS_SIGNATURE 0x27E // Also the end of the data it signs
#define HP_CONTROLLER_HSS_CODE_KEY_MASK  0x18CE // A UINT16, its bits 0 to 2 for the keys 2 to 4
#define HP_CONTROLLER_HSS_CODE_SIGNATURE 0x18D0
#define HP_CONTROLLER_HSS_SIGNATURE_SIZE 0x1350

// The parts the firmware loads later, a trace dictionary among them, follow the signed block or lie in its code
// area. The tags are stored backwards, and most have the top bit of their first letter set
#define HP_CONTROLLER_PARTS_SIGNATURE 0x4C4F4144UL // "LOAD", stored as "DAOL"
#define HP_CONTROLLER_PARTS_MAX_COUNT 64

typedef struct HP_CONTROLLER_PARTS_HEADER_ {
    LE_UINT32 Signature;
    LE_UINT32 Count;
} HP_CONTROLLER_PARTS_HEADER;

// Each part starts with its own header, and the offset counts from the start of the parts
typedef struct HP_CONTROLLER_PART_HEADER_ {
    LE_UINT32 Tag;
    LE_UINT32 Offset;
    LE_UINT32 Size;
} HP_CONTROLLER_PART_HEADER;

// Restore previous packing rules
#pragma pack(pop)

// The size of the signed block at the offset, or 0 if there is none
UINT32 hpControllerFirmwareSize(RawAreaSearch & search, const UINT32 offset);
USTATUS parseHpControllerFirmware(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                                  const UModelIndex & parent);

// The size of the loader at the offset, or 0 if there is none
UINT32 hpControllerLoaderSize(RawAreaSearch & search, const UINT32 offset);
USTATUS parseHpControllerLoader(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                                const UModelIndex & parent);

// The size of the parts with their headers at the offset, or 0 if there is none
UINT32 hpControllerPartsSize(RawAreaSearch & search, const UINT32 offset);
USTATUS parseHpControllerParts(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                               const UModelIndex & parent);

// The HSS public keys in the header of a signed block, one after the other, or no bytes if its type has none
UByteArray hpControllerHssKeys(const UByteArray & header);

// The number of the key that made an HSS signature, from 1, or 0 if none did
struct HpHssSignature {
    UINT32 key;
    bool verified;
};

// Tries each of the keys of hpControllerHssKeys, as a signature doesn't name its own
HpHssSignature verifyHpHssSignature(const UByteArray & keys, const UByteArray & signature,
                                    const UByteArray & signedData);

#endif // HP_CONTROLLER_FIRMWARE_H
