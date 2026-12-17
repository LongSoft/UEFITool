/* uefi_pkcs7.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 PKCS#7 signatures of UEFI certificates, which sign data kept apart from them.
 */

#ifndef UEFI_PKCS7_H
#define UEFI_PKCS7_H

#include "../../basetypes.h"
#include "../../ubytearray.h"
#include "../../ustring.h"

// The tags of DER elements a signature is made of
#define DER_TAG_INTEGER      0x02
#define DER_TAG_BIT_STRING   0x03
#define DER_TAG_OCTET_STRING 0x04
#define DER_TAG_OID          0x06
#define DER_TAG_UTF8_STRING  0x0C
#define DER_TAG_PRINTABLE    0x13 // PrintableString
#define DER_TAG_TELETEX      0x14 // TeletexString, which certificates use for plain text too
#define DER_TAG_IA5_STRING   0x16
#define DER_TAG_SEQUENCE     0x30
#define DER_TAG_SET          0x31
#define DER_TAG_CONTEXT_0    0xA0 // The first optional or chosen field of a structure
#define DER_TAG_CONTEXT_1    0xA1

// A tag with all of these bits set has its number in further bytes, which no part of a signature uses
#define DER_TAG_NUMBER_MASK 0x1F
// A first length byte with this bit set gives the number of length bytes that follow
#define DER_LENGTH_LONG 0x80

// What verifying a signature found
struct Pkcs7Signature {
    UINT8 result;            // One of IntegrityResults
    UINT16 hashAlgorithm;    // The TCG ID of the signer's hash, 0 for one the parser doesn't know
    UString signer;          // The common name in the signer's certificate, empty when it has none
    const char* notVerified; // Why the signature isn't verified, NULL when it is
};

// Verifies a SignedData structure, bare or in a ContentInfo, that signs data kept apart from it
Pkcs7Signature verifyPkcs7Signature(const UByteArray & signature, const UByteArray & data);
// Verifies one that holds the data it signs
Pkcs7Signature verifyPkcs7SignatureOfContent(const UByteArray & signature);
// The data a SignedData structure holds, empty when it holds none or can't be read
UByteArray pkcs7Content(const UByteArray & signature);

// The modulus of the RSA key in the DER of a SubjectPublicKeyInfo, big-endian and without the zero DER puts in
// front of a high bit; empty for another key, or DER that can't be read
UByteArray rsaModulusOfKeyInfo(const UByteArray & der);

#endif // UEFI_PKCS7_H
