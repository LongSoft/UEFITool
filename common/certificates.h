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

#include "basetypes.h"
#include "der.h"
#include "ubytearray.h"
#include "ustring.h"

// The fields of a certificate that tell whose it is, and its key
struct CertificateFields {
    DerElement serial;
    DerElement issuer;
    DerElement subject;
    DerElement key;
};

struct RsaKey {
    UByteArray modulus; // Big-endian, without the zero DER puts in front of a high bit
    UINT32 exponent;
};

bool readCertificateFields(const UByteArray & der, const DerElement & certificate, CertificateFields & fields);
// The common name in a certificate's subject, from the first part of the name that holds it as text
UString certificateNameOf(const UByteArray & der, const DerElement & subject);
// Reads the RSA key of a certificate. Returns why it can't, or NULL
const char* readRsaKey(const UByteArray & der, const DerElement & keyInfo, RsaKey & key);
// The modulus of the RSA key in the DER of a SubjectPublicKeyInfo, big-endian and without the zero DER puts in
// front of a high bit; empty for another key, or DER that can't be read
UByteArray rsaModulusOfKeyInfo(const UByteArray & der);

#endif // CERTIFICATES_H
