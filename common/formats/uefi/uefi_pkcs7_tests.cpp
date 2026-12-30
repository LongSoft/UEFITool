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

#include "../../../tests/unit/certificate_chains.h"
#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/parsed_image.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../certificates.h"
#include "../../der.h"
#include "../../iteminfo.h"
#include "../../parsercontext.h"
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
    TreeModel model;
    ParserContext context(&model);
    context.reset(toBytes(signature));
    return verifyPkcs7Signature(context, toBytes(signature), toBytes(data));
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
    TreeModel model;
    ParserContext context(&model);
    context.reset(signature);
    const Pkcs7Signature result = verifyPkcs7SignatureOfContent(context, signature);
    CHECK(result.result == IntegrityResults::Valid);
    CHECK(str(result.signer) == "TestCert");
    CHECK(pkcs7Content(signature) == toBytes(SIGNED_DATA));
}

TEST_CASE("A signature that holds other data than it signed is invalid")
{
    const std::string other = std::string("Payload of an update image signed for a tesT") + SIGNED_DATA.substr(45);
    const UByteArray signature = toBytes(pkcs7SignatureHolding(other));
    TreeModel model;
    ParserContext context(&model);
    context.reset(signature);
    const Pkcs7Signature result = verifyPkcs7SignatureOfContent(context, signature);
    CHECK(result.result == IntegrityResults::Invalid);
}

TEST_CASE("A signature without the data inside isn't verified as one that holds it, and gives no data")
{
    const UByteArray signature = toBytes(SIGNATURE_WITH_ATTRIBUTES);
    TreeModel model;
    ParserContext context(&model);
    context.reset(signature);
    const Pkcs7Signature result = verifyPkcs7SignatureOfContent(context, signature);
    CHECK(result.result == IntegrityResults::NotVerified);
    CHECK(std::string(result.notVerified) == "it doesn't hold the data it signs");
    CHECK(pkcs7Content(signature).isEmpty());
}

// The certificates of a chain, each with its tag and length
static std::vector<std::string> certificatesOf(const TestChain & chain)
{
    std::vector<std::string> bytes;
    const std::vector<Certificate> certificates = readCertificates(toBytes(chain.certificates));
    for (size_t i = 0; i < certificates.size(); i++)
        bytes.push_back(textOf(certificates[i].bytes));
    return bytes;
}

// A signature of the chains' text that has some certificates, by the owner of the one with an issuer and a number
static std::string signatureBy(const std::string & issuer, const char number, const std::string & certificates,
                               const std::string & value)
{
    const std::string name = derElement(
        DER_TAG_SEQUENCE,
        derElement(DER_TAG_SET,
                   derElement(DER_TAG_SEQUENCE,
                              derElement(DER_TAG_OID, "\x55\x04\x03") + derElement(DER_TAG_UTF8_STRING, issuer))));
    const std::string sha256 =
        derElement(DER_TAG_SEQUENCE, derElement(DER_TAG_OID, bytesOfHex("608648016503040201")));
    const std::string rsa =
        derElement(DER_TAG_SEQUENCE, derElement(DER_TAG_OID, bytesOfHex("2A864886F70D010101")));
    const std::string version = derElement(DER_TAG_INTEGER, std::string(1, '\x01'));
    const std::string signer = version
        + derElement(DER_TAG_SEQUENCE, name + derElement(DER_TAG_INTEGER, std::string(1, number)))
        + sha256
        + rsa
        + derElement(DER_TAG_OCTET_STRING, value);
    const std::string content = derElement(DER_TAG_OID, bytesOfHex("2A864886F70D010701"));
    return derElement(DER_TAG_SEQUENCE,
                      version
                          + derElement(DER_TAG_SET, sha256)
                          + derElement(DER_TAG_SEQUENCE, content)
                          + derElement(DER_TAG_CONTEXT_0, certificates)
                          + derElement(DER_TAG_SET, derElement(DER_TAG_SEQUENCE, signer)));
}

static std::string linesOf(const Pkcs7Signature & result)
{
    ItemInfo info;
    addPkcs7Signer(info, result);
    return str(info.toString());
}

static const std::string ROOT_MISSING = "Root certificate: not in the signature\n";

TEST_CASE("The issuers of the signer are followed through the certificates in the signature")
{
    const TestChain chain = rsaSha384Chain();
    const std::vector<std::string> parts = certificatesOf(chain);
    REQUIRE(parts.size() == 3);
    const std::string toMiddle = "Signer: Test Signer\nIssuer: Test Middle CA\n";
    const std::string toRoot = toMiddle + "Issuer: Test Root CA\nCertificates: valid\n";
    const struct {
        std::string certificates;
        std::string lines;
    } cases[] = {
        { parts[0] + parts[1] + parts[2], toRoot },
        { parts[2] + parts[0] + parts[1], toRoot }, // They have no order
        { parts[0] + parts[1], toRoot + ROOT_MISSING },
        { parts[0], toMiddle + ROOT_MISSING },
        { parts[0] + parts[2], toMiddle + ROOT_MISSING }, // The root without what it signed
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const Pkcs7Signature result =
            verify(signatureBy("Test Middle CA", 1, cases[i].certificates, chain.signature), TEST_SIGNED_TEXT);
        CHECK(result.result == IntegrityResults::Valid);
        CHECK(linesOf(result) == cases[i].lines);
    }
}

