/* intel_pfr.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 */

#ifndef INTEL_PFR_H
#define INTEL_PFR_H

#include "basetypes.h"

// Make sure we use right packing rules
#pragma pack(push, 1)

// The signed blocks of Intel's platform firmware resilience (PFR): a header with the hash of the content, the
// keys and signatures that cover this header, and the content
#define PFR_BLOCK_SIGNATURE      0xB6EAFD19UL
#define PFR_BLOCK_KEYS_SIGNATURE 0xF27F28D7UL
#define PFR_BLOCK_KEYS_OFFSET    0x80
#define PFR_BLOCK_CONTENT_OFFSET 0x400

// Manifests of the chipset's flash and of the firmware volumes in it share a type, and their signatures tell
// them apart
#define PFR_CONTENT_PCH_MANIFEST         1
#define PFR_CONTENT_PCH_UPDATE_CAPSULE   2
#define PFR_CONTENT_ATTESTATION_MANIFEST 6

typedef struct PFR_BLOCK_HEADER_ {
    UINT32 Signature;
    UINT32 ContentSize;
    UINT32 ContentType;
    UINT32 Reserved;
    UINT8 Sha256[32];
    UINT8 Sha384[48]; // the hash to check, as blocks with 384-bit keys leave the other one unset or stale
    UINT8 Reserved2[32];
} PFR_BLOCK_HEADER;

// The keys are points of a curve, and the numbers of P-256 ones take the first 32 bytes of their fields
#define PFR_ROOT_KEY_TAG         0xA757A046UL
#define PFR_SIGNING_KEY_TAG      0x14711C2FUL
#define PFR_HEADER_SIGNATURE_TAG 0x15364367UL
#define PFR_CURVE_P256           0xC7B88C74UL
#define PFR_CURVE_P384           0x08F07B47UL

typedef struct PFR_KEY_ {
    UINT32 Tag;
    UINT32 Curve; // the signature of a key starts to count here
    UINT32 Permissions;
    UINT32 KeyId;
    UINT8 X[48];
    UINT8 Y[48];
    UINT8 Reserved[20];
} PFR_KEY;

typedef struct PFR_SIGNATURE_ {
    UINT32 Type;
    UINT8 R[48];
    UINT8 S[48];
} PFR_SIGNATURE;

typedef struct PFR_BLOCK_KEYS_ {
    UINT32 Signature;
    UINT8 Reserved[12];
    PFR_KEY RootKey;
    PFR_KEY SigningKey;
    PFR_SIGNATURE SigningKeySignature; // by the root key
    UINT32 HeaderTag;
    PFR_SIGNATURE HeaderSignature; // by the signing key
} PFR_BLOCK_KEYS;

#define PFR_PLATFORM_MANIFEST_SIGNATURE 0x02B3CE1DUL
#define PFR_VOLUME_MANIFEST_SIGNATURE   0xA8E7C2D4UL

typedef struct PFR_MANIFEST_HEADER_ {
    UINT32 Signature;
    UINT8 Svn;
    UINT8 Reserved;
    UINT8 MajorRevision;
    UINT8 MinorRevision;
    UINT16 Reserved2;
    UINT16 VolumeType; // in the manifest of a firmware volume only
} PFR_MANIFEST_HEADER;

// Definitions follow the header of a manifest, the ones of flash ranges first. The hashes follow the definition
#define PFR_MANIFEST_DEFINITIONS_OFFSET 0x20
#define PFR_DEFINITION_RANGE            1
#define PFR_RANGE_HASH_SHA256           1
#define PFR_RANGE_HASH_SHA384           2

typedef struct PFR_RANGE_DEFINITION_ {
    UINT8 Type;
    UINT8 Protection;
    UINT16 HashTypes;
    UINT32 Reserved;
    UINT32 Start;
    UINT32 End;
} PFR_RANGE_DEFINITION;

// What is read of a manifest and checked in an image at most. Real manifests have up to 9 ranges, and real images
// up to 12 blocks, whose ranges don't overlap
#define MAX_PFR_RANGES            256
#define MAX_CHECKED_PFR_BLOCKS    32
#define MAX_PFR_CHECK_IMAGE_SIZES 4 // How often the size of the image is hashed at most

// Restore previous packing rules
#pragma pack(pop)

#endif // INTEL_PFR_H
