/* uefi_fmp_capsule.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Capsules with updates for UEFI's firmware management protocol.
 */

#ifndef UEFI_FMP_CAPSULE_H
#define UEFI_FMP_CAPSULE_H

#include "../../basetypes.h"
#include "../../iteminfo.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

struct ParserContext;

// Make sure we use right packing rules
#pragma pack(push, 1)

// Starts the body of the capsule. The offsets of the drivers and payloads, 8 bytes each, follow it
typedef struct UEFI_FMP_CAPSULE_HEADER_ {
    LE_UINT32 Version;
    LE_UINT16 EmbeddedDriverCount;
    LE_UINT16 PayloadItemCount;
} UEFI_FMP_CAPSULE_HEADER;
#define UEFI_FMP_CAPSULE_VERSION 1

// Starts a payload
typedef struct UEFI_FMP_IMAGE_HEADER_ {
    LE_UINT32 Version;
    EFI_GUID UpdateImageTypeId;
    UINT8 UpdateImageIndex;
    UINT8 Reserved[3];
    LE_UINT32 UpdateImageSize;      // Of all up to the vendor code
    LE_UINT32 UpdateVendorCodeSize; // Behind the image
    LE_UINT64 UpdateHardwareInstance;
    LE_UINT64 ImageCapsuleSupport; // Only in version 3
} UEFI_FMP_IMAGE_HEADER;
#define UEFI_FMP_IMAGE_VERSION_2      2
#define UEFI_FMP_IMAGE_VERSION_3      3
#define UEFI_FMP_IMAGE_VERSION_2_SIZE 40

// The signature of the payload can follow, and then the header with the version of the firmware
typedef struct UEFI_FMP_AUTHENTICATION_ {
    LE_UINT64 MonotonicCount;
    LE_UINT32 CertificateLength; // From this field on
    LE_UINT16 Revision;
    LE_UINT16 CertificateType;
    EFI_GUID CertificateGuid;
} UEFI_FMP_AUTHENTICATION;

#define UEFI_FMP_VERSION_SIGNATURE 0x3153534D // MSS1
typedef struct UEFI_FMP_VERSION_HEADER_ {
    LE_UINT32 Signature;
    LE_UINT32 HeaderSize;
    LE_UINT32 FirmwareVersion;
    LE_UINT32 LowestSupportedVersion;
} UEFI_FMP_VERSION_HEADER;

// Restore previous packing rules
#pragma pack(pop)

// What the body of a capsule holds, with offsets from its start
struct FmpCapsule {
    enum Result { Valid, UnsupportedKind, InvalidPayload };
    Result result;
    UINT32 payloadOffset; // All in front of it belongs to the header of the capsule. 0 without a valid payload
    UINT32 imageOffset;
    UINT32 imageSize;
    UINT32 vendorCodeSize;
    UINT8 signature;      // One of IntegrityResults, 0 without a signature
    UINT16 hashAlgorithm; // The TCG ID of the signature's hash, 0 for one the parser doesn't know
    UINT32 countOffset;   // Of the monotonic count, which the signature covers behind the image
    UINT32 signedOffset;  // Of the part of the image the signature covers, up to its end
    ItemInfo capsuleInfo;
    ItemInfo payloadInfo;
};

void readFmpCapsule(ParserContext & context, const UByteArray & content, FmpCapsule & capsule);
// Adds the payload of a valid capsule, with the image in it, and records what its signature covers
USTATUS parseFmpPayload(ParserContext & context, const FmpCapsule & fmp, const UModelIndex & capsule);

#endif // UEFI_FMP_CAPSULE_H
