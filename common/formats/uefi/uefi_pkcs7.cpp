/* uefi_pkcs7.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The verifier of PKCS#7 signatures.
 */

#include "uefi_pkcs7.h"

#include "../../certificates.h"
#include "../../crypto/rsa.h"
#include "../../parsercontext.h"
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

static const char* const CANT_BE_READ = "it can't be read";
static const char* const NO_CERTIFICATE = "the signer's certificate isn't in it";

static UINT16 hashAlgorithmOf(const UByteArray & identifier)
{
    if (identifier == OID_SHA256)
        return TCG_HASH_ALGORITHM_ID_SHA256;
    if (identifier == OID_SHA384)
        return TCG_HASH_ALGORITHM_ID_SHA384;
    return 0;
}

// SignedData is the content of a ContentInfo, or stands on its own, and then starts with its version
static bool signedDataOf(const UByteArray & der, DerElement & signedData)
{
    DerElement top;
    if (!readDerElement(der, 0, (UINT32)der.size(), top) || top.tag != DER_TAG_SEQUENCE)
        return false;
    DerChildren children = derChildrenOf(der, top);
    DerElement type;
    if (!nextDerChild(children, DER_TAG_OID, type)) {
        signedData = top;
        return true;
    }
    DerElement content;
    if (derValueOf(der, type) != OID_SIGNED_DATA || !nextDerChild(children, DER_TAG_CONTEXT_0, content))
        return false;
    DerChildren inner = derChildrenOf(der, content);
    return nextDerChild(inner, DER_TAG_SEQUENCE, signedData);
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
    DerChildren children = derChildrenOf(der, embedded);
    DerElement bytes;
    if (!nextDerChild(children, DER_TAG_OCTET_STRING, bytes))
        return false;
    content = derValueOf(der, bytes);
    return true;
}

// The signed data is kept apart from the signature or held inside it, and the caller says which it expects
static const char* readSignedData(const UByteArray & der, const DerElement & signedData, const bool dataInside,
                                  SignedDataParts & parts)
{
    DerChildren children = derChildrenOf(der, signedData);
    DerElement version;
    DerElement algorithms;
    DerElement content;
    if (!nextDerChild(children, DER_TAG_INTEGER, version)
        || !nextDerChild(children, DER_TAG_SET, algorithms)
        || !nextDerChild(children, DER_TAG_SEQUENCE, content))
        return CANT_BE_READ;
    DerChildren contentChildren = derChildrenOf(der, content);
    DerElement type;
    DerElement embedded;
    if (!nextDerChild(contentChildren, DER_TAG_OID, type))
        return CANT_BE_READ;
    const bool hasContent = nextDerChild(contentChildren, DER_TAG_CONTEXT_0, embedded);
    if (hasContent && !dataInside)
        return "it holds the signed data itself";
    if (!hasContent && dataInside)
        return "it doesn't hold the data it signs";
    if (dataInside && !readContent(der, embedded, parts.content))
        return CANT_BE_READ;

    DerElement revocations;
    DerElement signers;
    parts.hasCertificates = nextDerChild(children, DER_TAG_CONTEXT_0, parts.certificates);
    (void)nextDerChild(children, DER_TAG_CONTEXT_1, revocations);
    if (!nextDerChild(children, DER_TAG_SET, signers))
        return CANT_BE_READ;
    DerChildren signerChildren = derChildrenOf(der, signers);
    if (!nextDerChild(signerChildren, DER_TAG_SEQUENCE, parts.signer))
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
    DerChildren children = derChildrenOf(der, element);
    DerElement version;
    DerElement identifier;
    if (!nextDerChild(children, DER_TAG_INTEGER, version))
        return CANT_BE_READ;
    if (!nextDerChild(children, DER_TAG_SEQUENCE, identifier))
        return "the signer is named by the identifier of its key";
    DerChildren names = derChildrenOf(der, identifier);
    DerElement issuer;
    DerElement serial;
    if (!nextDerChild(names, DER_TAG_SEQUENCE, issuer) || !nextDerChild(names, DER_TAG_INTEGER, serial))
        return CANT_BE_READ;
    signer.issuer = derBytesOf(der, issuer);
    signer.serial = derValueOf(der, serial);

    DerElement digest;
    UByteArray hash;
    if (!nextDerChild(children, DER_TAG_SEQUENCE, digest) || !derAlgorithmOf(der, digest, hash))
        return CANT_BE_READ;
    signer.hashAlgorithm = hashAlgorithmOf(hash);
    signer.hasAttributes = nextDerChild(children, DER_TAG_CONTEXT_0, signer.attributes);
    DerElement algorithm;
    DerElement signature;
    UByteArray scheme;
    if (!nextDerChild(children, DER_TAG_SEQUENCE, algorithm)
        || !derAlgorithmOf(der, algorithm, scheme)
        || !nextDerChild(children, DER_TAG_OCTET_STRING, signature)
        || signature.end == signature.valueOffset)
        return CANT_BE_READ;
    if (signer.hashAlgorithm == 0)
        return "the hash isn't supported";
    if (!isRsaScheme(scheme, signer.hashAlgorithm))
        return "the signature algorithm isn't supported";
    signer.signature = derValueOf(der, signature);
    return NULL;
}

// The key and the name of the signer, from its certificate
struct SignerKey {
    RsaKey rsa;
    UString name;
    UByteArray certificate;
};

