/* qualcomm_hash_segment.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Reading the segment with the hashes of all others, and verifying the signatures over them.
 */

#include "qualcomm_hash_segment.h"

#include <string>
#include <vector>

#include "../../bytereader.h"
#include "../../certificates.h"
#include "../../crypto/rsa.h"
#include "../../records.h"
#include "../../utility.h"

namespace {

// Gives each part its place behind the one in front of it, as long as all of them lie in the segment
struct PartReader {
    const ByteReader & reader;
    UINT64 offset;
    bool fits;

    ItemRange take(const UINT32 size)
    {
        ItemRange range = { 0, size };
        fits = fits && reader.fits(offset, size);
        if (fits)
            range.offset = (UINT32)offset;
        offset += size;
        return range;
    }
};

}

// Versions 3 to 6
static bool readOldParts(const ByteReader & reader, QualcommHashSegment & hashes)
{
    QUALCOMM_HASH_HEADER_6 header = { };
    const bool hasMetadata = hashes.version == QUALCOMM_HASH_VERSION_6;
    const bool isRead = hasMetadata ? reader.read(0, header) : reader.read(0, header.Common);
    if (!isRead)
        return false;
    // The two fields were addresses once, and still are in some files of version 5 that only the vendor signed
    if (hashes.version == QUALCOMM_HASH_VERSION_3 || header.Common.QualcommSignatureSize == 0) {
        header.Common.QualcommSignatureSize = 0;
        header.Common.QualcommCertificatesSize = 0;
    }
    hashes.headerSize = hasMetadata ? sizeof(header) : sizeof(header.Common);
    PartReader parts = { reader, hashes.headerSize, true };
    hashes.commonMetadata = parts.take(0);
    hashes.qualcomm.metadata = parts.take(header.QualcommMetadataSize);
    hashes.vendor.metadata = parts.take(header.MetadataSize);
    hashes.table = parts.take(header.Common.TableSize);
    hashes.qualcomm.signature = parts.take(header.Common.QualcommSignatureSize);
    hashes.qualcomm.certificates = parts.take(header.Common.QualcommCertificatesSize);
    hashes.vendor.signature = parts.take(header.Common.SignatureSize);
    hashes.vendor.certificates = parts.take(header.Common.CertificatesSize);
    return parts.fits;
}

static bool readParts7(const ByteReader & reader, QualcommHashSegment & hashes)
{
    QUALCOMM_HASH_HEADER_7 header;
    if (!reader.read(0, header))
        return false;
    hashes.headerSize = sizeof(header);
    PartReader parts = { reader, sizeof(header), true };
    hashes.commonMetadata = parts.take(header.CommonMetadataSize);
    hashes.qualcomm.metadata = parts.take(header.QualcommMetadataSize);
    hashes.vendor.metadata = parts.take(header.MetadataSize);
    hashes.table = parts.take(header.TableSize);
    hashes.qualcomm.signature = parts.take(header.QualcommSignatureSize);
    hashes.qualcomm.certificates = parts.take(header.QualcommCertificatesSize);
    hashes.vendor.signature = parts.take(header.SignatureSize);
    hashes.vendor.certificates = parts.take(header.CertificatesSize);
    return parts.fits;
}

static bool readParts8(const ByteReader & reader, QualcommHashSegment & hashes)
{
    QUALCOMM_HASH_HEADER_8 header;
    if (!reader.read(0, header))
        return false;
    hashes.headerSize = sizeof(header);
    PartReader parts = { reader, sizeof(header), true };
    hashes.commonMetadata = parts.take(header.CommonMetadataSize);
    hashes.qualcomm.metadata = parts.take(header.QualcommMetadataSize);
    hashes.vendor.metadata = parts.take(header.MetadataSize);
    hashes.table = parts.take(header.TableSize);
    hashes.qualcomm.signature = parts.take(header.QualcommSignatureSize);
    hashes.qualcomm.certificates = parts.take(header.QualcommCertificatesSize);
    (void)parts.take(header.OtherSignatureSize);
    (void)parts.take(header.OtherCertificatesSize);
    hashes.hasThirdSigner = header.OtherSignatureSize != 0;
    hashes.vendor.signature = parts.take(header.SignatureSize);
    hashes.vendor.certificates = parts.take(header.CertificatesSize);
    return parts.fits;
}

