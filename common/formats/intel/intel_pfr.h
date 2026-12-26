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

#include "../../basetypes.h"
#include "../../messages.h"
#include "../../treemodel.h"

struct ParserContext;
struct RawAreaSearch;

namespace PfrMessages {
enum PfrMessage {
    ContentHashInvalid = MessageFormats::Pfr + 1,
    ContentHashMissing = MessageFormats::Pfr + 2,
    SigningKeySignatureInvalid = MessageFormats::Pfr + 3,
    HeaderSignatureInvalid = MessageFormats::Pfr + 4,
    RootKeyNotTrusted = MessageFormats::Pfr + 5,
    RangeHashInvalid = MessageFormats::Pfr + 6,
    DefinitionUnreadable = MessageFormats::Pfr + 7,
    AttestationManifestUnreadable = MessageFormats::Pfr + 8,
    RangesNotVerified = MessageFormats::Pfr + 9,
    UpdatePagesUnreadable = MessageFormats::Pfr + 10,
};
}

// Make sure we use right packing rules
#pragma pack(push, 1)

// The signed blocks of Intel's platform firmware resilience (PFR): a header with the hash of the content, the
// keys and signatures that cover this header, and the content
#define PFR_BLOCK_SIGNATURE      0xB6EAFD19UL
#define PFR_BLOCK_KEYS_SIGNATURE 0xF27F28D7UL
#define PFR_BLOCK_KEYS_OFFSET    0x80
#define PFR_BLOCK_CONTENT_OFFSET 0x400
#define PFR_BLOCK_ALIGNMENT      0x1000

// Manifests of the chipset's flash and of the firmware volumes in it share a type, and their signatures tell
// them apart
#define PFR_CONTENT_CONTROLLER_CAPSULE   0
#define PFR_CONTENT_PCH_MANIFEST         1
#define PFR_CONTENT_PCH_UPDATE_CAPSULE   2
#define PFR_CONTENT_BMC_MANIFEST         3
#define PFR_CONTENT_BMC_UPDATE_CAPSULE   4
#define PFR_CONTENT_ATTESTATION_MANIFEST 6

typedef struct PFR_BLOCK_HEADER_ {
    LE_UINT32 Signature;
    LE_UINT32 ContentSize;
    LE_UINT32 ContentType;
    LE_UINT32 Reserved;
    UINT8 Sha256[32]; // zero in blocks with 384-bit keys
    UINT8 Sha384[48];
    UINT8 Reserved2[32];
} PFR_BLOCK_HEADER;

// The keys are points of a curve, and the numbers of P-256 ones take the first 32 bytes of their fields
#define PFR_ROOT_KEY_TAG         0xA757A046UL
#define PFR_SIGNING_KEY_TAG      0x14711C2FUL
#define PFR_HEADER_SIGNATURE_TAG 0x15364367UL
#define PFR_CURVE_P256           0xC7B88C74UL
#define PFR_CURVE_P384           0x08F07B47UL

typedef struct PFR_KEY_ {
    LE_UINT32 Tag;
    LE_UINT32 Curve; // the signature of a key starts to count here
    LE_UINT32 Permissions;
    LE_UINT32 KeyId;
    UINT8 X[48];
    UINT8 Y[48];
    UINT8 Reserved[20];
} PFR_KEY;

typedef struct PFR_SIGNATURE_ {
    LE_UINT32 Type;
    UINT8 R[48];
    UINT8 S[48];
} PFR_SIGNATURE;

typedef struct PFR_BLOCK_KEYS_ {
    LE_UINT32 Signature;
    UINT8 Reserved[12];
    PFR_KEY RootKey;
    PFR_KEY SigningKey;
    PFR_SIGNATURE SigningKeySignature; // by the root key
    LE_UINT32 HeaderTag;
    PFR_SIGNATURE HeaderSignature; // by the signing key
} PFR_BLOCK_KEYS;

#define PFR_PLATFORM_MANIFEST_SIGNATURE 0x02B3CE1DUL
#define PFR_VOLUME_MANIFEST_SIGNATURE   0xA8E7C2D4UL

typedef struct PFR_MANIFEST_HEADER_ {
    LE_UINT32 Signature;
    UINT8 Svn;
    UINT8 Reserved;
    UINT8 MajorRevision;
    UINT8 MinorRevision;
    LE_UINT16 Reserved2;
    LE_UINT16 VolumeType; // in the manifest of a firmware volume only
    UINT8 OemData[16];
    LE_UINT32 Size; // of the whole manifest
} PFR_MANIFEST_HEADER;

// Definitions follow the header of a manifest, each starting with its type
#define PFR_DEFINITION_RANGE               1
#define PFR_DEFINITION_SMBUS_RULE          2
#define PFR_DEFINITION_VOLUME_ADDRESS      3
#define PFR_DEFINITION_VOLUME_CAPABILITIES 4
#define PFR_DEFINITION_ATTESTATION_ADDRESS 5
#define PFR_DEFINITIONS_END                0xFF