TEST_CASE("Certificates behind the ones that are read leave open who issued the last one")
{
    const TestChain chain = rsaSha384Chain();
    const std::vector<std::string> parts = certificatesOf(chain);
    const std::vector<std::string> others = certificatesOf(rsaIdsChain());
    REQUIRE(parts.size() == 3);
    REQUIRE(others.size() == 2);
    std::string six;
    for (size_t i = 0; i < MAX_CERTIFICATES - 2; i++)
        six += others[0];
    const std::string all = parts[0] + parts[1] + parts[2];
    const std::string toMiddle = "Signer: Test Signer\nIssuer: Test Middle CA\n";
    const std::string toRoot = toMiddle + "Issuer: Test Root CA\n";
    const std::string tooMany = "Certificates: not verified, there are too many\n";
    const struct {
        std::string certificates;
        std::string lines;
    } cases[] = {
        { six + all, toRoot + tooMany },                                            // The root is the ninth
        { six + others[0] + all, toMiddle + tooMany },                              // The middle one is
        { six + others[0] + others[0] + all, toMiddle + tooMany },                  // The signer is
        { parts[1] + parts[2] + six + parts[0], toRoot + "Certificates: valid\n" }, // It is, behind its issuers
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const Pkcs7Signature result =
            verify(signatureBy("Test Middle CA", 1, cases[i].certificates, chain.signature), TEST_SIGNED_TEXT);
        CHECK(result.result == IntegrityResults::Valid);
        CHECK(linesOf(result) == cases[i].lines);
    }
}

TEST_CASE("A signer that issued its own certificate has no other issuer")
{
    // The text isn't signed by it, which its certificate doesn't tell
    const TestChain chain = rsaSha384Chain();
    const Pkcs7Signature result =
        verify(signatureBy("Test Root CA", 3, chain.certificates, chain.signature), TEST_SIGNED_TEXT);
    CHECK(result.result == IntegrityResults::Invalid);
    CHECK(linesOf(result) == "Signer: Test Root CA\nIssuer: the signer itself\n");
}

TEST_CASE("A changed certificate of an issuer makes the certificates invalid and not the signature")
{
    // The last byte of a certificate belongs to what its issuer signed it with
    const TestChain chain = rsaSha384Chain();
    std::vector<std::string> parts = certificatesOf(chain);
    REQUIRE(parts.size() == 3);
    parts[1][parts[1].size() - 1] ^= 1;
    const std::string changed = signatureBy("Test Middle CA", 1, parts[0] + parts[1] + parts[2], chain.signature);
    const Pkcs7Signature result = verify(changed, TEST_SIGNED_TEXT);
    CHECK(result.result == IntegrityResults::Valid);
    CHECK(result.chainResult == IntegrityResults::Invalid);
    CHECK(linesOf(result)
          == "Signer: Test Signer\nIssuer: Test Middle CA\nIssuer: Test Root CA\nCertificates: invalid\n");
}

TEST_CASE("Of two issuers with one name, the one that signed the certificate counts")
{
    // Both chains have a root of the same name
    const TestChain chain = rsaSha384Chain();
    const std::vector<std::string> parts = certificatesOf(chain);
    const std::vector<std::string> others = certificatesOf(rsaIdsChain());
    REQUIRE(parts.size() == 3);
    REQUIRE(others.size() == 2);
    const std::string both = parts[0] + parts[1] + others[1] + parts[2];
    const Pkcs7Signature result =
        verify(signatureBy("Test Middle CA", 1, both, chain.signature), TEST_SIGNED_TEXT);
    CHECK(result.chainResult == IntegrityResults::Valid);
    CHECK(result.issuers.size() == 2);
}

TEST_CASE("Certificates that name each other as their issuers end")
{
    // Two of the root, each of which says that the other one issued it. The issuer stands in front of the subject
    const TestChain chain = rsaSha384Chain();
    const std::vector<std::string> parts = certificatesOf(chain);
    REQUIRE(parts.size() == 3);
    const std::string name = "Test Root CA";
    const std::string otherName = "Test Root CB";
    std::string first = parts[2];
    std::string second = parts[2];
    first.replace(first.find(name), name.size(), otherName);
    second.replace(second.rfind(name), name.size(), otherName);
    const Pkcs7Signature result = verify(
        signatureBy("Test Middle CA", 1, parts[0] + parts[1] + first + second, chain.signature), TEST_SIGNED_TEXT);
    CHECK(result.chainResult == IntegrityResults::Invalid);
    CHECK(linesOf(result)
          == "Signer: Test Signer\nIssuer: Test Middle CA\nIssuer: Test Root CA\nIssuer: Test Root CB\n"
             "Issuer: Test Root CA\nCertificates: invalid\n"
              + ROOT_MISSING);
}

TEST_SUITE_END();

}
