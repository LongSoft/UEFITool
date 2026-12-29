/* intel_me_manifest.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The manifests of Intel's ME, TXE and CSE firmware, which start with a header that ends with an RSA key and
 signature.
 */

#ifndef INTEL_ME_MANIFEST_H
#define INTEL_ME_MANIFEST_H

#include "../../basetypes.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"
#include "../../ustring.h"

struct ParserContext;

// Make sure we use right packing rules
#pragma pack(push, 1)

#define ME_MANIFEST_HEADER_ID 0x324E4D24 //$MN2

typedef struct CPD_MANIFEST_HEADER_ {
    LE_UINT32 HeaderType;
    LE_UINT32 HeaderLength;
    LE_UINT32 HeaderVersion;
    LE_UINT32 Flags;
    LE_UINT32 Vendor;
    LE_UINT32 Date;
    LE_UINT32 Size;
    LE_UINT32 HeaderId;
    LE_UINT32 Reserved1;
    LE_UINT16 VersionMajor;
    LE_UINT16 VersionMinor;
    LE_UINT16 VersionBugfix;
    LE_UINT16 VersionBuild;
    LE_UINT32 SecurityVersion;
    UINT8 Reserved2[8];
    UINT8 Reserved3[64];
    LE_UINT32 ModulusSize;
    LE_UINT32 ExponentSize;
    //manifest_rsa_key_t public_key;
    //manifest_signature_t signature;
} CPD_MANIFEST_HEADER;

// The version behind the signature of an ME manifest, $MN2, or $MAN in older firmware
typedef struct ME_VERSION_ {
    LE_UINT32 Signature;
    LE_UINT32 Reserved;
    LE_UINT16 Major;
    LE_UINT16 Minor;
    LE_UINT16 Bugfix;
    LE_UINT16 Build;
} ME_VERSION;

#define ME_VERSION_SIGNATURE  0x4E414D24 //$MAN
#define ME_VERSION_SIGNATURE2 0x324E4D24 //$MN2

// The header versions whose signature is known. The first is signed with RSASSA-PKCS1-v1_5 and SHA-256, the
// others with RSASSA-PSS and SHA-384. The last has an XMSS key and signature behind the RSA signature
#define ME_MANIFEST_HEADER_VERSION_PKCS1    0x10000
#define ME_MANIFEST_HEADER_VERSION_PSS      0x21000
#define ME_MANIFEST_HEADER_VERSION_PSS_XMSS 0x41002
#define MAX_VERIFIED_ME_MANIFESTS           256 // Of one image, which holds a few dozen

// Restore previous packing rules
#pragma pack(pop)

// Verifies the signatures of an item whose body begins with a manifest and shows and records them, as with the key
// files of a CSE partition. Other data stays as it is
void verifyKeyFile(ParserContext & context, const UModelIndex & index);

// A CSE manifest header ends with its RSA key and signature: the little-endian modulus, a 32-bit exponent and
// the signature. The modulus size comes from the image, so keys longer than 4096 bits aren't built
UByteArray cpdManifestPublicKeyPem(const UByteArray & manifest);

// The version of the first manifest found in a partition, or an empty text if it has none
UString getMeVersionFromPartition(const UByteArray & partition);

// Adds the item of a manifest, whose header ends with its key and signature, and reports a leaked key
UModelIndex addMeManifest(ParserContext & context, const UINT32 offset, const UINT8 type, const UINT8 subtype,
                          const UString & name, const UByteArray & header, const UByteArray & body,
                          const UModelIndex & parent);

#endif // INTEL_ME_MANIFEST_H
