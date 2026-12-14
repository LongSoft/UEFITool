/* controllerfirmware.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The layouts of embedded controller firmware that vendors keep next to the BIOS. The controller reads it from the
 flash itself, so no file system holds it and only its own headers tell where it starts and ends.
 */

#ifndef CONTROLLERFIRMWARE_H
#define CONTROLLERFIRMWARE_H

#include "basetypes.h"
#include "ubytearray.h"

// Make sure we use right packing rules
#pragma pack(push, 1)

// Every block of HP controller firmware starts with this signature and a type, which decides the layout
#define HP_CONTROLLER_SIGNATURE    0x16788761UL
#define HP_CONTROLLER_TYPE_LOADER  0x0000CCCCUL
#define HP_CONTROLLER_RSA_EXPONENT 0x10001

// The loader of the newest type stands in front of the signed block it starts, and has no signature itself
typedef struct HP_CONTROLLER_LOADER_HEADER_ {
    UINT32 Signature;
    UINT32 Type;
    UINT32 Unknown[2];
    UINT32 LoadAddress;
    UINT32 EntryPoint;
    UINT32 CodeSize;
    UINT32 Unknown2[9];
} HP_CONTROLLER_LOADER_HEADER;

// The load table of a signed block. Behind the code follow a small block and data, and the three sizes together
// with the header's give the size of the whole block
typedef struct HP_CONTROLLER_LOAD_TABLE_ {
    UINT32 Version;
    UINT32 LoadAddress;
    UINT32 EntryPoint;
    UINT32 CodeSize;
    UINT32 SmallBlockSize;
    UINT32 DataSize;
} HP_CONTROLLER_LOAD_TABLE;

// Four HSS public keys (RFC 8554) stand in the header of the newest type
#define HP_CONTROLLER_HSS_KEY_OFFSET 0x18E
#define HP_CONTROLLER_HSS_KEY_SIZE   60
#define HP_CONTROLLER_HSS_KEY_COUNT  4

// The parts the firmware loads later, a trace dictionary among them, follow the signed block or lie in its code
// area. The tags are stored backwards, and most have the top bit of their first letter set
#define HP_CONTROLLER_PARTS_SIGNATURE 0x4C4F4144UL // "LOAD", stored as "DAOL"
#define HP_CONTROLLER_PARTS_MAX_COUNT 64

typedef struct HP_CONTROLLER_PARTS_HEADER_ {
    UINT32 Signature;
    UINT32 Count;
} HP_CONTROLLER_PARTS_HEADER;

// Each part starts with its own header, and the offset counts from the start of the parts
typedef struct HP_CONTROLLER_PART_HEADER_ {
    UINT32 Tag;
    UINT32 Offset;
    UINT32 Size;
} HP_CONTROLLER_PART_HEADER;

// Restore previous packing rules
#pragma pack(pop)

// Whether controller firmware may start with this value, which the raw area search checks at every offset
inline bool isControllerFirmwareSignature(const UINT32 signature)
{
    return signature == HP_CONTROLLER_SIGNATURE || signature == HP_CONTROLLER_PARTS_SIGNATURE;
}

// The size of the controller firmware at the given offset, or 0 if there is none or it doesn't fit into the data
UINT32 controllerFirmwareSize(const UByteArray & data, const UINT32 offset);

#endif // CONTROLLERFIRMWARE_H
