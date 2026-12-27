/* certificates.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 A reader of X.509 certificates, which several formats sign with.
 */

#ifndef CERTIFICATES_H
#define CERTIFICATES_H

#include <vector>

#include "basetypes.h"
#include "der.h"
#include "treemodel.h"
#include "ubytearray.h"
#include "ustring.h"

// The fields of a certificate that tell whose it is, and its key
struct CertificateFields {
    DerElement serial;
    DerElement issuer;
    DerElement validity; // The first and the last time
    DerElement subject;
    DerElement key;
};

struct ParserContext;

struct RsaKey {
    UByteArray modulus; // Big-endian, without the zero DER puts in front of a high bit
    UINT32 exponent;
};

bool readCertificateFields(const UByteArray & der, const DerElement & certificate, CertificateFields & fields);
// The common name in a certificate's subject, from the first part of the name that holds it as text. Without
// one it is the name of the unit, and else that of the organization
UString certificateNameOf(const UByteArray & der, const DerElement & subject);
// Reads the RSA key of a certificate. Returns why it can't, or NULL
const char* readRsaKey(const UByteArray & der, const DerElement & keyInfo, RsaKey & key);
// The modulus of the RSA key in the DER of a SubjectPublicKeyInfo, big-endian and without the zero DER puts in
// front of a high bit; empty for another key, or DER that can't be read
UByteArray rsaModulusOfKeyInfo(const UByteArray & der);

// The item of a key in a file with keys: the bytes in front of the modulus, and the modulus
struct RsaKeyItem {
    UINT32 offset;
    UByteArray header;
    UByteArray body;
};
// Whether some bytes, the highest one first, can be the modulus of a key: of a usual size, odd and no shorter than
// they say
bool isRsaModulus(const UByteArray & modulus);
// Adds the item of a key without an exponent, which is 65537, and returns it. When anyone knows its private part,
// this gives a warning with the number
UModelIndex addRsaKeyItem(ParserContext & context, const RsaKeyItem & item, const UByteArray & modulus,
                          const UINT32 leakedMessage, const UModelIndex & parent);

const size_t MAX_CERTIFICATES = 8; // Of a chain. Real ones have two or three

namespace CertificateKeys {
enum : UINT8 { Unknown, Rsa, EcdsaP384 };
}

// How something is signed
namespace CertificateSchemes {
enum : UINT8 { Unknown, RsaPkcs1Sha256, RsaPssSha256, EcdsaSha384, RsaPkcs1Sha384 };
}

struct Certificate {
    UByteArray bytes;
    UByteArray signedPart; // What its issuer signed
    UByteArray signature;
    UINT8 scheme; // Of that signature
    UINT8 keyKind;
    UByteArray key;     // The modulus of an RSA key, or the two coordinates of a point
    UINT32 exponent;    // Of an RSA key
    UString name;       // Of its owner, as certificateNameOf() gives it
    DerElement subject; // The whole name, in its bytes
    DerElement issuer;  // The one of its issuer
};

// The certificates that lie one behind the other from the start of the data, up to what is none
std::vector<Certificate> readCertificates(const UByteArray & data);
// Checks a signature of some data with the key of a certificate. Returns one of IntegrityResults, where a kind of
// signature or key that isn't known can't be verified
UINT8 checkSignatureWith(const Certificate & signer, const UINT8 scheme, const UByteArray & signature,
                         const UByteArray & data);
// Whether each certificate is signed by the next one. The last one is the root, and that it signs itself proves
// nothing: a reader has to know it, or to compare its hash with one that is trusted
UINT8 verifyCertificateChain(const std::vector<Certificate> & chain);
// Whether a certificate names itself as its issuer, as a root does
bool isSelfIssued(const Certificate & certificate);
// The chain of one of the certificates, which stand in any order: that one, its issuer's, and so on up to a root
// or to one whose issuer's certificate isn't among them
std::vector<Certificate> certificateChainOf(std::vector<Certificate> certificates, const size_t first);

#endif // CERTIFICATES_H
