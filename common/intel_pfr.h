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

// Restore previous packing rules
#pragma pack(pop)

#endif // INTEL_PFR_H