static bool readParts(const ByteReader & reader, QualcommHashSegment & hashes)
{
    switch (hashes.version) {
        case QUALCOMM_HASH_VERSION_3:
        case QUALCOMM_HASH_VERSION_5:
        case QUALCOMM_HASH_VERSION_6: return readOldParts(reader, hashes);
        case QUALCOMM_HASH_VERSION_7: return readParts7(reader, hashes);
        case QUALCOMM_HASH_VERSION_8: return readParts8(reader, hashes);
        default:                      return false;
    }
}

static UByteArray partOf(const UByteArray & segment, const ItemRange & range)
{
    return segment.mid((int)range.offset, (int)range.size);
}

// An ID in the name of a certificate's owner, such as "01 0000000000000009 SW_ID"
static bool readSubjectId(const Certificate & certificate, const char* start, const char* end, UINT64 & id)
{
    static const size_t DIGITS = 16;
    static const UINT32 BITS_OF_DIGIT = 4;
    const UByteArray bytes = derBytesOf(certificate.bytes, certificate.subject);
    const std::string subject(bytes.constData(), (size_t)bytes.size());
    const std::string front(start);
    const size_t place = subject.find(end);
    if (place == std::string::npos || place < DIGITS + front.size())
        return false;
    const size_t digits = place - DIGITS;
    if (subject.compare(digits - front.size(), front.size(), front) != 0)
        return false;
    id = 0;
    for (size_t i = digits; i < place; i++) {
        static const std::string HEX = "0123456789ABCDEF";
        const size_t digit = HEX.find(subject[i]);
        if (digit == std::string::npos)
            return false;
        id = (id << BITS_OF_DIGIT) | digit;
    }
    return true;
}

static bool readSoftwareIdOf(const Certificate & certificate, UINT64 & id)
{
    return readSubjectId(certificate, "01 ", " SW_ID", id);
}

// Without metadata the ID is in the first certificate, where it has 64 bits
static void readCertifiedId(const UByteArray & segment, QualcommHashSegment & hashes)
{
    const bool isVendors = hashes.vendor.certificates.size != 0;
    const ItemRange & range = isVendors ? hashes.vendor.certificates : hashes.qualcomm.certificates;
    const std::vector<Certificate> certificates = readCertificates(partOf(segment, range));
    UINT64 id = 0;
    hashes.hasSoftwareId = !certificates.empty() && readSoftwareIdOf(certificates[0], id);
    hashes.softwareId = (UINT32)id;
}

static void readSoftwareId(const ByteReader & reader, QualcommHashSegment & hashes)
{
    ItemRange range = hashes.commonMetadata;
    if (hashes.version == QUALCOMM_HASH_VERSION_6)
        range = hashes.vendor.metadata.size != 0 ? hashes.vendor.metadata : hashes.qualcomm.metadata;
    QUALCOMM_METADATA metadata = { };
    hashes.hasSoftwareId = range.size >= sizeof(metadata) && reader.read(range.offset, metadata);
    hashes.softwareId = hashes.hasSoftwareId ? (UINT32)metadata.SoftwareId : 0;
}

template <typename METADATA>
static void readTargetFrom(const ByteReader & reader, const ItemRange & range, QualcommTarget & target)
{
    METADATA metadata;
    if (range.size < sizeof(metadata) || !reader.read(range.offset, metadata))
        return;
    target.isKnown = true;
    target.vendorId = metadata.VendorId;
    target.productId = metadata.ProductId;
    target.rollbackVersion = metadata.RollbackVersion;
    static const size_t MOST_NUMBERS = sizeof(metadata.SerialNumbers) / sizeof(metadata.SerialNumbers[0]);
    for (size_t i = 0; i < MOST_NUMBERS; i++) {
        if (metadata.SerialNumbers[i] != 0)
            target.serialNumbers++;
    }
}

static void readTarget(const ByteReader & reader, QualcommHashSegment & hashes)
{
    const bool isVendors = hashes.vendor.metadata.size != 0;
    const ItemRange & range = isVendors ? hashes.vendor.metadata : hashes.qualcomm.metadata;
    if (hashes.version == QUALCOMM_HASH_VERSION_6)
        readTargetFrom<QUALCOMM_METADATA_6>(reader, range, hashes.target);
    else
        readTargetFrom<QUALCOMM_METADATA_7>(reader, range, hashes.target);
}

