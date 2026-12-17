/* uefi_pkcs7.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The verifier of PKCS#7 signatures, with the reader of the DER they are written in.
 */

#include "uefi_pkcs7.h"

#include "../../bytereader.h"
#include "../../crypto/rsa.h"
#include "../../records.h"
#include "../../utility.h"

// The object identifiers a signature is read by, as DER writes them
// 1.2.840.113549.1.7.2, SignedData
static const UByteArray OID_SIGNED_DATA("\x2A\x86\x48\x86\xF7\x0D\x01\x07\x02", 9);
// 1.2.840.113549.1.9.4, the hash of the signed data among the attributes
static const UByteArray OID_MESSAGE_DIGEST("\x2A\x86\x48\x86\xF7\x0D\x01\x09\x04", 9);
// 1.2.840.113549.1.1.1, RSA keys, and RSA signatures of a hash the signer names apart
static const UByteArray OID_RSA_ENCRYPTION("\x2A\x86\x48\x86\xF7\x0D\x01\x01\x01", 9);
// 1.2.840.113549.1.1.12, the same signature of a SHA-384 hash, which some signers name so
static const UByteArray OID_SHA384_WITH_RSA("\x2A\x86\x48\x86\xF7\x0D\x01\x01\x0C", 9);
// 2.16.840.1.101.3.4.2.1 and 2.16.840.1.101.3.4.2.2
static const UByteArray OID_SHA256("\x60\x86\x48\x01\x65\x03\x04\x02\x01", 9);
static const UByteArray OID_SHA384("\x60\x86\x48\x01\x65\x03\x04\x02\x02", 9);
// 2.5.4.3, the common name in a certificate's subject
static const UByteArray OID_COMMON_NAME("\x55\x04\x03", 3);

static const char* const CANT_BE_READ = "it can't be read";
static const char* const NO_CERTIFICATE = "the signer's certificate isn't in it";

// An element: its tag, and where it and its value are in the signature
struct DerElement {
    UINT8 tag;
    UINT32 offset;
    UINT32 valueOffset;
    UINT32 end;
};

// The children of an element, read one after another
struct DerChildren {
    const UByteArray & der;
    UINT32 next;
    UINT32 end;
};

// Reads the element at the offset, which has to end by the end given. DER has no indefinite lengths, and lengths
// of more than 4 bytes can't fit
static bool readElement(const UByteArray & der, const UINT32 offset, const UINT32 end, DerElement & element)
{
    const ByteReader reader(der);
    UINT8 tag = 0;
    UINT8 first = 0;
    if (offset >= end || !reader.read(offset, tag) || !reader.read((UINT64)offset + 1, first))
        return false;
    if ((tag & DER_TAG_NUMBER_MASK) == DER_TAG_NUMBER_MASK)
        return false;
    UINT64 length = first;
    UINT64 valueOffset = (UINT64)offset + 2;
    if (first & DER_LENGTH_LONG) {
        const UINT32 count = first & (DER_LENGTH_LONG - 1);
        if (count == 0 || count > sizeof(UINT32))
            return false;
        length = 0;
        for (UINT32 i = 0; i < count; i++) {
            UINT8 byte = 0;
            if (!reader.read(valueOffset + i, byte))
                return false;
            length = (length << 8) | byte;
        }
        valueOffset += count;
    }
    if (valueOffset + length > end)
        return false;
    element.tag = tag;
    element.offset = offset;
    element.valueOffset = (UINT32)valueOffset;
    element.end = (UINT32)(valueOffset + length);
    return true;
}

static DerChildren childrenOf(const UByteArray & der, const DerElement & parent)
{
    DerChildren children = { der, parent.valueOffset, parent.end };
    return children;
}

static bool readNext(DerChildren & children, DerElement & child)
{
    if (!readElement(children.der, children.next, children.end, child))
        return false;
    children.next = child.end;
    return true;
}

// Reads the next child if it has the tag given, so an optional field that isn't there is left for the next read
static bool nextChild(DerChildren & children, const UINT8 tag, DerElement & child)
{
    if (!readElement(children.der, children.next, children.end, child) || child.tag != tag)
        return false;
    children.next = child.end;
    return true;
}

