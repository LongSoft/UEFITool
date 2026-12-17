/* asus_controller_firmware.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The firmware of controllers in ASUS's handhelds, in parts.
 */

#ifndef ASUS_CONTROLLER_FIRMWARE_H
#define ASUS_CONTROLLER_FIRMWARE_H

#include "../../basetypes.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

struct ParserContext;
struct RawAreaSearch;
// Make sure we use right packing rules
#pragma pack(push, 1)

// The parts have the same header, but something else to verify them by behind their data
#define ASUS_CONTROLLER_SIGNED        0x524C544BUL // KTLR
#define ASUS_CONTROLLER_CHECKSUM      0x33353936UL // 6953
#define ASUS_CONTROLLER_HASHED        0x31313935UL // 5911
#define ASUS_CONTROLLER_MIN_DATA_SIZE 0x1000
#define ASUS_CONTROLLER_MAX_DATA_SIZE 0x100000
// All of them load into the first megabyte from here on
#define ASUS_CONTROLLER_LOAD_ADDRESS      0x20000000UL
#define ASUS_CONTROLLER_LOAD_ADDRESS_MASK 0xFFF00000UL

typedef struct ASUS_CONTROLLER_HEADER_ {
    LE_UINT32 Signature;
    LE_UINT32 LoadAddress;
    LE_UINT16 HeaderSize;
    LE_UINT16 Zero;
    LE_UINT32 DataSize;
    LE_UINT32 Flags;
    UINT8 VersionMajor; // All of the version is FFh when there is none
    UINT8 VersionMinor;
    LE_UINT16 VersionRevision;
    LE_UINT32 VersionBuild;
    LE_UINT32 Unknown;
} ASUS_CONTROLLER_HEADER;

// What follows the data of the signed part: the hash of the header and the data, an RSA key and an RSASSA-PSS
// signature of the same range, all big-endian
#define ASUS_CONTROLLER_TRAILER_SIGNATURE 0x6907
#define ASUS_CONTROLLER_TRAILER_HASH      0x10
#define ASUS_CONTROLLER_TRAILER_KEY       0x02
#define ASUS_CONTROLLER_TRAILER_SIGNED    0x20

typedef struct ASUS_CONTROLLER_TRAILER_ {
    LE_UINT16 Signature;
    LE_UINT16 Size;
    LE_UINT16 HashType;
    LE_UINT16 HashSize;
    UINT8 Hash[SHA256_HASH_SIZE];
    LE_UINT16 KeyType;
    LE_UINT16 KeySize;
    UINT8 KeyHeader[9];
    UINT8 Modulus[0x100];
    UINT8 ExponentHeader[2];
    UINT8 Exponent[3];
    LE_UINT16 SignatureType;
    LE_UINT16 SignatureSize;
    UINT8 SignatureBytes[0x100];
} ASUS_CONTROLLER_TRAILER;

// Restore previous packing rules
#pragma pack(pop)

// The size of the part at the offset, or 0 if there is none
UINT32 asusControllerFirmwareSize(RawAreaSearch & search, const UINT32 offset);
USTATUS parseAsusControllerFirmware(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                                    const UModelIndex & parent);

#endif // ASUS_CONTROLLER_FIRMWARE_H
