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

#include <algorithm>
#include <cstddef>
#include <string>

#include "crypto/ecdsa.h"
#include "crypto/rsa.h"
#include "databases.h"
#include "iteminfo.h"
#include "parsercontext.h"
#include "records.h"
#include "types.h"
#include "utility.h"

static const char* const CANT_BE_READ = "it can't be read";

static const UINT32 USUAL_RSA_EXPONENT = 0x10001;

// The object identifiers a certificate is read by, as DER writes them
// 1.2.840.113549.1.1.1, RSA keys
static const UByteArray OID_RSA_ENCRYPTION("\x2A\x86\x48\x86\xF7\x0D\x01\x01\x01", 9);
// 2.5.4.3, the common name in a certificate's subject
static const UByteArray OID_COMMON_NAME("\x55\x04\x03", 3);
// 2.5.4.10 and 2.5.4.11, the organization and the unit in it
static const UByteArray OID_ORGANIZATION("\x55\x04\x0A", 3);
static const UByteArray OID_ORGANIZATIONAL_UNIT("\x55\x04\x0B", 3);
// 1.2.840.113549.1.1.10, RSASSA-PSS, and 1.2.840.113549.1.1.11, PKCS#1 signatures of a SHA-256 hash
static const UByteArray OID_RSASSA_PSS("\x2A\x86\x48\x86\xF7\x0D\x01\x01\x0A", 9);
static const UByteArray OID_SHA256_WITH_RSA("\x2A\x86\x48\x86\xF7\x0D\x01\x01\x0B", 9);
// 1.2.840.113549.1.1.12, the same of a SHA-384 hash
static const UByteArray OID_SHA384_WITH_RSA("\x2A\x86\x48\x86\xF7\x0D\x01\x01\x0C", 9);
// 2.16.840.1.101.3.4.2.1
static const UByteArray OID_SHA256("\x60\x86\x48\x01\x65\x03\x04\x02\x01", 9);
// 1.2.840.10045.4.3.3, and 1.2.840.10045.2.1 with 1.3.132.0.34 for keys on the curve P-384
static const UByteArray OID_ECDSA_WITH_SHA384("\x2A\x86\x48\xCE\x3D\x04\x03\x03", 8);
static const UByteArray OID_EC_PUBLIC_KEY("\x2A\x86\x48\xCE\x3D\x02\x01", 7);
static const UByteArray OID_P384("\x2B\x81\x04\x00\x22", 5);

bool readCertificateFields(const UByteArray & der, const DerElement & certificate, CertificateFields & fields)
{
    DerChildren children = derChildrenOf(der, certificate);
    DerElement body;
    if (!nextDerChild(children, DER_TAG_SEQUENCE, body))
        return false;
    DerChildren bodyFields = derChildrenOf(der, body);
    DerElement version;
    DerElement algorithm;
    (void)nextDerChild(bodyFields, DER_TAG_CONTEXT_0, version);
    if (!nextDerChild(bodyFields, DER_TAG_INTEGER, fields.serial)
        || !nextDerChild(bodyFields, DER_TAG_SEQUENCE, algorithm)
        || !nextDerChild(bodyFields, DER_TAG_SEQUENCE, fields.issuer))
        return false;
    return nextDerChild(bodyFields, DER_TAG_SEQUENCE, fields.validity)
        && nextDerChild(bodyFields, DER_TAG_SEQUENCE, fields.subject)
        && nextDerChild(bodyFields, DER_TAG_SEQUENCE, fields.key);
}

bool isRsaModulus(const UByteArray & modulus)
{
    static const UINT32 SIZES[] = { 0x80, 0x100, 0x180, 0x200 };
    static const UINT32* const END = SIZES + sizeof(SIZES) / sizeof(SIZES[0]);
    static const UINT8 HIGHEST_BIT = 0x80;
    if (std::find(SIZES, END, (UINT32)modulus.size()) == END)
        return false;
    return ((UINT8)modulus.at(0) & HIGHEST_BIT) != 0 && ((UINT8)modulus.at(modulus.size() - 1) & 1) != 0;
}