static UByteArray valueOf(const UByteArray & der, const DerElement & element)
{
    return der.mid((int)element.valueOffset, (int)(element.end - element.valueOffset));
}

static UByteArray bytesOf(const UByteArray & der, const DerElement & element)
{
    return der.mid((int)element.offset, (int)(element.end - element.offset));
}

// The identifier of an algorithm, which its parameters may follow
static bool algorithmOf(const UByteArray & der, const DerElement & algorithm, UByteArray & identifier)
{
    DerChildren children = childrenOf(der, algorithm);
    DerElement oid;
    if (!nextChild(children, DER_TAG_OID, oid))
        return false;
    identifier = valueOf(der, oid);
    return true;
}

static UINT16 hashAlgorithmOf(const UByteArray & identifier)
{
    if (identifier == OID_SHA256)
        return TCG_HASH_ALGORITHM_ID_SHA256;
    if (identifier == OID_SHA384)
        return TCG_HASH_ALGORITHM_ID_SHA384;
    return 0;
}

// An integer as a number without a sign: DER puts a zero byte in front of one whose highest bit is set
static UByteArray unsignedValue(const UByteArray & value)
{
    int first = 0;
    while (first < value.size() && value[(uint32_t)first] == 0)
        first++;
    return value.mid(first);
}

// SignedData is the content of a ContentInfo, or stands on its own, and then starts with its version
static bool signedDataOf(const UByteArray & der, DerElement & signedData)
{
    DerElement top;
    if (!readElement(der, 0, (UINT32)der.size(), top) || top.tag != DER_TAG_SEQUENCE)
        return false;
    DerChildren children = childrenOf(der, top);
    DerElement type;
    if (!nextChild(children, DER_TAG_OID, type)) {
        signedData = top;
        return true;
    }
    DerElement content;
    if (valueOf(der, type) != OID_SIGNED_DATA || !nextChild(children, DER_TAG_CONTEXT_0, content))
        return false;
    DerChildren inner = childrenOf(der, content);
    return nextChild(inner, DER_TAG_SEQUENCE, signedData);
}

// The parts of SignedData a signature is verified with
struct SignedDataParts {
    bool hasCertificates;
    DerElement certificates;
    DerElement signer;
    UByteArray content; // The data it signs, when it holds that data
};

// The data inside SignedData is the value of an OCTET STRING in the content's first optional field
static bool readContent(const UByteArray & der, const DerElement & embedded, UByteArray & content)
{
    DerChildren children = childrenOf(der, embedded);
    DerElement bytes;
    if (!nextChild(children, DER_TAG_OCTET_STRING, bytes))
        return false;
    content = valueOf(der, bytes);
    return true;
}

// The signed data is kept apart from the signature or held inside it, and the caller says which it expects
static const char* readSignedData(const UByteArray & der, const DerElement & signedData, const bool dataInside,
                                  SignedDataParts & parts)
{
    DerChildren children = childrenOf(der, signedData);
    DerElement version;
    DerElement algorithms;
    DerElement content;
    if (!nextChild(children, DER_TAG_INTEGER, version)
        || !nextChild(children, DER_TAG_SET, algorithms)
        || !nextChild(children, DER_TAG_SEQUENCE, content))
        return CANT_BE_READ;
    DerChildren contentChildren = childrenOf(der, content);
    DerElement type;
    DerElement embedded;
    if (!nextChild(contentChildren, DER_TAG_OID, type))
        return CANT_BE_READ;
    const bool hasContent = nextChild(contentChildren, DER_TAG_CONTEXT_0, embedded);
    if (hasContent && !dataInside)
        return "it holds the signed data itself";
    if (!hasContent && dataInside)
        return "it doesn't hold the data it signs";
    if (dataInside && !readContent(der, embedded, parts.content))
        return CANT_BE_READ;

    DerElement revocations;
    DerElement signers;
    parts.hasCertificates = nextChild(children, DER_TAG_CONTEXT_0, parts.certificates);
    (void)nextChild(children, DER_TAG_CONTEXT_1, revocations);
    if (!nextChild(children, DER_TAG_SET, signers))
        return CANT_BE_READ;
    DerChildren signerChildren = childrenOf(der, signers);
    if (!nextChild(signerChildren, DER_TAG_SEQUENCE, parts.signer))
        return "it has no signer";
    if (signerChildren.next != signerChildren.end)
        return "it has several signers";
    return NULL;
}

