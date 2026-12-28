/* qualcomm_hash_segment_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of Qualcomm's ELF files.
 */

#include <algorithm>
#include <cstddef>
#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/qualcomm_images.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../certificates.h"
#include "../../records.h"
#include "../../utility.h"
#include "qualcomm_hash_segment.h"

namespace {

TEST_SUITE_BEGIN("qualcomm_hash_segment");

static const UINT32 versions[] = { QUALCOMM_HASH_VERSION_3, QUALCOMM_HASH_VERSION_5, QUALCOMM_HASH_VERSION_6,
                                   QUALCOMM_HASH_VERSION_7, QUALCOMM_HASH_VERSION_8 };
static const size_t VERSIONS = sizeof(versions) / sizeof(versions[0]);
static const size_t SEGMENTS = 3;
static const size_t FIELD_SIZE = sizeof(UINT32);

static UByteArray bytesOf(const std::string & data)
{
    return UByteArray(data.data(), (int)data.size());
}

// One with everything that its version can have, each part of its own size and letter
static TestHashSegment fullSegment(const UINT32 version)
{
    TestHashSegment segment(version);
    segment.table = std::string(SEGMENTS * SHA384_HASH_SIZE, 't');
    segment.vendorSignature = std::string(0x68, 's');
    segment.vendorCertificates = std::string(0x70, 'c');
    if (version == QUALCOMM_HASH_VERSION_3)
        return segment;
    segment.qualcommSignature = std::string(0x60, 'S');
    segment.qualcommCertificates = std::string(0x78, 'C');
    if (version == QUALCOMM_HASH_VERSION_5)
        return segment;
    segment.qualcommMetadata = std::string(0x20, 'M');
    segment.vendorMetadata = std::string(0x28, 'm');
    if (version == QUALCOMM_HASH_VERSION_6)
        return segment;
    segment.commonMetadata = std::string(0x18, 'o');
    return segment;
}

// The places of the sizes that the header of a version states
static std::vector<size_t> sizeFields(const UINT32 version)
{
    std::vector<size_t> words;
    if (version == QUALCOMM_HASH_VERSION_3)
        words = { 5, 7, 9 };
    else if (version == QUALCOMM_HASH_VERSION_5)
        words = { 2, 3, 5, 7, 9 };
    else if (version == QUALCOMM_HASH_VERSION_6)
        words = { 2, 3, 5, 7, 9, 10, 11 };
    else if (version == QUALCOMM_HASH_VERSION_7)
        words = { 2, 3, 4, 5, 6, 7, 8, 9 };
    else
        words = { 2, 3, 4, 5, 6, 7, 8, 9, 10, 11 };
    for (size_t i = 0; i < words.size(); i++)
        words[i] *= FIELD_SIZE;
    return words;
}

static bool isRead(const std::string & segment, const size_t segmentCount = SEGMENTS)
{
    QualcommHashSegment hashes = { };
    return readQualcommHashSegment(bytesOf(segment), segmentCount, hashes);
}

static std::string partOf(const std::string & segment, const ItemRange & range)
{
    return segment.substr(range.offset, range.size);
}

TEST_CASE("The parts of a hash segment lie behind its header in the order of its version")
{
    for (size_t i = 0; i < VERSIONS; i++) {
        CAPTURE(versions[i]);
        const TestHashSegment test = fullSegment(versions[i]);
        const std::string segment = test.make() + "behind";
        QualcommHashSegment hashes = { };
        REQUIRE(readQualcommHashSegment(bytesOf(segment), SEGMENTS, hashes));
        CHECK(hashes.version == versions[i]);
        CHECK(hashes.hashSize == SHA384_HASH_SIZE);
        CHECK(hashes.algorithm == TCG_HASH_ALGORITHM_ID_SHA384);
        CHECK(partOf(segment, hashes.commonMetadata) == test.commonMetadata);
        CHECK(partOf(segment, hashes.table) == test.table);
        CHECK(partOf(segment, hashes.qualcomm.metadata) == test.qualcommMetadata);
        CHECK(partOf(segment, hashes.qualcomm.signature) == test.qualcommSignature);
        CHECK(partOf(segment, hashes.qualcomm.certificates) == test.qualcommCertificates);
        CHECK(partOf(segment, hashes.vendor.metadata) == test.vendorMetadata);
        CHECK(partOf(segment, hashes.vendor.signature) == test.vendorSignature);
        CHECK(partOf(segment, hashes.vendor.certificates) == test.vendorCertificates);
    }
}

TEST_CASE("The parts of a third signer lie between those of the other two")
{
    TestHashSegment test = fullSegment(QUALCOMM_HASH_VERSION_8);
    test.otherSignature = std::string(0x10, 'x');
    test.otherCertificates = std::string(0x30, 'y');
    const std::string segment = test.make();
    QualcommHashSegment hashes = { };
    REQUIRE(readQualcommHashSegment(bytesOf(segment), SEGMENTS, hashes));
    CHECK(partOf(segment, hashes.qualcomm.certificates) == test.qualcommCertificates);
    CHECK(partOf(segment, hashes.vendor.signature) == test.vendorSignature);
    CHECK(partOf(segment, hashes.vendor.certificates) == test.vendorCertificates);
}

TEST_CASE("Sizes past the hash segment give no table")
{
    for (size_t i = 0; i < VERSIONS; i++) {
        CAPTURE(versions[i]);
        const std::string segment = fullSegment(versions[i]).make();
        REQUIRE(isRead(segment));
        CHECK_FALSE(isRead(segment.substr(0, segment.size() - 1)));
        const std::vector<size_t> fields = sizeFields(versions[i]);
        for (size_t j = 0; j < fields.size(); j++) {
            CAPTURE(fields[j]);
            std::string damaged = segment;
            put(damaged, fields[j], UINT32_MAX, FIELD_SIZE);
            CHECK_FALSE(isRead(damaged));
            // Two sizes whose sum is 0 in 32 bits
            const size_t other = fields[(j + 1) % fields.size()];
            put(damaged, fields[j], 0x80000000, FIELD_SIZE);
            put(damaged, other, 0x80000000, FIELD_SIZE);
            CHECK_FALSE(isRead(damaged));
        }
    }
}

TEST_CASE("Version 3 has no sizes of a second signer, whatever stands in their place")
{
    std::string segment = fullSegment(QUALCOMM_HASH_VERSION_3).make();
    put(segment, offsetof(QUALCOMM_HASH_HEADER_5, QualcommSignatureSize), UINT32_MAX, FIELD_SIZE);
    put(segment, offsetof(QUALCOMM_HASH_HEADER_5, QualcommCertificatesSize), 1, FIELD_SIZE);
    QualcommHashSegment hashes = { };
    REQUIRE(readQualcommHashSegment(bytesOf(segment), SEGMENTS, hashes));
    CHECK(hashes.qualcomm.signature.size == 0);
    CHECK(hashes.qualcomm.certificates.size == 0);
}

TEST_CASE("Version 5 without a signature of Qualcomm's can have an address in the place of a size")
{
    TestHashSegment test = fullSegment(QUALCOMM_HASH_VERSION_5);
    test.qualcommSignature.clear();
    test.qualcommCertificates.clear();
    std::string segment = test.make();
    put(segment, offsetof(QUALCOMM_HASH_HEADER_5, QualcommCertificatesSize), 0x22028, FIELD_SIZE);
    QualcommHashSegment hashes = { };
    REQUIRE(readQualcommHashSegment(bytesOf(segment), SEGMENTS, hashes));
    CHECK(hashes.qualcomm.certificates.size == 0);
    CHECK(partOf(segment, hashes.vendor.signature) == test.vendorSignature);
    CHECK(partOf(segment, hashes.vendor.certificates) == test.vendorCertificates);
}

TEST_CASE("The size of a hash follows from the table and the number of segments")
{
    const struct {
        size_t tableSize;
        size_t segmentCount;
        UINT32 hashSize; // Or 0 for no table
    } cases[] = {
        { 6 * SHA256_HASH_SIZE, 6, SHA256_HASH_SIZE },
        { 6 * SHA256_HASH_SIZE, 4, SHA384_HASH_SIZE },
        { 6 * SHA256_HASH_SIZE, 5, 0 },
        { 6 * SHA256_HASH_SIZE, 3, 0 },
        { 6 * SHA256_HASH_SIZE, 0, 0 },
        { 0, 4, 0 },
        { 0, 0, 0 },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        TestHashSegment test(QUALCOMM_HASH_VERSION_7);
        test.table = std::string(cases[i].tableSize, 't');
        QualcommHashSegment hashes = { };
        const bool isTable = readQualcommHashSegment(bytesOf(test.make()), cases[i].segmentCount, hashes);
        CHECK(isTable == (cases[i].hashSize != 0));
        if (!isTable)
            continue;
        CHECK(hashes.hashSize == cases[i].hashSize);
        const bool isShort = cases[i].hashSize == SHA256_HASH_SIZE;
        const UINT16 algorithm = isShort ? TCG_HASH_ALGORITHM_ID_SHA256 : TCG_HASH_ALGORITHM_ID_SHA384;
        CHECK(hashes.algorithm == algorithm);
    }
}

TEST_CASE("A hash segment of another version isn't read")
{
    static const UINT32 LAST = 0x10;
    for (UINT32 version = 0; version <= LAST; version++) {
        CAPTURE(version);
        std::string segment = fullSegment(QUALCOMM_HASH_VERSION_7).make() + std::string(0x100, '\0');
        const bool isKnown = std::find(versions, versions + VERSIONS, version) != versions + VERSIONS;
        if (isKnown)
            continue;
        put(segment, offsetof(QUALCOMM_HASH_HEADER_7, Version), version, FIELD_SIZE);
        CHECK_FALSE(isRead(segment));
    }
}

template <typename METADATA>
static std::string metadataFor(const UINT32 vendor, const UINT32 product, const UINT32 rollback)
{
    std::string metadata(sizeof(METADATA), '\0');
    put(metadata, offsetof(METADATA, VendorId), vendor, FIELD_SIZE);
    put(metadata, offsetof(METADATA, ProductId), product, FIELD_SIZE);
    put(metadata, offsetof(METADATA, RollbackVersion), rollback, FIELD_SIZE);
    put(metadata, offsetof(METADATA, SerialNumbers), 0x11223344, FIELD_SIZE);
    put(metadata, offsetof(METADATA, SerialNumbers) + 2 * FIELD_SIZE, 0x55667788, FIELD_SIZE);
    return metadata;
}

TEST_CASE("The metadata of a hash segment tell the boards it is for")
{
    for (size_t i = 0; i < VERSIONS; i++) {
        CAPTURE(versions[i]);
        TestHashSegment test = fullSegment(versions[i]);
        const bool hasMetadata = versions[i] >= QUALCOMM_HASH_VERSION_6;
        if (versions[i] == QUALCOMM_HASH_VERSION_6)
            test.vendorMetadata = metadataFor<QUALCOMM_METADATA_6>(0x66, 8, 3);
        else if (hasMetadata)
            test.vendorMetadata = metadataFor<QUALCOMM_METADATA_7>(0x66, 8, 3);
        QualcommHashSegment hashes = { };
        REQUIRE(readQualcommHashSegment(bytesOf(test.make()), SEGMENTS, hashes));
        CHECK(hashes.target.isKnown == hasMetadata);
        if (!hasMetadata)
            continue;
        CHECK(hashes.target.vendorId == 0x66);
        CHECK(hashes.target.productId == 8);
        CHECK(hashes.target.rollbackVersion == 3);
        CHECK(hashes.target.serialNumbers == 2);

        // Without the vendor's, Qualcomm's count. A part of them says nothing
        test.qualcommMetadata = test.vendorMetadata;
        test.vendorMetadata.clear();
        REQUIRE(readQualcommHashSegment(bytesOf(test.make()), SEGMENTS, hashes));
        CHECK(hashes.target.vendorId == 0x66);
        test.qualcommMetadata.resize(test.qualcommMetadata.size() - 1);
        REQUIRE(readQualcommHashSegment(bytesOf(test.make()), SEGMENTS, hashes));
        CHECK_FALSE(hashes.target.isKnown);
    }
}

TEST_CASE("The software ID is in the metadata, from version 6 on")
{
    static const UINT32 ID = 9;
    std::string metadata(0x18, '\0');
    put(metadata, offsetof(QUALCOMM_METADATA, SoftwareId), ID, FIELD_SIZE);
    for (size_t i = 0; i < VERSIONS; i++) {
        CAPTURE(versions[i]);
        TestHashSegment test = fullSegment(versions[i]);
        const bool isCommon = versions[i] >= QUALCOMM_HASH_VERSION_7;
        if (isCommon)
            test.commonMetadata = metadata;
        else if (versions[i] == QUALCOMM_HASH_VERSION_6)
            test.vendorMetadata = metadata;
        QualcommHashSegment hashes = { };
        REQUIRE(readQualcommHashSegment(bytesOf(test.make()), SEGMENTS, hashes));
        CHECK(hashes.hasSoftwareId == (versions[i] >= QUALCOMM_HASH_VERSION_6));
        const UINT32 expected = hashes.hasSoftwareId ? ID : 0;
        CHECK(hashes.softwareId == expected);

        // Too short for it
        if (isCommon)
            test.commonMetadata.resize(offsetof(QUALCOMM_METADATA, SoftwareId));
        else
            test.vendorMetadata.clear();
        hashes = QualcommHashSegment();
        REQUIRE(readQualcommHashSegment(bytesOf(test.make()), SEGMENTS, hashes));
        const bool isQualcomms = versions[i] == QUALCOMM_HASH_VERSION_6;
        CHECK(hashes.hasSoftwareId == isQualcomms); // Then the one in Qualcomm's metadata counts
    }
}

static QualcommSignatureCheck checkOf(const std::string & segment, const bool isVendors)
{
    QualcommHashSegment hashes = { };
    REQUIRE(readQualcommHashSegment(bytesOf(segment), SEGMENTS, hashes));
    return verifyQualcommSignature(bytesOf(segment), hashes, isVendors);
}

TEST_CASE("The signatures of the vendor and of Qualcomm are verified with their certificates")
{
    for (size_t i = 0; i < VERSIONS; i++) {
        CAPTURE(versions[i]);
        const TestSignedImage image(versions[i]);
        const std::string segment = image.hashes.make();
        const QualcommSignatureCheck vendors = checkOf(segment, true);
        CHECK(vendors.isSigned);
        CHECK(vendors.result == IntegrityResults::Valid);
        CHECK(vendors.chainResult == IntegrityResults::Valid);
        const bool isCurve = versions[i] >= QUALCOMM_HASH_VERSION_6;
        const char* const name = isCurve ? "Test Vendor Signer" : "Test Signer";
        CHECK(str(vendors.signer) == name);
        const int hashSize = isCurve ? SHA384_HASH_SIZE : SHA256_HASH_SIZE;
        CHECK(vendors.rootHash.size() == hashSize);
        const QualcommSignatureCheck qualcomms = checkOf(segment, false);
        CHECK(qualcomms.isSigned == !image.hashes.qualcommSignature.empty());
        if (!qualcomms.isSigned)
            continue;
        CHECK(qualcomms.result == IntegrityResults::Valid);
        CHECK(qualcomms.chainResult == IntegrityResults::Valid);
    }
}

TEST_CASE("The hash of the root certificate is that of the last one")
{
    const TestSignedImage image(QUALCOMM_HASH_VERSION_7);
    const std::vector<Certificate> chain = readCertificates(bytesOf(image.hashes.vendorCertificates));
    REQUIRE(chain.size() == 3);
    CHECK(checkOf(image.hashes.make(), true).rootHash == hashOf(TCG_HASH_ALGORITHM_ID_SHA384, chain.back().bytes));
}

TEST_CASE("A chain can end with a certificate that another one issued")
{
    TestSignedImage image(QUALCOMM_HASH_VERSION_7);
    CHECK_FALSE(checkOf(image.hashes.make(), true).rootMissing);
    std::string & certificates = image.hashes.vendorCertificates;
    const std::vector<Certificate> chain = readCertificates(bytesOf(certificates));
    REQUIRE(chain.size() == 3);
    const size_t rootSize = (size_t)chain[2].bytes.size();
    const size_t rootStart = (size_t)(chain[0].bytes.size() + chain[1].bytes.size());
    certificates.replace(rootStart, rootSize, std::string(rootSize, '\xFF'));
    const QualcommSignatureCheck check = checkOf(image.hashes.make(), true);
    CHECK(check.rootMissing);
    CHECK(check.result == IntegrityResults::Valid);
    CHECK(check.chainResult == IntegrityResults::Valid);
    CHECK(check.rootHash == hashOf(TCG_HASH_ALGORITHM_ID_SHA384, chain[1].bytes));
}

TEST_CASE("A signer doesn't cover the metadata of the other one")
{
    for (int isVendors = 0; isVendors <= 1; isVendors++) {
        CAPTURE(isVendors);
        TestSignedImage image(QUALCOMM_HASH_VERSION_8);
        std::string & metadata = isVendors != 0 ? image.hashes.vendorMetadata : image.hashes.qualcommMetadata;
        metadata.back() ^= 1;
        const std::string segment = image.hashes.make();
        CHECK(checkOf(segment, isVendors != 0).result == IntegrityResults::Invalid);
        CHECK(checkOf(segment, isVendors == 0).result == IntegrityResults::Valid);
    }
}

TEST_CASE("Both signers cover the table of hashes")
{
    for (size_t i = 0; i < VERSIONS; i++) {
        CAPTURE(versions[i]);
        TestSignedImage image(versions[i]);
        image.hashes.table[0] ^= 1;
        const std::string segment = image.hashes.make();
        CHECK(checkOf(segment, true).result == IntegrityResults::Invalid);
        const QualcommSignatureCheck qualcomms = checkOf(segment, false);
        if (qualcomms.isSigned)
            CHECK(qualcomms.result == IntegrityResults::Invalid);
    }
}

TEST_CASE("A changed certificate breaks the chain and not the signature")
{
    TestSignedImage image(QUALCOMM_HASH_VERSION_7);
    std::string & certificates = image.hashes.vendorCertificates;
    const size_t name = certificates.find("Test Vendor Signer");
    REQUIRE(name != std::string::npos);
    certificates[name] = 'B';
    const QualcommSignatureCheck check = checkOf(image.hashes.make(), true);
    CHECK(check.result == IntegrityResults::Valid);
    CHECK(check.chainResult == IntegrityResults::Invalid);
    CHECK(str(check.signer) == "Best Vendor Signer");
}

TEST_CASE("A signature of zeros is none")
{
    TestSignedImage image(QUALCOMM_HASH_VERSION_7);
    image.hashes.vendorSignature.assign(image.hashes.vendorSignature.size(), '\0');
    CHECK_FALSE(checkOf(image.hashes.make(), true).isSigned);
}

static std::string reasonOf(const TestSignedImage & image)
{
    const QualcommSignatureCheck check = checkOf(image.hashes.make(), true);
    CHECK(check.isSigned);
    CHECK(check.result == IntegrityResults::NotVerified);
    REQUIRE(check.reason != NULL);
    return check.reason;
}

TEST_CASE("A signature that can't be verified comes with the reason")
{
    TestSignedImage image(QUALCOMM_HASH_VERSION_8);
    TestSignedImage old(QUALCOMM_HASH_VERSION_3);
    SUBCASE("No certificate")
    {
        image.hashes.vendorCertificates.assign(0x20, '\xFF');
        CHECK(reasonOf(image) == "there is no certificate");
    }
    SUBCASE("Another kind of key")
    {
        const std::string curve("\x2B\x81\x04\x00\x22", 5);
        const size_t place = image.hashes.vendorCertificates.find(curve);
        REQUIRE(place != std::string::npos);
        image.hashes.vendorCertificates[place + curve.size() - 1] = '\x23';
        CHECK(reasonOf(image) == "the kind of key isn't known");
    }
    SUBCASE("No IDs in the certificate")
    {
        const size_t place = old.hashes.vendorCertificates.find("HW_ID");
        REQUIRE(place != std::string::npos);
        old.hashes.vendorCertificates[place] = 'X';
        CHECK(reasonOf(old) == "the certificate has no IDs");
    }
    SUBCASE("A third signer")
    {
        image.hashes.otherSignature = std::string(0x68, 's');
        CHECK(reasonOf(image) == "there is a third signature");
    }
}

TEST_CASE("The software ID of older versions is in the first certificate")
{
    for (UINT32 version = QUALCOMM_HASH_VERSION_3; version <= QUALCOMM_HASH_VERSION_5; version += 2) {
        CAPTURE(version);
        TestSignedImage image(version);
        QualcommHashSegment hashes = { };
        REQUIRE(readQualcommHashSegment(bytesOf(image.hashes.make()), SEGMENTS, hashes));
        CHECK(hashes.hasSoftwareId);
        CHECK(hashes.softwareId == QualcommSoftware::Uefi);
        const size_t place = image.hashes.vendorCertificates.find("SW_ID");
        REQUIRE(place != std::string::npos);
        image.hashes.vendorCertificates[place - 2] = 'G'; // No digit
        REQUIRE(readQualcommHashSegment(bytesOf(image.hashes.make()), SEGMENTS, hashes));
        CHECK_FALSE(hashes.hasSoftwareId);
    }
}

TEST_SUITE_END();
}