UModelIndex addRsaKeyItem(ParserContext & context, const RsaKeyItem & item, const UByteArray & modulus,
                          const UINT32 leakedMessage, const UModelIndex & parent)
{
    ItemInfo info;
    info.text("Key size", usprintf("%u bits", (UINT32)modulus.size() * 8));
    const UModelIndex index =
        context.model->addItem(item.offset, Types::PublicKey, 0, UString("RSA key"), UString(), info.lines(),
                               item.header, item.body, UByteArray(), parent);
    const std::string bytes(modulus.constData(), (size_t)modulus.size());
    const std::string lowestFirst(bytes.rbegin(), bytes.rend());
    const UString leaked = leakedKeyLookup(rsaPublicKeyPem(lowestFirst, USUAL_RSA_EXPONENT));
    if (leaked.isEmpty())
        return index;
    context.model->addInfo(index, leakedKeyInfo("Key is leaked", leaked));
    context.msgWarning(
        leakedMessage,
        UString("Key file lists a leaked key (") + leaked + UString("), which anyone can sign with"), index);
    return index;
}

static bool isText(const UINT8 tag)
{
    return tag == DER_TAG_UTF8_STRING
        || tag == DER_TAG_PRINTABLE
        || tag == DER_TAG_TELETEX
        || tag == DER_TAG_IA5_STRING;
}

// The name in two bytes for each character, the high one first
static UString wideText(const UByteArray & value)
{
    const size_t size = (size_t)value.size() / 2;
    std::string swapped;
    for (size_t i = 0; i < size; i++) {
        const int at = (int)(i * 2);
        swapped += value.at(at + 1);
        swapped += value.at(at);
    }
    return uFromUcs2(swapped.data(), swapped.size());
}

// The first text of one kind in a name
static UString partOfName(const UByteArray & der, const DerElement & subject, const UByteArray & kind)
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
            || derValueOf(der, type) != kind
            || !readNextDer(fields, value))
            continue;
        if (isText(value.tag))
            return fieldText(der.constData() + value.valueOffset, value.end - value.valueOffset);
        if (value.tag == DER_TAG_BMP_STRING)
            return wideText(derValueOf(der, value));
    }
    return UString();
}

