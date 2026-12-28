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

#include <vector>

#include "../../basetypes.h"
#include "../../iteminfo.h"
#include "../../ubytearray.h"
#include "../../ustring.h"

struct ParserContext;

// What verifying a signature found
struct Pkcs7Signature {
    UINT8 result;            // One of IntegrityResults
    UINT16 hashAlgorithm;    // The TCG ID of the signer's hash, 0 for one the parser doesn't know
    UString signer;          // The common name in the signer's certificate, empty when it has none
    const char* notVerified; // Why the signature isn't verified, NULL when it is

    // The certificates in the signature that vouch for the signer's
    std::vector<UString> issuers; // From the signer's issuer up. None when the signer issued its own certificate
    bool rootMissing;             // The certificate of the last issuer isn't in the signature
    bool tooManyCertificates;     // The one of the last issuer can be among those that weren't read
    UINT8 chainResult;            // One of IntegrityResults: whether each certificate is signed by the next one
};

// Verifies a SignedData structure, bare or in a ContentInfo, that signs data kept apart from it. An image has only
// some of its signatures verified, as each takes several RSA operations
Pkcs7Signature verifyPkcs7Signature(ParserContext & context, const UByteArray & signature,
                                    const UByteArray & data);
// Verifies one that holds the data it signs
Pkcs7Signature verifyPkcs7SignatureOfContent(ParserContext & context, const UByteArray & signature);
// Adds lines about the signer and those who vouch for it. No root is trusted: the lines only say what is there
void addPkcs7Signer(ItemInfo & info, const Pkcs7Signature & signature);
// The data a SignedData structure holds, empty when it holds none or can't be read
UByteArray pkcs7Content(const UByteArray & signature);

#endif // UEFI_PKCS7_H