bool readQualcommHashSegment(const UByteArray & segment, const size_t segmentCount, QualcommHashSegment & hashes)
{
    const ByteReader reader(segment);
    UINT32 version = 0;
    if (!reader.read(offsetof(QUALCOMM_HASH_HEADER_5, Version), version))
        return false;
    hashes = QualcommHashSegment();
    hashes.version = version;
    if (!readParts(reader, hashes) || segmentCount == 0 || hashes.table.size % segmentCount != 0)
        return false;
    // Neither the version nor another field tells the algorithm
    hashes.hashSize = (UINT32)(hashes.table.size / segmentCount);
    if (hashes.hashSize == SHA256_HASH_SIZE)
        hashes.algorithm = TCG_HASH_ALGORITHM_ID_SHA256;
    else if (hashes.hashSize == SHA384_HASH_SIZE)
        hashes.algorithm = TCG_HASH_ALGORITHM_ID_SHA384;
    else
        return false;
    if (hashes.version < QUALCOMM_HASH_VERSION_6)
        readCertifiedId(segment, hashes);
    else
        readSoftwareId(reader, hashes);
    readTarget(reader, hashes);
    return true;
}

UString qualcommSoftwareName(const UINT32 id)
{
    switch (id) {
        case QualcommSoftware::Xbl:                   return UString("XBL");
        case QualcommSoftware::DeviceProgrammer:      return UString("Device programmer");
        case QualcommSoftware::TrustZone:             return UString("TrustZone");
        case QualcommSoftware::Uefi:                  return UString("UEFI");
        case QualcommSoftware::UefiSecureApplication: return UString("UEFI secure application");
        case QualcommSoftware::Abl:                   return UString("ABL");
        case QualcommSoftware::Shrm:                  return UString("SHRM");
        case QualcommSoftware::QupFirmware:           return UString("QUP firmware");
        case QualcommSoftware::XblConfiguration:      return UString("XBL configuration");
        case QualcommSoftware::ImageVolume:           return UString("Image volume");
        case QualcommSoftware::Cpucp:                 return UString("CPUCP");
        case QualcommSoftware::XblSecurityController: return UString("XBL security controller");
        case QualcommSoftware::XblRamDump:            return UString("XBL RAM dump");
        case QualcommSoftware::UefiDeviceTrees:       return UString("UEFI device trees");
        case QualcommSoftware::TmeConfiguration:      return UString("TME configuration");
        case QualcommSoftware::XblAccessControl:      return UString("XBL access control");
        default:                                      return UString();
    }
}

// The places of the sizes of a signer's signature and certificates in the header
static std::vector<size_t> signatureFields(const UINT32 version, const bool isVendors)
{
    size_t signature = offsetof(QUALCOMM_HASH_HEADER_5, QualcommSignatureSize);
    size_t certificates = offsetof(QUALCOMM_HASH_HEADER_5, QualcommCertificatesSize);
    if (version < QUALCOMM_HASH_VERSION_7 && isVendors) {
        signature = offsetof(QUALCOMM_HASH_HEADER_5, SignatureSize);
        certificates = offsetof(QUALCOMM_HASH_HEADER_5, CertificatesSize);
    }
    else if (version == QUALCOMM_HASH_VERSION_7 && isVendors) {
        signature = offsetof(QUALCOMM_HASH_HEADER_7, SignatureSize);
        certificates = offsetof(QUALCOMM_HASH_HEADER_7, CertificatesSize);
    }
    else if (version == QUALCOMM_HASH_VERSION_8 && isVendors) {
        signature = offsetof(QUALCOMM_HASH_HEADER_8, SignatureSize);
        certificates = offsetof(QUALCOMM_HASH_HEADER_8, CertificatesSize);
    }
    else if (version >= QUALCOMM_HASH_VERSION_7) {
        signature = offsetof(QUALCOMM_HASH_HEADER_7, QualcommSignatureSize); // Version 8 has them there too
        certificates = offsetof(QUALCOMM_HASH_HEADER_7, QualcommCertificatesSize);
    }
    const std::vector<size_t> fields = { signature, certificates };
    return fields;
}

static UByteArray withZeros(const UByteArray & bytes, const size_t offset, const size_t size)
{
    return bytes.left((int)offset) + UByteArray((int)size, '\0') + bytes.mid((int)(offset + size));
}

// All up to the end of the table, as each signer saw it before the other one signed: without the sizes of the
// other one's signature and certificates, and with zeros for the other one's metadata
static UByteArray signedBytesOf(const UByteArray & segment, const QualcommHashSegment & hashes,
                                const bool isVendors)
{
    UByteArray bytes = segment.left((int)(hashes.table.offset + hashes.table.size));
    // In version 5 the vendor signs last, and signs the header as it is
    if (hashes.version < QUALCOMM_HASH_VERSION_6 && isVendors)
        return bytes;
    const std::vector<size_t> fields = signatureFields(hashes.version, !isVendors);
    for (size_t i = 0; i < fields.size(); i++)
        bytes = withZeros(bytes, fields[i], sizeof(UINT32));
    const ItemRange & metadata = isVendors ? hashes.qualcomm.metadata : hashes.vendor.metadata;
    return withZeros(bytes, metadata.offset, metadata.size);
}

