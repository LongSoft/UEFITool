/* qualcomm_hash_segment.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The ELF files that Qualcomm's boot loaders are kept in.
 */

#ifndef QUALCOMM_HASH_SEGMENT_H
#define QUALCOMM_HASH_SEGMENT_H

#include <cstddef>

#include "../../basetypes.h"
#include "../../parsercontext.h"
#include "../../ubytearray.h"
#include "../../ustring.h"

// The segment with the hashes of all others, and the signatures over them. See qualcomm_hash_segment.md

#define QUALCOMM_HASH_VERSION_3 3
#define QUALCOMM_HASH_VERSION_5 5
#define QUALCOMM_HASH_VERSION_6 6
#define QUALCOMM_HASH_VERSION_7 7
#define QUALCOMM_HASH_VERSION_8 8

// The programs whose software ID is known
namespace QualcommSoftware {
enum QualcommSoftwareId : UINT32 {
    Xbl = 0x00,
    DeviceProgrammer = 0x03,
    TrustZone = 0x07,
    Uefi = 0x09,
    UefiSecureApplication = 0x0C,
    Abl = 0x1C,
    Shrm = 0x20,
    QupFirmware = 0x24,
    XblConfiguration = 0x25,
    ImageVolume = 0x27,
    Cpucp = 0x31,
    XblSecurityController = 0x36,
    XblRamDump = 0x42,
    UefiDeviceTrees = 0x93,
    TmeConfiguration = 0x94,
    XblAccessControl = 0x95,
};
}

// Make sure we use right packing rules
#pragma pack(push, 1)

// Versions 3 and 5. The names without a signer are those of the vendor
typedef struct QUALCOMM_HASH_HEADER_5_ {
    LE_UINT32 ImageId;
    LE_UINT32 Version;
    LE_UINT32 QualcommSignatureSize;    // An address in version 3
    LE_UINT32 QualcommCertificatesSize; // An address in version 3, and without such a signature
    LE_UINT32 Size;
    LE_UINT32 TableSize;
    LE_UINT32 SignatureAddress;
    LE_UINT32 SignatureSize;
    LE_UINT32 CertificatesAddress;
    LE_UINT32 CertificatesSize;
} QUALCOMM_HASH_HEADER_5;

typedef struct QUALCOMM_HASH_HEADER_6_ {
    QUALCOMM_HASH_HEADER_5 Common;
    LE_UINT32 QualcommMetadataSize;
    LE_UINT32 MetadataSize;
} QUALCOMM_HASH_HEADER_6;

typedef struct QUALCOMM_HASH_HEADER_7_ {
    LE_UINT32 ImageId;
    LE_UINT32 Version;
    LE_UINT32 CommonMetadataSize;
    LE_UINT32 QualcommMetadataSize;
    LE_UINT32 MetadataSize;
    LE_UINT32 TableSize;
    LE_UINT32 QualcommSignatureSize;
    LE_UINT32 QualcommCertificatesSize;
    LE_UINT32 SignatureSize;
    LE_UINT32 CertificatesSize;
} QUALCOMM_HASH_HEADER_7;

typedef struct QUALCOMM_HASH_HEADER_8_ {
    LE_UINT32 ImageId;
    LE_UINT32 Version;
    LE_UINT32 CommonMetadataSize;
    LE_UINT32 QualcommMetadataSize;
    LE_UINT32 MetadataSize;
    LE_UINT32 TableSize;
    LE_UINT32 QualcommSignatureSize;
    LE_UINT32 QualcommCertificatesSize;
    LE_UINT32 OtherSignatureSize; // Of a third signer, which no known image has
    LE_UINT32 OtherCertificatesSize;
    LE_UINT32 SignatureSize;
    LE_UINT32 CertificatesSize;
    LE_UINT32 Unknown[2];
} QUALCOMM_HASH_HEADER_8;

// The start of the metadata, of the vendor's or Qualcomm's in version 6 and of the common ones later
typedef struct QUALCOMM_METADATA_ {
    LE_UINT32 Version[2];
    LE_UINT32 SoftwareId;
} QUALCOMM_METADATA;

typedef struct QUALCOMM_METADATA_6_ {
    QUALCOMM_METADATA Start;
    LE_UINT32 HardwareId;
    LE_UINT32 VendorId;
    LE_UINT32 ProductId;
    LE_UINT32 Unknown[14];
    LE_UINT32 SerialNumbers[8];
    LE_UINT32 Unknown2;
    LE_UINT32 RollbackVersion;
} QUALCOMM_METADATA_6;

// Of the vendor or Qualcomm in versions 7 and 8
typedef struct QUALCOMM_METADATA_7_ {
    LE_UINT32 Version[2];
    LE_UINT32 RollbackVersion;
    LE_UINT32 HardwareId;
    LE_UINT32 Unknown[14];
    LE_UINT32 SerialNumbers[16];
    LE_UINT32 VendorId;
    LE_UINT32 ProductId;
    LE_UINT32 Unknown2[20];
} QUALCOMM_METADATA_7;

// Restore previous packing rules
#pragma pack(pop)

// What the metadata say about the boards that the image is for
struct QualcommTarget {
    bool isKnown;
    UINT32 vendorId;
    UINT32 productId;
    UINT32 rollbackVersion;
    UINT32 serialNumbers; // How many. The numbers themselves belong to single devices and stay out of the info
};

// What belongs to one of the two that can sign. Everything has a size of 0 when that one didn't
struct QualcommSigner {
    ItemRange metadata;
    ItemRange signature;
    ItemRange certificates;
};

// All ranges are those in the segment
struct QualcommHashSegment {
    UINT32 version;
    UINT32 headerSize;
    ItemRange commonMetadata;
    ItemRange table;
    UINT32 hashSize;
    UINT16 algorithm;
    bool hasSoftwareId;
    UINT32 softwareId;
    QualcommTarget target;
    QualcommSigner qualcomm;
    QualcommSigner vendor;
    bool hasThirdSigner;
};

// What came out for the signature of the vendor or Qualcomm
struct QualcommSignatureCheck {
    bool isSigned;      // False also for a signature of zeros
    UINT8 scheme;       // One of CertificateSchemes. That of PKCS#1 stands for the one with IDs
    UINT8 result;       // Of the signature, one of IntegrityResults
    UINT8 chainResult;  // Of the certificates
    bool rootMissing;   // Another certificate issued the last one, and isn't in the file
    const char* reason; // Why the signature isn't verified, or NULL
    UString signer;
    UByteArray rootHash; // Of the last certificate, by the algorithm of the table
};

// The table has a hash for each segment of the file. Returns false for an unknown version, and for parts or a
// table that don't fit into the segment
bool readQualcommHashSegment(const UByteArray & segment, const size_t segmentCount, QualcommHashSegment & hashes);

// That the certificates lead to a root says nothing about a device's trust in it. The device has a hash in fuses
// that the root has to have
QualcommSignatureCheck verifyQualcommSignature(const UByteArray & segment, const QualcommHashSegment & hashes,
                                               const bool isVendors);
// Which program the ID stands for, or an empty text
UString qualcommSoftwareName(const UINT32 id);

#endif // QUALCOMM_HASH_SEGMENT_H
