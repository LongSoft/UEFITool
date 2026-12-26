/* qualcomm_hash_segment.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The ELF files that Qualcomm's boot loaders are kept in.
 */

#include "qualcomm_hash_segment.h"

#include "../../bytereader.h"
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