// An RSA signature, under the plain identifier or one that names the signer's own hash
static bool isRsaScheme(const UByteArray & scheme, const UINT16 hashAlgorithm)
{
    if (scheme == OID_SHA384_WITH_RSA)
        return hashAlgorithm == TCG_HASH_ALGORITHM_ID_SHA384;
    return scheme == OID_RSA_ENCRYPTION;
}

// What a signer says about itself
struct SignerInfo {
    UByteArray issuer; // The whole name of the issuer of the signer's certificate
    UByteArray serial; // The serial number of the certificate
    UINT16 hashAlgorithm;
    bool hasAttributes;
    DerElement attributes;
    UByteArray signature;
};

// The signer names its certificate by the certificate's issuer and serial number, or by the identifier of its
// key, which only certificates with an extension for it have
static const char* readSignerInfo(const UByteArray & der, const DerElement & element, SignerInfo & signer)
{
    signer.hashAlgorithm = 0;
    DerChildren children = childrenOf(der, element);
    DerElement version;
    DerElement identifier;
    if (!nextChild(children, DER_TAG_INTEGER, version))
        return CANT_BE_READ;
    if (!nextChild(children, DER_TAG_SEQUENCE, identifier))
        return "the signer is named by the identifier of its key";
    DerChildren names = childrenOf(der, identifier);
    DerElement issuer;
    DerElement serial;
    if (!nextChild(names, DER_TAG_SEQUENCE, issuer) || !nextChild(names, DER_TAG_INTEGER, serial))
        return CANT_BE_READ;
    signer.issuer = bytesOf(der, issuer);
    signer.serial = valueOf(der, serial);

    DerElement digest;
    UByteArray hash;
    if (!nextChild(children, DER_TAG_SEQUENCE, digest) || !algorithmOf(der, digest, hash))
        return CANT_BE_READ;
    signer.hashAlgorithm = hashAlgorithmOf(hash);
    signer.hasAttributes = nextChild(children, DER_TAG_CONTEXT_0, signer.attributes);
    DerElement algorithm;
    DerElement signature;
    UByteArray scheme;
    if (!nextChild(children, DER_TAG_SEQUENCE, algorithm)
        || !algorithmOf(der, algorithm, scheme)
        || !nextChild(children, DER_TAG_OCTET_STRING, signature)
        || signature.end == signature.valueOffset)
        return CANT_BE_READ;
    if (signer.hashAlgorithm == 0)
        return "the hash isn't supported";
    if (!isRsaScheme(scheme, signer.hashAlgorithm))
        return "the signature algorithm isn't supported";
    signer.signature = valueOf(der, signature);
    return NULL;
}

// The fields of a certificate that tell whose it is, and its key
struct CertificateFields {
    DerElement serial;
    DerElement issuer;
    DerElement subject;
    DerElement key;
};

static bool readCertificateFields(const UByteArray & der, const DerElement & certificate,
                                  CertificateFields & fields)
{
    DerChildren children = childrenOf(der, certificate);
    DerElement body;
    if (!nextChild(children, DER_TAG_SEQUENCE, body))
        return false;
    DerChildren bodyFields = childrenOf(der, body);
    DerElement version;
    DerElement algorithm;
    DerElement validity;
    (void)nextChild(bodyFields, DER_TAG_CONTEXT_0, version);
    if (!nextChild(bodyFields, DER_TAG_INTEGER, fields.serial)
        || !nextChild(bodyFields, DER_TAG_SEQUENCE, algorithm)
        || !nextChild(bodyFields, DER_TAG_SEQUENCE, fields.issuer))
        return false;
    return nextChild(bodyFields, DER_TAG_SEQUENCE, validity)
        && nextChild(bodyFields, DER_TAG_SEQUENCE, fields.subject)
        && nextChild(bodyFields, DER_TAG_SEQUENCE, fields.key);
}

