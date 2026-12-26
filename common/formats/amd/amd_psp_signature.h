/* amd_psp_signature.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The signatures of the keys and files in AMD flash images.
 */

#ifndef AMD_PSP_SIGNATURE_H
#define AMD_PSP_SIGNATURE_H

#include "../../basetypes.h"
#include "../../ubytearray.h"

struct ParserContext;

// Make sure we use right packing rules
#pragma pack(push, 1)

#define AMD_PSP_KEY_VERSION 1

// What a key may sign
#define AMD_PSP_KEY_USAGE_AMD          0
#define AMD_PSP_KEY_USAGE_BIOS         1
#define AMD_PSP_KEY_USAGE_AMD_AND_BIOS 2
#define AMD_PSP_KEY_USAGE_SECURE_BOOT  8

// The start of a public key. The exponent and the modulus follow it, with their lowest byte first, and then the
// signature of all these bytes with the certifying key. A root key names itself there, or nothing, and has no
// signature. The key for hash-based signatures has an LMS public key of RFC 8554 in place of the two sizes
typedef struct AMD_PSP_KEY_HEADER_ {
    LE_UINT32 Version;
    UINT8 KeyId[16];
    UINT8 CertifyingKeyId[16];
    LE_UINT32 Usage;
    UINT8 Reserved[16];
    LE_UINT32 ExponentBits;
    LE_UINT32 ModulusBits;
} AMD_PSP_KEY_HEADER;

#define AMD_PSP_KEY_VERSION_LMS 4 // Of a signed key for hash-based signatures. A root key has version 1

#define AMD_PSP_KEY_STORE_SIGNATURE 0x42444B24 // "$KDB"

// The signed data of some PSP files is a store of keys: this header, then the keys
typedef struct AMD_PSP_KEY_STORE_HEADER_ {
    LE_UINT32 Size; // of the whole store
    LE_UINT32 Version;
    LE_UINT32 Signature;
    UINT8 Reserved[68];
} AMD_PSP_KEY_STORE_HEADER;

#define AMD_PSP_STORED_KEY_TYPE_RSA 0

// The start of a key in a store. The modulus of an RSA key follows it, with its lowest byte first
typedef struct AMD_PSP_STORED_KEY_HEADER_ {
    LE_UINT32 Size; // with this header
    LE_UINT32 Version;
    LE_UINT32 Usage;
    LE_UINT32 Exponent;
    UINT8 KeyId[16];
    LE_UINT32 KeyBits;
    LE_UINT32 KeyType;
    UINT8 Reserved[40];
} AMD_PSP_STORED_KEY_HEADER;

// Restore previous packing rules
#pragma pack(pop)

bool isPspKey(const UByteArray & file);

// Verifies the signatures of the keys and files in the directories of AMD images, with the keys the image has
void verifyPspSignatures(ParserContext & context);

#endif // AMD_PSP_SIGNATURE_H
