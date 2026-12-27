/* ti_firmware.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The firmware and the configurations of Texas Instruments' USB-C controllers.
 */

#ifndef TI_FIRMWARE_H
#define TI_FIRMWARE_H

#include "../../basetypes.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

struct ParserContext;
struct RawAreaSearch;
// Make sure we use right packing rules
#pragma pack(push, 1)

// Firmware of older controllers is one block of code
#define TI_FIRMWARE_SIGNATURE       0xACE00001UL
#define TI_FIRMWARE_SIGNATURE2      0xFFFFFFFEUL
#define TI_FIRMWARE_MIN_CODE_OFFSET 0x80
#define TI_FIRMWARE_MAX_CODE_OFFSET 0x10000
#define TI_FIRMWARE_MIN_CODE_SIZE   0x100
#define TI_FIRMWARE_MAX_CODE_SIZE   0x100000
#define TI_FIRMWARE_NO_VERSION      0xFFFFFFFFUL // Erased

typedef struct TI_FIRMWARE_HEADER_ {
    LE_UINT32 Signature;
    LE_UINT32 Signature2;
    LE_UINT32 CodeOffset;
    LE_UINT32 CodeSize;
    LE_UINT32 Unknown[9];
    LE_UINT32 Version;
} TI_FIRMWARE_HEADER;

// For newer controllers it is a chain of blocks, the last of which is the configuration
#define TI_CHAIN_SIGNATURE 0xACEF0003UL
#define TI_MAX_BLOCKS      64 // Real firmware has 11 and the configuration

typedef struct TI_BLOCK_HEADER_ {
    LE_UINT16 Number;
    LE_UINT16 Size;
    LE_UINT16 Timeout;
    LE_UINT16 Address;
} TI_BLOCK_HEADER;

// The first block of a chain. Its number is how many blocks of data follow, and the hash covers the rest of it
typedef struct TI_CHAIN_HEADER_ {
    LE_UINT32 Signature;
    TI_BLOCK_HEADER Block;
    UINT8 Hash[SHA256_HASH_SIZE];
} TI_CHAIN_HEADER;

// The start of the data of a configuration block. The hash covers the data from the signature on
#define TI_CONFIGURATION_SIGNATURE 0xACEA0003UL
#define TI_CONFIGURATION_SIZE      0x800

typedef struct TI_CONFIGURATION_ {
    LE_UINT32 Zero;
    UINT8 Hash[SHA256_HASH_SIZE];
    LE_UINT32 Signature;
    LE_UINT16 Unknown;
    LE_UINT16 UsbVendorId;
    LE_UINT16 UsbProductId;
} TI_CONFIGURATION;

// A configuration also comes alone, with the signature once more in front and a hash of the whole block behind it
typedef struct TI_CONFIGURATION_HEADER_ {
    LE_UINT32 Signature;
    TI_BLOCK_HEADER Block;
    TI_CONFIGURATION Configuration;
} TI_CONFIGURATION_HEADER;

// Restore previous packing rules
#pragma pack(pop)

// The size of the firmware at the offset, or 0 if there is none
UINT32 tiFirmwareSize(RawAreaSearch & search, const UINT32 offset);
USTATUS parseTiFirmware(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                        const UModelIndex & parent);

// The size of the chain of blocks at the offset, or 0 if there is none
UINT32 tiChainSize(RawAreaSearch & search, const UINT32 offset);
USTATUS parseTiChain(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                     const UModelIndex & parent);

// The size of the configuration that stands alone at the offset, or 0 if there is none
UINT32 tiConfigurationSize(RawAreaSearch & search, const UINT32 offset);
USTATUS parseTiConfiguration(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                             const UModelIndex & parent);

#endif // TI_FIRMWARE_H
