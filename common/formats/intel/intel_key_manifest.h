/* intel_key_manifest.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Key manifests of Intel's Boot Guard.
 */

#ifndef INTEL_KEY_MANIFEST_H
#define INTEL_KEY_MANIFEST_H

#include <vector>

#include "../../basetypes.h"
#include "../../messages.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"
#include "intel_boot_guard.h"
#include "intel_key_signature.h"

class ByteReader;
class ItemInfo;
struct ParserContext;
struct RawAreaSearch;

namespace KeyManifestMessages {
enum KeyManifestMessage {
    WithoutHashes = MessageFormats::KeyManifest + 1,
    Unreadable = MessageFormats::KeyManifest + 2,
};
}

// Make sure we use right packing rules
#pragma pack(push, 1)

#define INTEL_KEY_MANIFEST_SIGNATURE 0x5F5F4D59454B5F5FULL // "__KEYM__"
#define INTEL_KEY_MANIFEST_VALUE     0x454B5F5F            // Its first bytes, "__KE"

// The hash and the key signature follow it
typedef struct INTEL_KEY_MANIFEST_V1_HEADER_ {
    LE_UINT64 Signature;
    UINT8 Version;
    UINT8 KmVersion;
    UINT8 KmSvn;
    UINT8 KmId;
    LE_UINT16 HashAlgorithm;
    LE_UINT16 HashSize;
} INTEL_KEY_MANIFEST_V1_HEADER;

// The hashes follow it, and then the key signature
typedef struct INTEL_KEY_MANIFEST_V2_HEADER_ {
    INTEL_BOOT_GUARD_MANIFEST_HEADER Header;
    UINT8 Reserved[3];
    UINT8 KmVersion;
    UINT8 KmSvn;
    UINT8 KmId;
    LE_UINT16 FpfHashAlgorithm;
    LE_UINT16 HashCount;
} INTEL_KEY_MANIFEST_V2_HEADER;

// Each usage below is a bit of 64, so no manifest needs more hashes. Data can hold the signature of a manifest at
// every few bytes, and the hashes are read each time
#define INTEL_KEY_MANIFEST_MAX_HASHES 64

// What the key of a hash signs, in version 2
#define INTEL_KEY_MANIFEST_USAGE_BOOT_POLICY  0x01
#define INTEL_KEY_MANIFEST_USAGE_FIT_PATCH    0x02
#define INTEL_KEY_MANIFEST_USAGE_ACM_MANIFEST 0x04
#define INTEL_KEY_MANIFEST_USAGE_SDEV         0x08
#define INTEL_KEY_MANIFEST_USAGE_PFR_ROOT_KEY 0x10

typedef struct INTEL_KEY_MANIFEST_HASH_HEADER_ {
    LE_UINT64 Usage;
    LE_UINT16 HashAlgorithm;
    LE_UINT16 HashSize;
} INTEL_KEY_MANIFEST_HASH_HEADER;

// Restore previous packing rules
#pragma pack(pop)

struct IntelKeyManifestHash {
    UINT64 usage;
    UINT16 algorithm;
    UByteArray hash;
};

struct IntelKeyManifest {
    UINT8 version;
    UINT8 kmVersion;
    UINT8 kmSvn;
    UINT8 kmId;
    UINT16 fuseHashAlgorithm; // Version 2 only
    UINT32 headerSize;
    std::vector<IntelKeyManifestHash> hashes; // Version 1 has the one of the boot policy's key
    UINT32 signedSize;                        // Everything in front of the key signature
    IntelKeySignature keySignature;
    UINT32 size;
};

// Reads the manifest at the offset, or returns false if there is none
bool readIntelKeyManifest(const ByteReader & reader, const UINT64 offset, IntelKeyManifest & manifest);

// The size of the manifest at the offset, or 0 if there is none
UINT32 intelKeyManifestSize(RawAreaSearch & search, const UINT32 offset);
// The item shows the main fields only, the Security tab tells the rest of the manifests the FIT leads to
USTATUS parseIntelKeyManifest(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                              const UModelIndex & parent);

// Adds the manifest in the item's data to the Security tab, and its key to the keys. Returns the lines of the FIT
// entry that leads to it, or an error without a message if there is none
USTATUS showIntelKeyManifest(ParserContext & context, const UByteArray & data, const BootGuardManifest & place,
                             BootGuardChain & chain, ItemInfo & info);

// Verifies the signature of the manifest that the FIT of a second boot block leads to, and keeps the hash of the
// boot policy's key. Returns false if there is no manifest
bool verifySecondKeyManifest(ParserContext & context, const UModelIndex & item, const UINT32 offset,
                             BootGuardChain & chain);

#endif // INTEL_KEY_MANIFEST_H