// The bytes of the ID from the highest one on, each combined with the same mask, and the hash behind them
static UByteArray hashWithId(const UINT64 id, const UINT8 mask, const UByteArray & hash)
{
    static const UINT32 BITS_OF_BYTE = 8;
    UByteArray bytes;
    for (UINT32 i = sizeof(id); i > 0; i--)
        bytes += (char)((UINT8)(id >> ((i - 1) * BITS_OF_BYTE)) ^ mask);
    return hashOf(TCG_HASH_ALGORITHM_ID_SHA256, bytes + hash);
}

// The oldest way signs a hash of the IDs and the data's hash, made like an HMAC with the IDs as its key
static void verifyWithIds(const Certificate & signer, const UByteArray & signature, const UByteArray & data,
                          QualcommSignatureCheck & check)
{
    static const UINT8 INNER_MASK = 0x36;
    static const UINT8 OUTER_MASK = 0x5C;
    UINT64 software = 0;
    UINT64 hardware = 0;
    if (!readSoftwareIdOf(signer, software) || !readSubjectId(signer, "02 ", " HW_ID", hardware)) {
        check.reason = "the certificate has no IDs";
        return;
    }
    const UByteArray inner = hashWithId(software, INNER_MASK, hashOf(TCG_HASH_ALGORITHM_ID_SHA256, data));
    const UByteArray hash = hashWithId(hardware, OUTER_MASK, inner);
    const rsa_signature_check result = rsa_check_bare_hash(
        reinterpret_cast<const UINT8*>(signer.key.constData()), (UINT32)signer.key.size(), signer.exponent,
        reinterpret_cast<const UINT8*>(signature.constData()), (UINT32)signature.size(),
        reinterpret_cast<const UINT8*>(hash.constData()), (UINT32)hash.size());
    if (result == RSA_SIGNATURE_NOT_SUPPORTED)
        check.reason = "the kind of key isn't known";
    else
        check.result = integrityResultOf(result == RSA_SIGNATURE_VALID);
}

QualcommSignatureCheck verifyQualcommSignature(const UByteArray & segment, const QualcommHashSegment & hashes,
                                               const bool isVendors)
{
    QualcommSignatureCheck check = { };
    check.result = IntegrityResults::NotVerified;
    check.chainResult = IntegrityResults::NotVerified;
    const QualcommSigner & signer = isVendors ? hashes.vendor : hashes.qualcomm;
    const UByteArray signature = partOf(segment, signer.signature);
    check.isSigned = signature != UByteArray(signature.size(), '\0');
    if (!check.isSigned)
        return check;
    const std::vector<Certificate> chain = readCertificates(partOf(segment, signer.certificates));
    if (chain.empty()) {
        check.reason = "there is no certificate";
        return check;
    }
    check.signer = chain[0].name;
    check.chainResult = verifyCertificateChain(chain);
    check.rootMissing = !isSelfIssued(chain.back());
    check.rootHash = hashOf(hashes.algorithm, chain.back().bytes);
    if (chain[0].keyKind == CertificateKeys::EcdsaP384)
        check.scheme = CertificateSchemes::EcdsaSha384;
    else if (chain[0].keyKind == CertificateKeys::Rsa && chain[0].scheme == CertificateSchemes::RsaPssSha256)
        check.scheme = CertificateSchemes::RsaPssSha256;
    else if (chain[0].keyKind == CertificateKeys::Rsa)
        check.scheme = CertificateSchemes::RsaPkcs1Sha256;
    if (hashes.hasThirdSigner) {
        check.reason = "there is a third signature"; // What the others see of it isn't known
        return check;
    }
    const UByteArray data = signedBytesOf(segment, hashes, isVendors);
    if (check.scheme == CertificateSchemes::RsaPkcs1Sha256) {
        verifyWithIds(chain[0], signature, data, check);
        return check;
    }
    check.result = checkSignatureWith(chain[0], check.scheme, signature, data);
    if (check.result == IntegrityResults::NotVerified)
        check.reason = "the kind of key isn't known";
    return check;
}
