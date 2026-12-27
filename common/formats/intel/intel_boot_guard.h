/* intel_boot_guard.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 What the parts of Intel's Boot Guard have in common: its modules, key manifests and boot policies.
 */

#ifndef INTEL_BOOT_GUARD_H
#define INTEL_BOOT_GUARD_H

#include "../../basetypes.h"
#include "../../messages.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"
#include "../../ustring.h"
#include "intel_key_signature.h"

struct ParserContext;

namespace BootGuardMessages {
enum BootGuardMessage {
    AcmWithoutKeyManifest = MessageFormats::BootGuard + 1,
    KeyManifestWithoutBootPolicy = MessageFormats::BootGuard + 2,
    ManifestSignatureInvalid = MessageFormats::BootGuard + 3,
    BootPolicyKeyHashDiffers = MessageFormats::BootGuard + 4,
    KeyLeaked = MessageFormats::BootGuard + 5,
};
}

// Make sure we use right packing rules
#pragma pack(push, 1)

#define INTEL_BOOT_GUARD_MANIFEST_VERSION_2 0x20

typedef struct INTEL_BOOT_GUARD_MANIFEST_HEADER_ {
    LE_UINT64 Signature;
    UINT8 Version;
    UINT8 HeaderSpecific;
    LE_UINT16 TotalSize;          // 0 in a Key Manifest, the size of the header in a Boot Policy
    LE_UINT16 KeySignatureOffset; // From the start of the manifest
} INTEL_BOOT_GUARD_MANIFEST_HEADER;

// Restore previous packing rules
#pragma pack(pop)

// A part of Boot Guard that is signed: its name in messages and in the list of keys, and the one a line starts
// with
struct BootGuardPart {
    const char* name;
    const char* label;
    UINT8 mechanism; // Of the record of its signature
};
extern const BootGuardPart bootGuardModule;
extern const BootGuardPart bootGuardKeyManifest;
extern const BootGuardPart bootGuardBootPolicy;

// A manifest that an entry of the FIT leads to. Only those of one entry of each kind are checked, and what they
// say is kept for the other checks
struct BootGuardManifest {
    UModelIndex item;
    UINT32 offset; // In the data of the item
    bool checked;
};

// What the checked manifests say about the keys of the others
struct BootGuardChain {
    BootGuardChain() : policyKeyHashAlgorithm(0) { }

    // The hash of the key of the boot policy that the key manifest holds, and that key as the boot policy holds
    // it: the modulus, or both coordinates of an ECC key
    UByteArray policyKeyHash;
    UINT16 policyKeyHashAlgorithm;
    UByteArray policyKey;
    // The SHA-384 hash of the key of the key manifest, its modulus and then its exponent
    UByteArray manifestKeyHash;
};

// Adds a line to the info of the item, if the part has one of its own
void addBootGuardInfo(ParserContext & context, const UModelIndex & index, const UString & line);

// Keeps the public key of a part, as a PEM text, for the export of keys. Returns the lines for the Security tab,
// which are empty unless the key is a leaked one
UString addBootGuardPublicKey(ParserContext & context, const BootGuardPart & part, const UByteArray & pem,
                              const UModelIndex & index);

// The lines of the Security tab about a manifest's key, which is kept for the export. Those about an ECC key have
// its hashes too. Which hashes of an RSA key are of use depends on the manifest
UString bootGuardKeyText(ParserContext & context, const BootGuardPart & part,
                         const IntelKeySignature & keySignature, const UModelIndex & item);
// A line with the hash of the data, with what of the key they are in front of the algorithm
UString bootGuardKeyHashLine(const BootGuardPart & part, const char* what, const UINT16 algorithm,
                             const UByteArray & data);
// The lines about a manifest's signature, which is verified if the manifest is one of the checked ones. The signed
// data start where the manifest does
UString bootGuardSignatureText(ParserContext & context, const BootGuardPart & part,
                               const IntelKeySignature & keySignature, const UByteArray & signedData,
                               const BootGuardManifest & manifest);

// Whether the signature of the manifest was verified before, as entries of two FITs can lead to one manifest
bool isBootGuardSignatureVerified(const TreeModel* model, const BootGuardPart & part, const UModelIndex & item);

// Compares the hash in the key manifest with the key of the boot policy. Both items tell what came out, and it
// returns their line
UString verifyBootPolicyKeyHash(ParserContext & context, const BootGuardChain & chain,
                                const UModelIndex & keyManifest, const UModelIndex & bootPolicy);

#endif // INTEL_BOOT_GUARD_H