static const char* findSignerKey(const UByteArray & der, const SignedDataParts & parts, const SignerInfo & signer,
                                 SignerKey & key)
{
    if (!parts.hasCertificates)
        return NO_CERTIFICATE;
    DerChildren certificates = derChildrenOf(der, parts.certificates);
    DerElement certificate;
    while (readNextDer(certificates, certificate)) {
        CertificateFields fields;
        if (certificate.tag != DER_TAG_SEQUENCE || !readCertificateFields(der, certificate, fields))
            continue;
        if (derValueOf(der, fields.serial) != signer.serial || derBytesOf(der, fields.issuer) != signer.issuer)
            continue;
        key.name = certificateNameOf(der, fields.subject);
        key.certificate = derBytesOf(der, certificate);
        return readRsaKey(der, fields.key, key.rsa);
    }
    return NO_CERTIFICATE;
}

// The hash of the signed data among the attributes, in the first value of its attribute
static bool messageDigestOf(const UByteArray & der, const DerElement & attributes, UByteArray & digest)
{
    DerChildren children = derChildrenOf(der, attributes);
    DerElement attribute;
    while (readNextDer(children, attribute)) {
        DerChildren fields = derChildrenOf(der, attribute);
        DerElement type;
        DerElement values;
        if (!nextDerChild(fields, DER_TAG_OID, type) || derValueOf(der, type) != OID_MESSAGE_DIGEST)
            continue;
        if (!nextDerChild(fields, DER_TAG_SET, values))
            return false;
        DerChildren valueChildren = derChildrenOf(der, values);
        DerElement value;
        if (!nextDerChild(valueChildren, DER_TAG_OCTET_STRING, value))
            return false;
        digest = derValueOf(der, value);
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
        signedBytes = derBytesOf(der, signer.attributes);
        signedBytes.data()[0] = (char)DER_TAG_SET;
    }
    const rsa_signature_check check = rsa_check_signature(
        reinterpret_cast<const UINT8*>(key.rsa.modulus.constData()), (UINT32)key.rsa.modulus.size(),
        key.rsa.exponent, reinterpret_cast<const UINT8*>(signer.signature.constData()),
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

// The name of a certificate's issuer
static UString issuerNameOf(const Certificate & certificate)
{
    return certificateNameOf(certificate.bytes, certificate.issuer);
}

static void followIssuers(const UByteArray & der, const SignedDataParts & parts, const UByteArray & signer,
                          Pkcs7Signature & result)
{
    const UByteArray all = derValueOf(der, parts.certificates);
    std::vector<Certificate> certificates = readCertificates(all);
    int readSize = 0;
    for (size_t i = 0; i < certificates.size(); i++)
        readSize += (int)certificates[i].bytes.size();
    const bool hasMore = !readCertificates(all.mid(readSize)).empty();
    size_t first = 0;
    while (first < certificates.size() && certificates[first].bytes != signer)
        first++;
    if (first == certificates.size()) {
        const std::vector<Certificate> found = readCertificates(signer);
        certificates.insert(certificates.end(), found.begin(), found.end());
    }
    const std::vector<Certificate> chain = certificateChainOf(certificates, first);
    if (chain.empty())
        return;
    for (size_t i = 0; i + 1 < chain.size(); i++)
        result.issuers.push_back(issuerNameOf(chain[i]));
    const bool isLastIssued = !isSelfIssued(chain.back());
    result.tooManyCertificates = isLastIssued && hasMore;
    result.rootMissing = isLastIssued && !hasMore;
    if (isLastIssued)
        result.issuers.push_back(issuerNameOf(chain.back()));
    if (chain.size() > 1)
        result.chainResult = verifyCertificateChain(chain);
}

static Pkcs7Signature verifySignature(ParserContext & context, const UByteArray & signature, const bool dataInside,
                                      const UByteArray & data)
{
    Pkcs7Signature result;
    result.result = IntegrityResults::NotVerified;
    result.hashAlgorithm = 0;
    result.notVerified = "the image has too many signatures";
    result.rootMissing = false;
    result.tooManyCertificates = false;
    result.chainResult = IntegrityResults::NotVerified;
    if (!context.mayVerifySignature())
        return result;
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
    if (!key.certificate.isEmpty())
        followIssuers(signature, parts, key.certificate, result);
    if (result.notVerified)
        return result;
    const UByteArray & signedBytes = dataInside ? parts.content : data;
    result.result = checkSignature(signature, signer, key, signedBytes, result.notVerified);
    return result;
}

Pkcs7Signature verifyPkcs7Signature(ParserContext & context, const UByteArray & signature, const UByteArray & data)
{
    return verifySignature(context, signature, false, data);
}

Pkcs7Signature verifyPkcs7SignatureOfContent(ParserContext & context, const UByteArray & signature)
{
    return verifySignature(context, signature, true, UByteArray());
}

void addPkcs7Signer(ItemInfo & info, const Pkcs7Signature & signature)
{
    if (signature.signer.isEmpty())
        return;
    info.text("Signer", signature.signer);
    if (signature.issuers.empty())
        info.text("Issuer", UString("the signer itself"));
    for (size_t i = 0; i < signature.issuers.size(); i++)
        info.text("Issuer", signature.issuers[i]);
    const size_t missing = signature.rootMissing ? 1 : 0;
    if (signature.tooManyCertificates) {
        info.notVerified("Certificates", "there are too many");
    }
    else if (signature.issuers.size() > missing) {
        if (signature.chainResult == IntegrityResults::NotVerified)
            info.notVerified("Certificates", "a kind of signature isn't supported");
        else
            info.result("Certificates", signature.chainResult == IntegrityResults::Valid);
    }
    if (signature.rootMissing)
        info.text("Root certificate", UString("not in the signature"));
}

UByteArray pkcs7Content(const UByteArray & signature)
{
    DerElement signedData;
    SignedDataParts parts;
    if (!signedDataOf(signature, signedData) || readSignedData(signature, signedData, true, parts) != NULL)
        return UByteArray();
    return parts.content;
}
