/* intel_key_signature.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The public key and the signature at the end of Boot Guard's manifests and of the FSP boot manifest.
 */

#ifndef INTEL_KEY_SIGNATURE_H
#define INTEL_KEY_SIGNATURE_H

#include <vector>

#include "../../basetypes.h"
#include "../../bytereader.h"

// Make sure we use right packing rules
#pragma pack(push, 1)

#define INTEL_BOOT_GUARD_KEY_VERSION       0x10
#define INTEL_BOOT_GUARD_KEY_ALGORITHM_RSA 0x0001
#define INTEL_BOOT_GUARD_KEY_ALGORITHM_ECC 0x0023

// A key signature is this, the key, the header of the signature and the signature. An RSA key is an exponent of 4
// bytes and a modulus of KeySize bits. An ECC key is two numbers of KeySize bits, and so is its signature
typedef struct INTEL_BOOT_GUARD_KEY_HEADER_ {
    UINT8 Version;
    UINT16 KeyAlgorithm;
    UINT8 KeyVersion;
    UINT16 KeySize;
} INTEL_BOOT_GUARD_KEY_HEADER;

typedef struct INTEL_BOOT_GUARD_SIGNATURE_HEADER_ {
    UINT16 Scheme;
    UINT8 Version;
    UINT16 KeySize;
    UINT16 HashAlgorithm;
} INTEL_BOOT_GUARD_SIGNATURE_HEADER;

// What a key signature with an RSA key has besides the modulus and the signature
#define INTEL_RSA_KEY_SIGNATURE_FIELDS                                                                            \
    (sizeof(INTEL_BOOT_GUARD_KEY_HEADER) + sizeof(UINT32) + sizeof(INTEL_BOOT_GUARD_SIGNATURE_HEADER))

// Restore previous packing rules
#pragma pack(pop)

struct IntelKeySignature {
    INTEL_BOOT_GUARD_KEY_HEADER keyHeader;
    UINT32 exponent;        // 0 for an ECC key
    std::vector<UINT8> key; // Little-endian, like the signature
    INTEL_BOOT_GUARD_SIGNATURE_HEADER signatureHeader;
    std::vector<UINT8> signature;
    UINT64 end; // The offset behind all of it
};

// Reads the key signature at the offset, or returns false if there is none. The key and the signature made with it
// have to be of the same size
bool readIntelKeySignature(const ByteReader & reader, const UINT64 offset, IntelKeySignature & keySignature);

// Where the key signature at the offset ends, or 0 if there is none
UINT64 intelKeySignatureEnd(const ByteReader & reader, const UINT64 offset);

#endif // INTEL_KEY_SIGNATURE_H
