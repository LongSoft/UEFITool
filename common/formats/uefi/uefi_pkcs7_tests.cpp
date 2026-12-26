/* uefi_pkcs7_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the verifier of PKCS#7 signatures.
 */

#include <string>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../der.h"
#include "../../records.h"
#include "uefi_pkcs7.h"

namespace {

TEST_SUITE_BEGIN("uefi_pkcs7");

// The vectors sign this
static const std::string SIGNED_DATA = pkcs7SignedData();
static const std::string SIGNATURE_WITH_ATTRIBUTES = pkcs7TestSignature(true);
static const std::string SIGNATURE_WITHOUT_ATTRIBUTES = pkcs7TestSignature(false);

static Pkcs7Signature verify(const std::string & signature, const std::string & data = SIGNED_DATA)
{
    return verifyPkcs7Signature(toBytes(signature), toBytes(data));
}

// The signature with the last occurrence of one sequence of bytes replaced by another of the same length
static std::string replaceLast(const std::string & original, const char* from, const char* to)
{
    std::string signature = original;
    const std::string pattern = bytesOfHex(from);
    const size_t at = signature.rfind(pattern);
    REQUIRE(at != std::string::npos);
    return signature.replace(at, pattern.size(), bytesOfHex(to));
}

// An element of DER with a value shorter than 128 bytes
static std::string der(const UINT8 tag, const std::string & value)
{
    return std::string(1, (char)tag) + std::string(1, (char)value.size()) + value;
}

TEST_CASE("A signature with attributes, in a ContentInfo, is valid for the data it signs")
{
    const Pkcs7Signature result = verify(SIGNATURE_WITH_ATTRIBUTES);
    CHECK(result.result == IntegrityResults::Valid);
    CHECK(result.hashAlgorithm == TCG_HASH_ALGORITHM_ID_SHA256);
    CHECK(str(result.signer) == "TestCert");
    CHECK(result.notVerified == NULL);
}

TEST_CASE("A bare SignedData without attributes is valid for the data it signs")
{
    const Pkcs7Signature result = verify(SIGNATURE_WITHOUT_ATTRIBUTES);
    CHECK(result.result == IntegrityResults::Valid);
    CHECK(result.hashAlgorithm == TCG_HASH_ALGORITHM_ID_SHA384);
    CHECK(str(result.signer) == "TestCert");
}

TEST_CASE("A signature of other data is invalid, with attributes and without")
{
    const std::string other = std::string("Payload of an update image signed for a tesT") + SIGNED_DATA.substr(45);
    CHECK(verify(SIGNATURE_WITH_ATTRIBUTES, other).result == IntegrityResults::Invalid);
    CHECK(verify(SIGNATURE_WITHOUT_ATTRIBUTES, other).result == IntegrityResults::Invalid);
}

TEST_CASE("A signature value with one bit changed is invalid")
{
    // Without attributes of its own after it, the value of the signature ends the structure
    std::string signature = SIGNATURE_WITHOUT_ATTRIBUTES;
    signature[signature.size() - 1] ^= 1;
    const Pkcs7Signature result = verify(signature);
    CHECK(result.result == IntegrityResults::Invalid);
    CHECK(result.notVerified == NULL);
}

TEST_CASE("A signature cut short, or with a length DER doesn't allow, can't be read")
{
    // The valid signature starts with a length in 2 bytes, which the last one writes in 5
    const std::string whole = SIGNATURE_WITH_ATTRIBUTES;
    REQUIRE(whole.substr(0, 2) == bytesOfHex("3082"));
    const std::string cuts[] = { whole.substr(0, 1), whole.substr(0, 100), whole.substr(0, whole.size() - 1),
                                 bytesOfHex("3080020101"), bytesOfHex("3085000000") + whole.substr(2) };
    for (size_t i = 0; i < sizeof(cuts) / sizeof(cuts[0]); i++) {
        CAPTURE(i);
        const Pkcs7Signature result = verify(cuts[i]);
        CHECK(result.result == IntegrityResults::NotVerified);
        CHECK(std::string(result.notVerified) == "it can't be read");
    }
}

TEST_CASE("A signer whose certificate isn't in the signature isn't verified")
{
    // The serial number and the issuer of the signer's certificate, the last time they are written, are the ones
    // the signer names it by. The issuer's common name is TestSub
    const std::string signatures[] = { replaceLast(SIGNATURE_WITHOUT_ATTRIBUTES, "02021003", "02021004"),
                                       replaceLast(SIGNATURE_WITHOUT_ATTRIBUTES, "54657374537562",
                                                   "54657374537563") };
    for (size_t i = 0; i < sizeof(signatures) / sizeof(signatures[0]); i++) {
        CAPTURE(i);
        const Pkcs7Signature result = verify(signatures[i]);
        CHECK(result.result == IntegrityResults::NotVerified);
        CHECK(std::string(result.notVerified) == "the signer's certificate isn't in it");
    }
}

TEST_CASE("A signer may name its RSA signature by the hash it signs")
{
    // rsaEncryption becomes sha384WithRSAEncryption where the signer names its scheme, which fits its SHA-384
    const std::string named =
        replaceLast(SIGNATURE_WITHOUT_ATTRIBUTES, "2A864886F70D010101", "2A864886F70D01010C");
    CHECK(verify(named).result == IntegrityResults::Valid);

    // sha256WithRSAEncryption doesn't
    const Pkcs7Signature other =
        verify(replaceLast(SIGNATURE_WITHOUT_ATTRIBUTES, "2A864886F70D010101", "2A864886F70D01010B"));
    CHECK(other.result == IntegrityResults::NotVerified);
    CHECK(std::string(other.notVerified) == "the signature algorithm isn't supported");
}

TEST_CASE("A signer with a hash the parser doesn't know isn't verified")
{
    // SHA-384 becomes SHA-512 where the signer names its hash, the last time the identifier is written
    const Pkcs7Signature result =
        verify(replaceLast(SIGNATURE_WITHOUT_ATTRIBUTES, "608648016503040202", "608648016503040203"));
    CHECK(result.result == IntegrityResults::NotVerified);
    CHECK(result.hashAlgorithm == 0);
    CHECK(std::string(result.notVerified) == "the hash isn't supported");
}

TEST_CASE("Attributes without the hash of the data aren't verified")
{
    // The attribute with the hash becomes one of another type
    const Pkcs7Signature result =
        verify(replaceLast(SIGNATURE_WITH_ATTRIBUTES, "2A864886F70D010904", "2A864886F70D010907"));
    CHECK(result.result == IntegrityResults::NotVerified);
    CHECK(std::string(result.notVerified) == "its attributes hold no hash of the data");
}

TEST_CASE("A signature with several signers or none isn't verified")
{
    // Version, hashes, the type of the content without the content itself, and the signers
    const std::string front = der(DER_TAG_INTEGER, std::string(1, '\x01'))
        + der(DER_TAG_SET, std::string())
        + der(DER_TAG_SEQUENCE, der(DER_TAG_OID, bytesOfHex("2A864886F70D010701")));
    const std::string signer = der(DER_TAG_SEQUENCE, der(DER_TAG_INTEGER, std::string(1, '\x01')));
    const Pkcs7Signature several = verify(der(DER_TAG_SEQUENCE, front + der(DER_TAG_SET, signer + signer)));
    CHECK(several.result == IntegrityResults::NotVerified);
    CHECK(std::string(several.notVerified) == "it has several signers");
    const Pkcs7Signature none = verify(der(DER_TAG_SEQUENCE, front + der(DER_TAG_SET, std::string())));
    CHECK(std::string(none.notVerified) == "it has no signer");
}

TEST_CASE("A signature that holds the signed data itself isn't verified")
{
    const std::string content = der(DER_TAG_SEQUENCE,
                                    der(DER_TAG_OID, bytesOfHex("2A864886F70D010701"))
                                        + der(DER_TAG_CONTEXT_0, der(DER_TAG_OCTET_STRING, "data")));
    const std::string signer = der(DER_TAG_SEQUENCE, der(DER_TAG_INTEGER, std::string(1, '\x01')));
    const std::string signedData = der(DER_TAG_INTEGER, std::string(1, '\x01'))
        + der(DER_TAG_SET, std::string())
        + content
        + der(DER_TAG_SET, signer);
    const Pkcs7Signature result = verify(der(DER_TAG_SEQUENCE, signedData));
    CHECK(result.result == IntegrityResults::NotVerified);
    CHECK(std::string(result.notVerified) == "it holds the signed data itself");
}

TEST_CASE("A signature that holds the data it signs is valid for it, and gives it")
{
    const UByteArray signature = toBytes(pkcs7SignatureHolding(SIGNED_DATA));
    const Pkcs7Signature result = verifyPkcs7SignatureOfContent(signature);
    CHECK(result.result == IntegrityResults::Valid);
    CHECK(str(result.signer) == "TestCert");
    CHECK(pkcs7Content(signature) == toBytes(SIGNED_DATA));
}

TEST_CASE("A signature that holds other data than it signed is invalid")
{
    const std::string other = std::string("Payload of an update image signed for a tesT") + SIGNED_DATA.substr(45);
    const Pkcs7Signature result = verifyPkcs7SignatureOfContent(toBytes(pkcs7SignatureHolding(other)));
    CHECK(result.result == IntegrityResults::Invalid);
}

TEST_CASE("A signature without the data inside isn't verified as one that holds it, and gives no data")
{
    const UByteArray signature = toBytes(SIGNATURE_WITH_ATTRIBUTES);
    const Pkcs7Signature result = verifyPkcs7SignatureOfContent(signature);
    CHECK(result.result == IntegrityResults::NotVerified);
    CHECK(std::string(result.notVerified) == "it doesn't hold the data it signs");
    CHECK(pkcs7Content(signature).isEmpty());
}

TEST_SUITE_END();

}