UString certificateNameOf(const UByteArray & der, const DerElement & subject)
{
    const UByteArray* const kinds[] = { &OID_COMMON_NAME, &OID_ORGANIZATIONAL_UNIT, &OID_ORGANIZATION };
    for (size_t i = 0; i < sizeof(kinds) / sizeof(kinds[0]); i++) {
        const UString name = partOfName(der, subject, *kinds[i]);
        if (!name.isEmpty())
            return name;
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

static bool isAlgorithmPss(const UByteArray & der, DerChildren & algorithm)
{
    // The parameters name the hash in their first optional field. Without it, that is SHA-1
    DerElement parameters;
    DerElement field;
    DerElement hash;
    UByteArray identifier;
    if (!nextDerChild(algorithm, DER_TAG_SEQUENCE, parameters))
        return false;
    DerChildren fields = derChildrenOf(der, parameters);
    if (!nextDerChild(fields, DER_TAG_CONTEXT_0, field))
        return false;
    DerChildren hashes = derChildrenOf(der, field);
    return nextDerChild(hashes, DER_TAG_SEQUENCE, hash)
        && derAlgorithmOf(der, hash, identifier)
        && identifier == OID_SHA256;
}

static UINT8 schemeOf(const UByteArray & der, const DerElement & algorithm)
{
    DerChildren children = derChildrenOf(der, algorithm);
    DerElement oid;
    if (!nextDerChild(children, DER_TAG_OID, oid))
        return CertificateSchemes::Unknown;
    const UByteArray identifier = derValueOf(der, oid);
    if (identifier == OID_SHA256_WITH_RSA)
        return CertificateSchemes::RsaPkcs1Sha256;
    if (identifier == OID_SHA384_WITH_RSA)
        return CertificateSchemes::RsaPkcs1Sha384;
    if (identifier == OID_ECDSA_WITH_SHA384)
        return CertificateSchemes::EcdsaSha384;
    if (identifier == OID_RSASSA_PSS && isAlgorithmPss(der, children))
        return CertificateSchemes::RsaPssSha256;
    return CertificateSchemes::Unknown;
}

// The key is a point: a byte that says that both of its coordinates follow, and these
static bool readCurveKey(const UByteArray & der, const DerElement & keyInfo, UByteArray & key)
{
    DerChildren children = derChildrenOf(der, keyInfo);
    DerElement algorithm;
    DerElement bits;
    if (!nextDerChild(children, DER_TAG_SEQUENCE, algorithm) || !nextDerChild(children, DER_TAG_BIT_STRING, bits))
        return false;
    DerChildren parts = derChildrenOf(der, algorithm);
    DerElement kind;
    DerElement curve;
    if (!nextDerChild(parts, DER_TAG_OID, kind) || !nextDerChild(parts, DER_TAG_OID, curve))
        return false;
    if (derValueOf(der, kind) != OID_EC_PUBLIC_KEY || derValueOf(der, curve) != OID_P384)
        return false;
    const UByteArray point = derValueOf(der, bits);
    static const UByteArray START("\x00\x04", 2); // No unused bits, and a point with both coordinates
    if (point.left(START.size()) != START || point.size() != START.size() + 2 * ECDSA_P384_SIZE)
        return false;
    key = point.mid(START.size());
    return true;
}

static void readKey(const UByteArray & der, const DerElement & keyInfo, Certificate & certificate)
{
    RsaKey rsa;
    if (readRsaKey(der, keyInfo, rsa) == NULL) {
        certificate.keyKind = CertificateKeys::Rsa;
        certificate.key = rsa.modulus;
        certificate.exponent = rsa.exponent;
    }
    else if (readCurveKey(der, keyInfo, certificate.key))
        certificate.keyKind = CertificateKeys::EcdsaP384;
}

static bool readCertificate(const UByteArray & data, const UINT32 offset, Certificate & certificate)
{
    DerElement whole;
    if (!readDerElement(data, offset, (UINT32)data.size(), whole) || whole.tag != DER_TAG_SEQUENCE)
        return false;
    certificate.bytes = derBytesOf(data, whole);
    const UByteArray & der = certificate.bytes;
    DerElement element;
    CertificateFields fields;
    if (!readDerElement(der, 0, (UINT32)der.size(), element) || !readCertificateFields(der, element, fields))
        return false;
    DerChildren children = derChildrenOf(der, element);
    DerElement body;
    DerElement algorithm;
    DerElement bits;
    if (!nextDerChild(children, DER_TAG_SEQUENCE, body)
        || !nextDerChild(children, DER_TAG_SEQUENCE, algorithm)
        || !nextDerChild(children, DER_TAG_BIT_STRING, bits))
        return false;
    certificate.signedPart = derBytesOf(der, body);
    certificate.signature = derValueOf(der, bits).mid(1); // Behind the number of unused bits
    certificate.scheme = schemeOf(der, algorithm);
    certificate.name = certificateNameOf(der, fields.subject);
    certificate.subject = fields.subject;
    certificate.issuer = fields.issuer;
    readKey(der, fields.key, certificate);
    return true;
}

std::vector<Certificate> readCertificates(const UByteArray & data)
{
    std::vector<Certificate> certificates;
    UINT32 offset = 0;
    while (certificates.size() < MAX_CERTIFICATES) {
        Certificate certificate = { };
        if (!readCertificate(data, offset, certificate))
            break;
        offset += (UINT32)certificate.bytes.size();
        certificates.push_back(certificate);
    }
    return certificates;
}

// Two integers, which become numbers of the size of a coordinate. Returns nothing for one that is larger
static UByteArray curveSignatureOf(const UByteArray & der)
{
    DerElement pair;
    if (!readDerElement(der, 0, (UINT32)der.size(), pair) || pair.tag != DER_TAG_SEQUENCE)
        return UByteArray();
    DerChildren numbers = derChildrenOf(der, pair);
    UByteArray signature;
    for (int i = 0; i < 2; i++) {
        DerElement number;
        if (!nextDerChild(numbers, DER_TAG_INTEGER, number))
            return UByteArray();
        const UByteArray value = derUnsignedOf(derValueOf(der, number));
        if (value.size() > ECDSA_P384_SIZE)
            return UByteArray();
        signature += UByteArray(ECDSA_P384_SIZE - value.size(), '\0') + value;
    }
    return signature;
}

static UINT8 checkCurveSignature(const Certificate & signer, const UByteArray & signature, const UByteArray & data)
{
    const UByteArray numbers = curveSignatureOf(signature);
    if (signer.keyKind != CertificateKeys::EcdsaP384 || numbers.isEmpty())
        return IntegrityResults::Invalid;
    const UByteArray hash = hashOf(TCG_HASH_ALGORITHM_ID_SHA384, data);
    const ecdsa_signature_check check =
        ecdsa_check_signature(ECDSA_P384_SIZE, reinterpret_cast<const UINT8*>(signer.key.constData()),
                              reinterpret_cast<const UINT8*>(numbers.constData()),
                              reinterpret_cast<const UINT8*>(hash.constData()), (UINT32)hash.size());
    return integrityResultOf(check == ECDSA_SIGNATURE_VALID);
}

UINT8 checkSignatureWith(const Certificate & signer, const UINT8 scheme, const UByteArray & signature,
                         const UByteArray & data)
{
    if (scheme == CertificateSchemes::Unknown || signer.keyKind == CertificateKeys::Unknown)
        return IntegrityResults::NotVerified;
    if (scheme == CertificateSchemes::EcdsaSha384)
        return checkCurveSignature(signer, signature, data);
    if (signer.keyKind != CertificateKeys::Rsa)
        return IntegrityResults::Invalid;
    UINT16 padding = TCG_SIGNATURE_SCHEME_ID_RSASSA;
    if (scheme == CertificateSchemes::RsaPssSha256)
        padding = TCG_SIGNATURE_SCHEME_ID_RSAPSS;
    UINT16 hash = TCG_HASH_ALGORITHM_ID_SHA256;
    if (scheme == CertificateSchemes::RsaPkcs1Sha384)
        hash = TCG_HASH_ALGORITHM_ID_SHA384;
    const rsa_signature_check check = rsa_check_signature(
        reinterpret_cast<const UINT8*>(signer.key.constData()), (UINT32)signer.key.size(), signer.exponent,
        reinterpret_cast<const UINT8*>(signature.constData()), (UINT32)signature.size(), padding, hash,
        reinterpret_cast<const UINT8*>(data.constData()), (UINT32)data.size());
    if (check == RSA_SIGNATURE_NOT_SUPPORTED)
        return IntegrityResults::NotVerified;
    return integrityResultOf(check == RSA_SIGNATURE_VALID);
}

UINT8 verifyCertificateChain(const std::vector<Certificate> & chain)
{
    if (chain.empty())
        return IntegrityResults::Invalid;
    UINT8 result = IntegrityResults::Valid;
    for (size_t i = 0; i + 1 < chain.size(); i++) {
        const UINT8 link =
            checkSignatureWith(chain[i + 1], chain[i].scheme, chain[i].signature, chain[i].signedPart);
        if (link == IntegrityResults::Invalid)
            return link;
        if (link != IntegrityResults::Valid)
            result = link;
    }
    return result;
}

static UByteArray subjectOf(const Certificate & certificate)
{
    return derBytesOf(certificate.bytes, certificate.subject);
}

static UByteArray issuerOf(const Certificate & certificate)
{
    return derBytesOf(certificate.bytes, certificate.issuer);
}

bool isSelfIssued(const Certificate & certificate)
{
    return subjectOf(certificate) == issuerOf(certificate);
}

// Several certificates can have the name of the issuer, and then the one that signed counts. Returns the number of
// certificates when there is none
static size_t findIssuer(const std::vector<Certificate> & certificates, const Certificate & issued)
{
    const UByteArray name = issuerOf(issued);
    size_t found = certificates.size();
    for (size_t i = 0; i < certificates.size(); i++) {
        if (subjectOf(certificates[i]) != name)
            continue;
        if (checkSignatureWith(certificates[i], issued.scheme, issued.signature, issued.signedPart)
            == IntegrityResults::Valid)
            return i;
        if (found == certificates.size())
            found = i;
    }
    return found;
}

std::vector<Certificate> certificateChainOf(std::vector<Certificate> certificates, const size_t first)
{
    std::vector<Certificate> chain;
    size_t next = first;
    while (next < certificates.size()) {
        chain.push_back(certificates[next]);
        certificates.erase(certificates.begin() + (std::ptrdiff_t)next); // So a circle ends
        if (isSelfIssued(chain.back()))
            break;
        next = findIssuer(certificates, chain.back());
    }
    return chain;
}
