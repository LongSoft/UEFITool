/* uefi_fmp_capsule.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The reader of the headers in capsules for UEFI's firmware management protocol.
 */

#include "uefi_fmp_capsule.h"

#include <cstring>
#include <vector>

#include "../../ffs.h"

// 4AAFD29D-68DF-49EE-8AA9-347D375665A7
static const UByteArray CERTIFICATE_PKCS7_GUID("\x9D\xD2\xAF\x4A\xDF\x68\xEE\x49\x8A\xA9\x34\x7D\x37\x56\x65\xA7",
                                               16);

static bool readImageHeader(const ByteReader & reader, const UINT32 offset, UEFI_FMP_IMAGE_HEADER & header,
                            UINT32 & size)
{
    memset(&header, 0, sizeof(header));
    UINT32 version = 0;
    if (!reader.read(offset, version))
        return false;
    size = version == UEFI_FMP_IMAGE_VERSION_3 ? (UINT32)sizeof(header) : UEFI_FMP_IMAGE_VERSION_2_SIZE;
    std::vector<UINT8> bytes;
    if (!reader.readArray(offset, size, bytes))
        return false;
    memcpy(&header, &bytes[0], bytes.size());
    return true;
}

// Only a certificate of the known kind tells a signature from the start of an image, as headers of version 2 don't
// say whether there is one
static UINT32 readAuthentication(const ByteReader & reader, const UINT32 offset, const UINT64 end, ItemInfo & info)
{
    UEFI_FMP_AUTHENTICATION authentication;
    if (!reader.read(offset, authentication) || authentication.CertificateType != WIN_CERT_TYPE_EFI_GUID)
        return 0;
    const UByteArray guid(reinterpret_cast<const char*>(&authentication.CertificateGuid), sizeof(EFI_GUID));
    const UINT32 countSize = sizeof(authentication.MonotonicCount);
    if (guid != CERTIFICATE_PKCS7_GUID
        || authentication.CertificateLength < sizeof(authentication) - countSize
        || (UINT64)offset + countSize + authentication.CertificateLength > end)
        return 0;
    info.number("Monotonic count", authentication.MonotonicCount);
    info.text("Certificate type", UString("PKCS#7"));
    info.notVerified("Signature", "it isn't supported");
    return countSize + authentication.CertificateLength;
}

static UINT32 readVersion(const ByteReader & reader, const UINT32 offset, const UINT64 end, ItemInfo & info)
{
    UEFI_FMP_VERSION_HEADER version;
    if (!reader.read(offset, version)
        || version.Signature != UEFI_FMP_VERSION_SIGNATURE
        || version.HeaderSize < sizeof(version)
        || (UINT64)offset + version.HeaderSize > end)
        return 0;
    info.size("Firmware version", version.FirmwareVersion);
    info.size("Lowest supported version", version.LowestSupportedVersion);
    return version.HeaderSize;
}

static FmpCapsule::Result readPayload(const ByteReader & reader, FmpCapsule & capsule)
{
    UEFI_FMP_IMAGE_HEADER header;
    UINT32 headerSize = 0;
    if (!readImageHeader(reader, capsule.payloadOffset, header, headerSize))
        return FmpCapsule::InvalidPayload;
    if (header.Version != UEFI_FMP_IMAGE_VERSION_2 && header.Version != UEFI_FMP_IMAGE_VERSION_3)
        return FmpCapsule::UnsupportedKind;
    capsule.imageOffset = capsule.payloadOffset + headerSize;
    const UINT64 imageEnd = (UINT64)capsule.imageOffset + header.UpdateImageSize;
    if (!reader.fits(capsule.imageOffset, (UINT64)header.UpdateImageSize + header.UpdateVendorCodeSize))
        return FmpCapsule::InvalidPayload;

    ItemInfo & info = capsule.payloadInfo;
    info.number("Header version", header.Version);
    info.text("Image type ID", guidToUString(header.UpdateImageTypeId, false));
    info.number("Image index", header.UpdateImageIndex);
    if (header.UpdateHardwareInstance != 0)
        info.hex("Hardware instance", header.UpdateHardwareInstance);
    if (header.Version == UEFI_FMP_IMAGE_VERSION_3) {
        const std::vector<const char*> parts = { "authentication", "dependencies" };
        info.bits("Image capsule support", header.ImageCapsuleSupport, parts);
    }
    if (header.UpdateVendorCodeSize != 0)
        info.size("Vendor code size", header.UpdateVendorCodeSize);
    capsule.imageOffset += readAuthentication(reader, capsule.imageOffset, imageEnd, info);
    capsule.imageOffset += readVersion(reader, capsule.imageOffset, imageEnd, info);
    capsule.imageSize = (UINT32)(imageEnd - capsule.imageOffset);
    capsule.vendorCodeSize = header.UpdateVendorCodeSize;
    return FmpCapsule::Valid;
}

void readFmpCapsule(const ByteReader & reader, FmpCapsule & capsule)
{
    UEFI_FMP_CAPSULE_HEADER header;
    UINT64 offset = 0;
    capsule.result = FmpCapsule::InvalidPayload;
    capsule.payloadOffset = 0;
    capsule.imageOffset = 0;
    capsule.imageSize = 0;
    capsule.vendorCodeSize = 0;
    if (!reader.read(0, header))
        return;
    capsule.capsuleInfo.number("Embedded drivers", header.EmbeddedDriverCount);
    capsule.capsuleInfo.number("Payloads", header.PayloadItemCount);
    if (header.Version != UEFI_FMP_CAPSULE_VERSION
        || header.EmbeddedDriverCount != 0
        || header.PayloadItemCount != 1) {
        capsule.result = FmpCapsule::UnsupportedKind;
        return;
    }
    if (!reader.read(sizeof(header), offset)
        || offset < sizeof(header) + sizeof(offset)
        || !reader.fits(offset, 1))
        return;
    capsule.payloadOffset = (UINT32)offset;
    capsule.result = readPayload(reader, capsule);
    if (capsule.result != FmpCapsule::Valid)
        capsule.payloadOffset = 0;
}
