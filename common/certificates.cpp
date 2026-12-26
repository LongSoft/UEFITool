/* certificates.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 A reader of X.509 certificates, which several formats sign with.
 */

#include "certificates.h"

#include "utility.h"

static const char* const CANT_BE_READ = "it can't be read";

// The object identifiers a certificate is read by, as DER writes them
// 1.2.840.113549.1.1.1, RSA keys
static const UByteArray OID_RSA_ENCRYPTION("\x2A\x86\x48\x86\xF7\x0D\x01\x01\x01", 9);
// 2.5.4.3, the common name in a certificate's subject
static const UByteArray OID_COMMON_NAME("\x55\x04\x03", 3);

bool readCertificateFields(const UByteArray & der, const DerElement & certificate, CertificateFields & fields)
{
    DerChildren children = derChildrenOf(der, certificate);
    DerElement body;
    if (!nextDerChild(children, DER_TAG_SEQUENCE, body))
        return false;
    DerChildren bodyFields = derChildrenOf(der, body);
    DerElement version;
    DerElement algorithm;
    DerElement validity;
    (void)nextDerChild(bodyFields, DER_TAG_CONTEXT_0, version);
    if (!nextDerChild(bodyFields, DER_TAG_INTEGER, fields.serial)
        || !nextDerChild(bodyFields, DER_TAG_SEQUENCE, algorithm)
        || !nextDerChild(bodyFields, DER_TAG_SEQUENCE, fields.issuer))
        return false;
    return nextDerChild(bodyFields, DER_TAG_SEQUENCE, validity)
        && nextDerChild(bodyFields, DER_TAG_SEQUENCE, fields.subject)
        && nextDerChild(bodyFields, DER_TAG_SEQUENCE, fields.key);
}

static bool isText(const UINT8 tag)
{
    return tag == DER_TAG_UTF8_STRING
        || tag == DER_TAG_PRINTABLE
        || tag == DER_TAG_TELETEX
        || tag == DER_TAG_IA5_STRING;
}

UString certificateNameOf(const UByteArray & der, const DerElement & subject)
{
    DerChildren parts = derChildrenOf(der, subject);
    DerElement part;
    while (readNextDer(parts, part)) {
        DerChildren attributes = derChildrenOf(der, part);
        DerElement attribute;
        if (part.tag != DER_TAG_SET || !nextDerChild(attributes, DER_TAG_SEQUENCE, attribute))
            continue;
        DerChildren fields = derChildrenOf(der, attribute);
        DerElement type;
        DerElement value;
        if (!nextDerChild(fields, DER_TAG_OID, type)
            || derValueOf(der, type) != OID_COMMON_NAME
            || !readNextDer(fields, value))
            continue;
        if (isText(value.tag))
            return fieldText(der.constData() + value.valueOffset, value.end - value.valueOffset);
    }
    return UString();
}

// The key is a bit string that holds the modulus and the exponent, behind a byte with the number of bits unused
const char* readRsaKey(const UByteArray & der, const DerElement & keyInfo, RsaKey & key)
{
    DerChildren children = derChildrenOf(der, keyInfo);
    DerElement algorithm;
    DerElement bits;
    UByteArray identifier;
    if (!nextDerChild(children, DER_TAG_SEQUENCE, algorithm)
        || !derAlgorithmOf(der, algorithm, identifier)
        || !nextDerChild(children, DER_TAG_BIT_STRING, bits))
        return CANT_BE_READ;
    if (identifier != OID_RSA_ENCRYPTION)
        return "the signer's key isn't an RSA key";
    DerElement numbers;
    if (!readDerElement(der, bits.valueOffset + 1, bits.end, numbers) || numbers.tag != DER_TAG_SEQUENCE)
        return CANT_BE_READ;
    DerChildren values = derChildrenOf(der, numbers);
    DerElement modulus;
    DerElement exponent;
    if (!nextDerChild(values, DER_TAG_INTEGER, modulus) || !nextDerChild(values, DER_TAG_INTEGER, exponent))
        return CANT_BE_READ;
    key.modulus = derUnsignedOf(derValueOf(der, modulus));
    const UByteArray exponentBytes = derUnsignedOf(derValueOf(der, exponent));
    if (key.modulus.isEmpty() || exponentBytes.size() > (int)sizeof(UINT32))
        return "the signer's key isn't supported";
    key.exponent = 0;
    for (int i = 0; i < exponentBytes.size(); i++)
        key.exponent = (key.exponent << 8) | (UINT8)exponentBytes[(uint32_t)i];
    return NULL;
}

UByteArray rsaModulusOfKeyInfo(const UByteArray & der)
{
    DerElement keyInfo;
    RsaKey key;
    if (!readDerElement(der, 0, (UINT32)der.size(), keyInfo) || keyInfo.tag != DER_TAG_SEQUENCE)
        return UByteArray();
    if (readRsaKey(der, keyInfo, key) != NULL)
        return UByteArray();
    return key.modulus;
}
