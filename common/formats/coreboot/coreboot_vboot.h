/* coreboot_vboot.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The key block and the preamble of verified boot, which sign the files of a coreboot image.
 */

#ifndef COREBOOT_VBOOT_H
#define COREBOOT_VBOOT_H

#include <string>

#include "../../basetypes.h"
#include "../../bytereader.h"
#include "../../messages.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

struct ParserContext;
struct RawAreaSearch;

namespace VbootMessages {
enum VbootMessage {
    PreambleSignatureInvalid = MessageFormats::Vboot + 1,
    FilesSignatureInvalid = MessageFormats::Vboot + 2,
    KeyBlockSignatureInvalid = MessageFormats::Vboot + 3,
    HardwareIdHashInvalid = MessageFormats::Vboot + 4,
};
}

// Make sure we use right packing rules
#pragma pack(push, 1)

#define VBOOT_KEY_BLOCK_VALUE  0x4F524843UL // CHRO
#define VBOOT_KEY_BLOCK_VALUE2 0x534F454DUL // MEOS
#define VBOOT_MAJOR_VERSION    2

typedef struct VBOOT_SIGNATURE_ {
    LE_UINT64 Offset; // From the start of this structure
    LE_UINT64 Size;
    LE_UINT64 DataSize; // Of what it covers
} VBOOT_SIGNATURE;

typedef struct VBOOT_KEY_ {
    LE_UINT64 Offset; // From the start of this structure
    LE_UINT64 Size;
    LE_UINT64 Algorithm;
    LE_UINT64 Version;
} VBOOT_KEY;

// What an RSA key starts with. The modulus follows with its lowest byte first, and a number of the same size that
// makes the calculation faster
typedef struct VBOOT_KEY_DATA_ {
    LE_UINT32 ModulusWords;
    LE_UINT32 Inverse;
} VBOOT_KEY_DATA;

// Vouches for the data key with a signature by the root key. The keys and signatures follow the header
typedef struct VBOOT_KEY_BLOCK_ {
    LE_UINT32 Signature1;
    LE_UINT32 Signature2;
    LE_UINT32 MajorVersion;
    LE_UINT32 MinorVersion;
    LE_UINT64 Size;
    VBOOT_SIGNATURE Signature;
    VBOOT_SIGNATURE Hash;
    LE_UINT64 Flags;
    VBOOT_KEY DataKey;
} VBOOT_KEY_BLOCK;

// Follows the key block. Both signatures in it are made with the data key
typedef struct VBOOT_PREAMBLE_ {
    LE_UINT64 Size;
    VBOOT_SIGNATURE Signature; // Of the preamble up to its own signature
    LE_UINT32 MajorVersion;
    LE_UINT32 MinorVersion;
    LE_UINT64 FirmwareVersion;
    VBOOT_KEY KernelKey;
    VBOOT_SIGNATURE BodySignature; // Of the files, from the start of their area
} VBOOT_PREAMBLE;

// Restore previous packing rules
#pragma pack(pop)

// A number of the format stands for a key and a hash
struct VbootAlgorithm {
    UINT32 keyBits; // 0 for an unknown algorithm
    UINT32 exponent;
    UINT16 hash;
    const char* hashName;
};

// A public key with the highest byte of its modulus first
struct VbootPublicKey {
    std::string modulus; // Empty if the key doesn't fit its algorithm
    VbootAlgorithm algorithm;
};

UString vbootAlgorithmName(const UINT64 number);

// Whether the key that a structure at this offset leads to ends inside its part of the data
bool vbootKeyFits(const size_t structure, const VBOOT_KEY & key, const UINT64 partSize);
VbootPublicKey readVbootKey(const ByteReader & reader, const UINT64 structure, const VBOOT_KEY & key);

// The size of the key block with its preamble at the offset, or 0 if there is none
UINT32 vbootBlockSize(RawAreaSearch & search, const UINT32 offset);
USTATUS parseVbootBlock(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                        const UModelIndex & parent);

// Verifies the preambles and the files they sign, once all areas of the flash are known
void verifyVbootBlocks(ParserContext & context);

#endif // COREBOOT_VBOOT_H