static bool isText(const UINT8 tag)
{
    return tag == DER_TAG_UTF8_STRING
        || tag == DER_TAG_PRINTABLE
        || tag == DER_TAG_TELETEX
        || tag == DER_TAG_IA5_STRING;
}

// The common name in a certificate's subject, from the first part of the name that holds it as text
static UString commonNameOf(const UByteArray & der, const DerElement & subject)
{
    DerChildren parts = childrenOf(der, subject);
    DerElement part;
    while (readNext(parts, part)) {
        DerChildren attributes = childrenOf(der, part);
        DerElement attribute;
        if (part.tag != DER_TAG_SET || !nextChild(attributes, DER_TAG_SEQUENCE, attribute))
            continue;
        DerChildren fields = childrenOf(der, attribute);
        DerElement type;
        DerElement value;
        if (!nextChild(fields, DER_TAG_OID, type)
            || valueOf(der, type) != OID_COMMON_NAME
            || !readNext(fields, value))
            continue;
        if (isText(value.tag))
            return fieldText(der.constData() + value.valueOffset, value.end - value.valueOffset);
    }
    return UString();
}

// The key and the name of the signer
struct SignerKey {
    UByteArray modulus;
    UINT32 exponent;
    UString name;
};

// The key is a bit string that holds the modulus and the exponent, behind a byte with the number of bits unused
static const char* readRsaKey(const UByteArray & der, const DerElement & keyInfo, SignerKey & key)
{
    DerChildren children = childrenOf(der, keyInfo);
    DerElement algorithm;
    DerElement bits;
    UByteArray identifier;
    if (!nextChild(children, DER_TAG_SEQUENCE, algorithm)
        || !algorithmOf(der, algorithm, identifier)
        || !nextChild(children, DER_TAG_BIT_STRING, bits))
        return CANT_BE_READ;
    if (identifier != OID_RSA_ENCRYPTION)
        return "the signer's key isn't an RSA key";
    DerElement numbers;
    if (!readElement(der, bits.valueOffset + 1, bits.end, numbers) || numbers.tag != DER_TAG_SEQUENCE)
        return CANT_BE_READ;
    DerChildren values = childrenOf(der, numbers);
    DerElement modulus;
    DerElement exponent;
    if (!nextChild(values, DER_TAG_INTEGER, modulus) || !nextChild(values, DER_TAG_INTEGER, exponent))
        return CANT_BE_READ;
    key.modulus = unsignedValue(valueOf(der, modulus));
    const UByteArray exponentBytes = unsignedValue(valueOf(der, exponent));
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
    SignerKey key;
    if (!readElement(der, 0, (UINT32)der.size(), keyInfo) || keyInfo.tag != DER_TAG_SEQUENCE)
        return UByteArray();
    if (readRsaKey(der, keyInfo, key) != NULL)
        return UByteArray();
    return key.modulus;
}

static const char* findSignerKey(const UByteArray & der, const SignedDataParts & parts, const SignerInfo & signer,
                                 SignerKey & key)
{
    if (!parts.hasCertificates)
        return NO_CERTIFICATE;
    DerChildren certificates = childrenOf(der, parts.certificates);
    DerElement certificate;
    while (readNext(certificates, certificate)) {
        CertificateFields fields;
        if (certificate.tag != DER_TAG_SEQUENCE || !readCertificateFields(der, certificate, fields))
            continue;
        if (valueOf(der, fields.serial) != signer.serial || bytesOf(der, fields.issuer) != signer.issuer)
            continue;
        key.name = commonNameOf(der, fields.subject);
        return readRsaKey(der, fields.key, key);
    }
    return NO_CERTIFICATE;
}