// A range of the flash. The hashes follow the definition, the SHA-256 one first
#define PFR_RANGE_HASH_SHA256 1
#define PFR_RANGE_HASH_SHA384 2

typedef struct PFR_RANGE_DEFINITION_ {
    UINT8 Type;
    UINT8 Protection; // Bits: read, write, then recovery by the first, second and third attempt
    LE_UINT16 HashTypes;
    LE_UINT32 Reserved;
    LE_UINT32 Start;
    LE_UINT32 End;
} PFR_RANGE_DEFINITION;

// The commands that a device on a bus gets, a bit for each
typedef struct PFR_SMBUS_RULE_ {
    UINT8 Type;
    LE_UINT32 Reserved;
    UINT8 Bus;
    UINT8 Rule;
    UINT8 DeviceAddress;
    UINT8 Commands[32];
} PFR_SMBUS_RULE;

// Where the manifest of a firmware volume is in the flash
typedef struct PFR_VOLUME_ADDRESS_ {
    UINT8 Type;
    LE_UINT16 VolumeType;
    UINT8 Reserved[5];
    LE_UINT32 Address;
} PFR_VOLUME_ADDRESS;

typedef struct PFR_VOLUME_CAPABILITIES_ {
    UINT8 Type;
    LE_UINT16 Reserved;
    UINT8 Revision;
    LE_UINT16 Size;
    LE_UINT32 PackageVersion;
    LE_UINT32 LayoutId;
    LE_UINT32 UpdateAction;
    UINT8 Reserved2[26];
    UINT8 Description[20];
} PFR_VOLUME_CAPABILITIES;

#define PFR_UPDATE_ACTION_REBOOT 1

// Where the attestation manifest is in the flash, and the device it is for
typedef struct PFR_ATTESTATION_ADDRESS_ {
    UINT8 Type;
    UINT8 DeviceAddress;
    UINT8 Device[46];
    LE_UINT32 Size;
    LE_UINT32 Address;
} PFR_ATTESTATION_ADDRESS;

// The manifest of a device the platform attests, with what the device has to answer. It goes on with data the
// device's certificate has to hold, the number of measurements in 4 bytes, and the measurements
#define PFR_CONNECTION_I3C 6

typedef struct PFR_ATTESTATION_MANIFEST_ {
    UINT8 DeviceUuid[16];
    LE_UINT32 DeviceId;
    UINT8 DeviceModel[8];
    LE_UINT16 DeviceVersion;
    UINT8 Reserved[16];
    UINT8 Bus;
    UINT8 DeviceAddress;
    UINT8 Connection; // one of DMTF's bindings of MCTP, such as PFR_CONNECTION_I3C
    LE_UINT16 ConnectionVersion;
    UINT8 Policy;
    UINT8 Svn;
    UINT8 Reserved2;
    LE_UINT16 Version;
    LE_UINT32 Curve;
    LE_UINT16 ManufacturerString;
    LE_UINT16 ManufacturerModel;
    UINT8 Reserved3[18];
    LE_UINT16 KeySize; // 0 without a key, but a key of 384 bits has its place all the same
    UINT8 Key[96];
    LE_UINT32 KeyExponent;
    LE_UINT16 Reserved4;
    LE_UINT16 CertificateSize;
} PFR_ATTESTATION_MANIFEST;

// The kinds of measurements are those of DMTF's SPDM, where bit 7 tells raw data from a hash
#define PFR_MEASUREMENT_RAW_DATA 0x80

typedef struct PFR_MEASUREMENT_ {
    UINT8 ValueCount; // the device can answer with any of them
    UINT8 Reserved[3];
    UINT8 Index;
    UINT8 Kind;
    LE_UINT16 ValueSize;
} PFR_MEASUREMENT;

#define MAX_PFR_SHOWN_VALUE_SIZE 64 // Longer values are too long for the info

// What is read of a manifest and verified in an image at most. Real manifests have up to 28 definitions, and real
// images up to 12 blocks, whose ranges don't overlap
#define MAX_PFR_DEFINITIONS     256
#define MAX_VERIFIED_PFR_BLOCKS 32

// Restore previous packing rules
#pragma pack(pop)

// The size of the block at the offset, or 0 if there is none
UINT32 pfrBlockSize(RawAreaSearch & search, const UINT32 offset);

// Adds the item of a block, with the definitions of a manifest or the firmware in the block below it
USTATUS parsePfrBlock(ParserContext & context, const UByteArray & block, const UINT32 localOffset,
                      const UModelIndex & parent);

// Verifies the signatures of all blocks and the hashes of the flash ranges in their manifests
void verifyPfrBlocks(ParserContext & context);

// Verifies the root keys of all blocks, once the key manifest that can have the hash of one is parsed
void verifyPfrRootKeys(ParserContext & context, const UModelIndex & root);

#endif // INTEL_PFR_H
