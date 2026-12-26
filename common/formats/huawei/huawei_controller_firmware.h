/* huawei_controller_firmware.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The firmware of embedded controllers in Huawei's laptops, and the table in front of it.
 */

#ifndef HUAWEI_CONTROLLER_FIRMWARE_H
#define HUAWEI_CONTROLLER_FIRMWARE_H

#include "../../basetypes.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

struct ParserContext;
struct RawAreaSearch;
// Make sure we use right packing rules
#pragma pack(push, 1)

#define HUAWEI_SIGNATURE_SIZE 8

// The table in front of one or two copies of the firmware
#define HUAWEI_AREA_SIGNATURE  0x726100E1UL                       // The first bytes of the one below
#define HUAWEI_AREA_SIGNATURE2 "\xE1\x00\x61\x72\x65\x61\x20\x01" // area
#define HUAWEI_AREA_SIZE       0x1000

// What newer firmware begins with: the area table, the firmware and room behind it follow. Addresses are offsets
// in the flash chip
#define HUAWEI_PACKAGE_SIGNATURE  0x6B7000E1UL
#define HUAWEI_PACKAGE_SIGNATURE2 "\xE1\x00\x70\x6B\x68\x65\x64\x01" // pkhed

typedef struct HUAWEI_PACKAGE_HEADER_ {
    char Signature[HUAWEI_SIGNATURE_SIZE];
    LE_UINT32 HeaderChecksum; // Covers the header from here on
    LE_UINT32 Unknown;
    LE_UINT32 AreaAddress;
    LE_UINT32 AreaSize;
    LE_UINT32 FirmwareAddress;
    LE_UINT32 FirmwareSize;  // With the room behind it
    LE_UINT32 SecondAddress; // Of data that begin with E1 00 "cryp2"
    LE_UINT32 SecondSize;
    LE_UINT32 FirmwareChecksum; // Covers the area table, the firmware and the room
} HUAWEI_PACKAGE_HEADER;

typedef struct HUAWEI_AREA_TABLE_ {
    char Signature[HUAWEI_SIGNATURE_SIZE];
    UINT8 Reserved[0x20];
    LE_UINT32 Unknown[2];
    LE_UINT32 CopyDistance; // Between the starts of the two copies
    LE_UINT32 Unknown2[4];
    UINT8 Hash[SHA256_HASH_SIZE]; // Covers the table up to here
} HUAWEI_AREA_TABLE;

// The one behind a package header has fewer fields, and nothing between it and the firmware
typedef struct HUAWEI_SHORT_AREA_TABLE_ {
    char Signature[HUAWEI_SIGNATURE_SIZE];
    UINT8 Reserved[0x20];
    LE_UINT32 LoadAddress; // Of the firmware in the memory of the controller
    LE_UINT32 FirmwareSize;
    UINT8 Hash[SHA256_HASH_SIZE]; // Covers the table up to here
} HUAWEI_SHORT_AREA_TABLE;

#define HUAWEI_FIRMWARE_SIGNATURE  0x6D6900E1UL
#define HUAWEI_FIRMWARE_SIGNATURE2 "\xE1\x00\x69\x6D\x61\x67\x65\x01" // image
#define HUAWEI_FIRMWARE_MIN_SIZE   0x10000
#define HUAWEI_FIRMWARE_MAX_SIZE   0x100000
#define HUAWEI_KEY_SIZE            0x200 // The largest one
#define HUAWEI_SHORT_KEY_SIZE      0x180

// Two fields verify the firmware and the header. Each holds an RSASSA-PSS signature when the header has an
// exponent for it, and a SHA256 hash otherwise. The one of the header covers what is between its key and the end
// of the header, so also the key of the other one. A short key has zeros in front of it, a short signature behind
typedef struct HUAWEI_FIRMWARE_HEADER_ {
    char Signature[HUAWEI_SIGNATURE_SIZE];
    UINT8 Reserved[0x20];
    LE_UINT32 Size;                    // Of everything behind this field
    UINT8 FirmwareVerification[HUAWEI_KEY_SIZE]; // Covers everything behind this field
    UINT8 HeaderVerification[HUAWEI_KEY_SIZE];
    UINT8 HeaderKey[HUAWEI_KEY_SIZE];
    UINT8 HeaderExponent[4]; // Both keys and exponents are big-endian
    UINT8 Unknown[8];
    UINT8 FirmwareKey[HUAWEI_KEY_SIZE];
    UINT8 FirmwareExponent[4];
} HUAWEI_FIRMWARE_HEADER;

// Restore previous packing rules
#pragma pack(pop)

// The size of the package at the offset, up to the end of the room for the firmware, or 0 if there is none
UINT32 huaweiPackageSize(RawAreaSearch & search, const UINT32 offset);
USTATUS parseHuaweiPackage(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                           const UModelIndex & parent);

// The size of the table at the offset, or 0 if there is none
UINT32 huaweiAreaTableSize(RawAreaSearch & search, const UINT32 offset);
USTATUS parseHuaweiAreaTable(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                             const UModelIndex & parent);

// The size of a copy of the firmware at the offset, or 0 if there is none
UINT32 huaweiControllerFirmwareSize(RawAreaSearch & search, const UINT32 offset);
USTATUS parseHuaweiControllerFirmware(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                                      const UModelIndex & parent);

#endif // HUAWEI_CONTROLLER_FIRMWARE_H