// The hash of the signed data among the attributes, in the first value of its attribute
static bool messageDigestOf(const UByteArray & der, const DerElement & attributes, UByteArray & digest)
{
    DerChildren children = childrenOf(der, attributes);
    DerElement attribute;
    while (readNext(children, attribute)) {
        DerChildren fields = childrenOf(der, attribute);
        DerElement type;
        DerElement values;
        if (!nextChild(fields, DER_TAG_OID, type) || valueOf(der, type) != OID_MESSAGE_DIGEST)
            continue;
        if (!nextChild(fields, DER_TAG_SET, values))
            return false;
        DerChildren valueChildren = childrenOf(der, values);
        DerElement value;
        if (!nextChild(valueChildren, DER_TAG_OCTET_STRING, value))
            return false;
        digest = valueOf(der, value);
        return true;
    }
    return false;
}

// With attributes, the signer signs them, and they hold the hash of the data. They are signed as DER writes a set,
// though SignerInfo tags them as its first optional field
static UINT8 checkSignature(const UByteArray & der, const SignerInfo & signer, const SignerKey & key,
                            const UByteArray & data, const char*& notVerified)
{
    UByteArray signedBytes = data;
    if (signer.hasAttributes) {
        UByteArray digest;
        if (!messageDigestOf(der, signer.attributes, digest)) {
            notVerified = "its attributes hold no hash of the data";
            return IntegrityResults::NotVerified;
        }
        if (digest != hashOf(signer.hashAlgorithm, data))
            return IntegrityResults::Invalid;
        signedBytes = bytesOf(der, signer.attributes);
        signedBytes.data()[0] = (char)DER_TAG_SET;
    }
    const rsa_signature_check check =
        rsa_check_signature(reinterpret_cast<const UINT8*>(key.modulus.constData()), (UINT32)key.modulus.size(),
                            key.exponent, reinterpret_cast<const UINT8*>(signer.signature.constData()),
                            (UINT32)signer.signature.size(), TCG_SIGNATURE_SCHEME_ID_RSASSA, signer.hashAlgorithm,
                            reinterpret_cast<const UINT8*>(signedBytes.constData()), (UINT32)signedBytes.size());
    if (check == RSA_SIGNATURE_NOT_SUPPORTED) {
        notVerified = "the signer's key isn't supported";
        return IntegrityResults::NotVerified;
    }
    if (check == RSA_SIGNATURE_VALID)
        return IntegrityResults::Valid;
    return IntegrityResults::Invalid;
}

static Pkcs7Signature verifySignature(const UByteArray & signature, const bool dataInside, const UByteArray & data)
{
    Pkcs7Signature result;
    result.result = IntegrityResults::NotVerified;
    result.hashAlgorithm = 0;
    result.notVerified = CANT_BE_READ;
    DerElement signedData;
    if (!signedDataOf(signature, signedData))
        return result;
    SignedDataParts parts;
    result.notVerified = readSignedData(signature, signedData, dataInside, parts);
    if (result.notVerified)
        return result;
    SignerInfo signer;
    result.notVerified = readSignerInfo(signature, parts.signer, signer);
    result.hashAlgorithm = signer.hashAlgorithm;
    if (result.notVerified)
        return result;
    SignerKey key;
    result.notVerified = findSignerKey(signature, parts, signer, key);
    result.signer = key.name;
    if (result.notVerified)
        return result;
    const UByteArray & signedBytes = dataInside ? parts.content : data;
    result.result = checkSignature(signature, signer, key, signedBytes, result.notVerified);
    return result;
}

Pkcs7Signature verifyPkcs7Signature(const UByteArray & signature, const UByteArray & data)
{
    return verifySignature(signature, false, data);
}

Pkcs7Signature verifyPkcs7SignatureOfContent(const UByteArray & signature)
{
    return verifySignature(signature, true, UByteArray());
}

UByteArray pkcs7Content(const UByteArray & signature)
{
    DerElement signedData;
    SignedDataParts parts;
    if (!signedDataOf(signature, signedData) || readSignedData(signature, signedData, true, parts) != NULL)
        return UByteArray();
    return parts.content;
}
