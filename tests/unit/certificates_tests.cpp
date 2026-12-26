/* certificates_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the reader of certificates.
 */

#include <string>
#include <vector>

#include "../../common/certificates.h"
#include "../../common/der.h"
#include "../../common/records.h"
#include "certificate_chains.h"
#include "image_helpers.h"
#include "unit_tests.h"

namespace {

TEST_SUITE_BEGIN("certificates");

static std::vector<Certificate> certificatesOf(const std::string & data)
{
    return readCertificates(toBytes(data));
}

static UINT8 checkText(const TestChain & chain, const UINT8 scheme, const char* text = TEST_SIGNED_TEXT)
{
    const std::vector<Certificate> certificates = certificatesOf(chain.certificates);
    REQUIRE(!certificates.empty());
    return checkSignatureWith(certificates[0], scheme, toBytes(chain.signature), toBytes(text));
}

TEST_CASE("A chain of certificates verifies up to its root")
{
    TestChain chain;
    size_t count = 3;
    UINT8 keyKind = CertificateKeys::Rsa;
    UINT8 scheme = CertificateSchemes::RsaPssSha256;
    const char* name = "Test Signer";
    SUBCASE("RSA keys and RSASSA-PSS")
    {
        chain = rsaPssChain();
    }
    SUBCASE("RSA keys and PKCS#1")
    {
        chain = rsaIdsChain();
        count = 2;
        scheme = CertificateSchemes::RsaPkcs1Sha256;
    }
    SUBCASE("Keys on a curve")
    {
        chain = ecdsaVendorChain();
        keyKind = CertificateKeys::EcdsaP384;
        scheme = CertificateSchemes::EcdsaSha384;
        name = "Test Vendor Signer";
    }
    const std::vector<Certificate> certificates = certificatesOf(chain.certificates);
    REQUIRE(certificates.size() == count);
    for (size_t i = 0; i < count; i++) {
        CHECK(certificates[i].keyKind == keyKind);
        CHECK(certificates[i].scheme == scheme);
    }
    CHECK(str(certificates[0].name) == name);
    CHECK(verifyCertificateChain(certificates) == IntegrityResults::Valid);
    CHECK(checkText(chain, scheme) == IntegrityResults::Valid);
    CHECK(checkText(chain, scheme, "signed Data") == IntegrityResults::Invalid);
}

TEST_CASE("A chain with a changed certificate or without one of them doesn't verify")
{
    static TestChain (*const kinds[])() = { rsaPssChain, rsaIdsChain, ecdsaVendorChain };
    for (size_t kind = 0; kind < sizeof(kinds) / sizeof(kinds[0]); kind++) {
        const std::string chain = kinds[kind]().certificates;
        CAPTURE(kind);
        std::vector<Certificate> certificates = certificatesOf(chain);
        REQUIRE(!certificates.empty());
        std::string changed = chain;
        const size_t name = changed.find("Test ");
        REQUIRE(name < (size_t)certificates[0].bytes.size());
        changed[name] = 'B';
        CHECK(verifyCertificateChain(certificatesOf(changed)) == IntegrityResults::Invalid);
        if (certificates.size() > 2) {
            certificates.erase(certificates.begin() + 1);
            CHECK(verifyCertificateChain(certificates) == IntegrityResults::Invalid);
        }
    }
    CHECK(verifyCertificateChain(std::vector<Certificate>()) == IntegrityResults::Invalid);
}

TEST_CASE("Padding behind the last certificate isn't read, and neither is one that is cut")
{
    const TestChain chain = ecdsaChipChain();
    CHECK(certificatesOf(chain.certificates + std::string(0x100, '\xFF')).size() == 2);
    CHECK(certificatesOf(chain.certificates + std::string(0x100, '\0')).size() == 2);
    CHECK(certificatesOf(std::string(0x100, '\xFF')).empty());
    const std::vector<Certificate> certificates = certificatesOf(chain.certificates);
    REQUIRE(!certificates.empty());
    const size_t first = certificates[0].bytes.size();
    for (size_t size = 0; size < chain.certificates.size(); size++) {
        CAPTURE(size);
        const size_t whole = size < first ? 0 : 1;
        CHECK(certificatesOf(chain.certificates.substr(0, size)).size() == whole);
    }
}

TEST_CASE("The common name of a certificate can be text of one byte or two for each character")
{
    const struct {
        UINT8 tag;
        std::string value;
        const char* name;
    } cases[] = {
        { DER_TAG_UTF8_STRING, "Key", "Key" },
        { DER_TAG_BMP_STRING, std::string("\0K\0e\0y", 6), "Key" }, // The high byte comes first
        { DER_TAG_BMP_STRING, std::string("\0K\0e\0", 5), "Ke" },   // Half a character at the end
        { DER_TAG_BMP_STRING, std::string(), "" },
        { DER_TAG_INTEGER, "Key", "" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const std::string attribute =
            derElement(DER_TAG_OID, "\x55\x04\x03") + derElement(cases[i].tag, cases[i].value);
        const std::string name =
            derElement(DER_TAG_SEQUENCE, derElement(DER_TAG_SET, derElement(DER_TAG_SEQUENCE, attribute)));
        const UByteArray der = toBytes(name);
        DerElement subject;
        REQUIRE(readDerElement(der, 0, (UINT32)der.size(), subject));
        CHECK(str(certificateNameOf(der, subject)) == cases[i].name);
    }
}

TEST_CASE("A certificate without a common name goes by its unit, and else by its organization")
{
    const auto attribute = [](const char type, const std::string & value) {
        const std::string identifier = derElement(DER_TAG_OID, std::string("\x55\x04", 2) + type);
        const std::string text = derElement(DER_TAG_PRINTABLE, value);
        return derElement(DER_TAG_SET, derElement(DER_TAG_SEQUENCE, identifier + text));
    };
    const std::string country = attribute('\x06', "XX");
    const std::string organization = attribute('\x0A', "Vendor");
    const std::string unit = attribute('\x0B', "Tools");
    const std::string commonName = attribute('\x03', "Key");
    const std::string emptyName = attribute('\x03', "");
    const struct {
        std::string subject;
        const char* name;
    } cases[] = {
        { country + organization + unit + commonName, "Key" },
        { country + organization + unit, "Tools" },
        { country + organization, "Vendor" },
        { country + organization + emptyName, "Vendor" },
        { country, "" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const UByteArray der = toBytes(derElement(DER_TAG_SEQUENCE, cases[i].subject));
        DerElement subject;
        REQUIRE(readDerElement(der, 0, (UINT32)der.size(), subject));
        CHECK(str(certificateNameOf(der, subject)) == cases[i].name);
    }
}

TEST_CASE("A crafted chain has no more certificates than a real one can have")
{
    std::string chain;
    for (int i = 0; i < 20; i++)
        chain += ecdsaChipChain().certificates;
    CHECK(certificatesOf(chain).size() == MAX_CERTIFICATES);
}

TEST_CASE("A signature on a curve is two numbers of any length up to the key's")
{
    const TestChain chain = ecdsaVendorChain();
    const UINT8 scheme = CertificateSchemes::EcdsaSha384;
    TestChain other = chain;
    SUBCASE("With padding behind it")
    {
        other.signature += std::string(4, '\0');
        CHECK(checkText(other, scheme) == IntegrityResults::Valid);
    }
    SUBCASE("With numbers that don't fit")
    {
        const std::string number = derElement(DER_TAG_INTEGER, std::string(49, '\x11'));
        other.signature = derElement(DER_TAG_SEQUENCE, number + number);
        CHECK(checkText(other, scheme) == IntegrityResults::Invalid);
    }
    SUBCASE("With short numbers")
    {
        const std::string number = derElement(DER_TAG_INTEGER, std::string(1, '\x01'));
        other.signature = derElement(DER_TAG_SEQUENCE, number + number);
        CHECK(checkText(other, scheme) == IntegrityResults::Invalid);
    }
    SUBCASE("Cut at any byte")
    {
        for (size_t size = 0; size < chain.signature.size(); size++) {
            other.signature = chain.signature.substr(0, size);
            CAPTURE(size);
            CHECK(checkText(other, scheme) == IntegrityResults::Invalid);
        }
    }
}

TEST_CASE("A signature that needs another kind of key is wrong, and an unknown one isn't verified")
{
    CHECK(checkText(ecdsaVendorChain(), CertificateSchemes::RsaPssSha256) == IntegrityResults::Invalid);
    CHECK(checkText(rsaPssChain(), CertificateSchemes::EcdsaSha384) == IntegrityResults::Invalid);
    CHECK(checkText(rsaPssChain(), CertificateSchemes::RsaPkcs1Sha256) == IntegrityResults::Invalid);
    CHECK(checkText(rsaPssChain(), CertificateSchemes::Unknown) == IntegrityResults::NotVerified);
    // The algorithm of the first certificate's signature, RSASSA-PSS, becomes one that nobody knows
    std::string chain = rsaPssChain().certificates;
    const std::string pss = bytesOfHex("2A864886F70D01010A");
    for (size_t at = chain.find(pss); at != std::string::npos; at = chain.find(pss, at + 1))
        chain[at + pss.size() - 1] = '\x7F';
    const std::vector<Certificate> certificates = certificatesOf(chain);
    REQUIRE(certificates.size() == 3);
    CHECK(certificates[0].scheme == CertificateSchemes::Unknown);
    CHECK(verifyCertificateChain(certificates) == IntegrityResults::NotVerified);
}

TEST_SUITE_END();

}
