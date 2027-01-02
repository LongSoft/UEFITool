/* uefi_volume_entry.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of the entries in the extended header of firmware volumes.
 */

#include "uefi_volume_entry.h"

#include <algorithm>

#include "../../bytereader.h"
#include "../../crypto/rsa.h"
#include "../../crypto/sha2.h"
#include "../../iteminfo.h"
#include "../../records.h"
#include "../../utility.h"
#include "uefi_section.h"
#include "uefi_volume.h"

// A67DF1FA-8DE8-4E98-AF09-4BDF2EFFBC7C
static const UByteArray VOLUME_NAME_GUID("\xFA\xF1\x7D\xA6\xE8\x8D\x98\x4E\xAF\x09\x4B\xDF\x2E\xFF\xBC\x7C", 16);

static UString certificateName(const UByteArray & type)
{
    if (type == EFI_CERT_TYPE_RSA2048_SHA256_GUID)
        return UString("RSA2048/SHA256");
    if (type == EFI_CERT_TYPE_RSA3072_SHA384_GUID)
        return UString("RSA3072/SHA384");
    if (type == EFI_CERT_TYPE_RSA4096_SHA384_GUID)
        return UString("RSA4096/SHA384");
    return UString("unknown, GUID ")
        + guidToUString(readUnaligned(reinterpret_cast<const EFI_GUID*>(type.constData())), false);
}

// The hash of a kind of certificate, or 0 for an unknown kind
static UINT16 certificateHash(const UByteArray & type)
{
    if (type == EFI_CERT_TYPE_RSA2048_SHA256_GUID)
        return TCG_HASH_ALGORITHM_ID_SHA256;
    if (type == EFI_CERT_TYPE_RSA3072_SHA384_GUID || type == EFI_CERT_TYPE_RSA4096_SHA384_GUID)
        return TCG_HASH_ALGORITHM_ID_SHA384;
    return 0;
}

// The part of the volume a signature covers, and why it can't be verified, if it can't
struct SignedPart {
    UByteArray data;
    const char* notVerified;
};

// Whether bytes can be a modulus: one has its highest bit set, and is odd
static bool canBeModulus(const UINT8 highest, const UINT8 lowest)
{
    static const UINT8 HIGHEST_BIT = 0x80;
    return (highest & HIGHEST_BIT) != 0 && (lowest & 1) != 0;
}

// The key is stored with its highest byte first, the signature with its lowest, and the signature holds the hash
// in a PKCS#1 v1.5 encoding. Update capsules keep volumes signed in another way under the same entry, with the key
// the other way round. A signature that doesn't open is invalid only when the key can't be such a one
static UINT8 verifySignature(const UByteArray & key, const UByteArray & storedSignature, const UINT16 algorithm,
                             const UByteArray & signedData)
{
    const std::string signature(storedSignature.constData(), (size_t)storedSignature.size());
    const std::string value(signature.rbegin(), signature.rend());
    UINT8 signedHash[SHA384_HASH_SIZE];
    UINT32 hashSize = SHA384_HASH_SIZE;
    if (algorithm == TCG_HASH_ALGORITHM_ID_SHA256)
        hashSize = SHA256_HASH_SIZE;
    const rsa_signature_check opened = rsa_signed_hash(
        reinterpret_cast<const UINT8*>(key.constData()), (UINT32)key.size(), VOLUME_SIGNATURE_EXPONENT,
        reinterpret_cast<const UINT8*>(value.data()), (UINT32)value.size(), algorithm, signedHash, hashSize);
    if (opened != RSA_SIGNATURE_VALID) {
        const UINT8 first = (UINT8)key.at(0);
        const UINT8 last = (UINT8)key.at(key.size() - 1);
        const bool isUsualKey = canBeModulus(first, last) && !canBeModulus(last, first);
        if (opened == RSA_SIGNATURE_INVALID && isUsualKey)
            return IntegrityResults::Invalid;
        return IntegrityResults::NotVerified;
    }
    if (hashOf(algorithm, signedData) == UByteArray(reinterpret_cast<const char*>(signedHash), (int)hashSize))
        return IntegrityResults::Valid;
    return IntegrityResults::Invalid;
}

// Behind the certificate's header and the GUID of the hash are the public key and the signature, both of one size.
// Both are zeros in volumes that have room for a signature, but were built without one
static bool readSignatureEntry(const UByteArray & content, const SignedPart & part, VolumeEntries & entries,
                               ItemInfo & info)
{
    WIN_CERTIFICATE_UEFI_GUID certificate;
    const UINT32 keyOffset = sizeof(certificate) + sizeof(EFI_GUID);
    const ByteReader reader(content);
    if (!reader.read(0, certificate) || (UINT32)content.size() < keyOffset)
        return false;
    const UByteArray type = content.mid((int)sizeof(certificate.Header), sizeof(EFI_GUID));
    info.phrases("Certificate type", certificateName(type));
    const UINT32 signatureSize = ((UINT32)content.size() - keyOffset) / 2;
    if (isFilledWith(reader, (UINT64)keyOffset + signatureSize, signatureSize, 0)) {
        info.text("Signature", UString("not set"));
        return true;
    }

    entries.signature = IntegrityResults::NotVerified;
    entries.hashAlgorithm = certificateHash(type);
    if (isFilledWith(reader, keyOffset, signatureSize, 0)) {
        info.notVerified("Signature", "the key isn't set");
        return true;
    }
    if (entries.hashAlgorithm == 0) {
        info.notVerified("Signature", "it isn't supported");
        return true;
    }
    if (part.notVerified) {
        info.notVerified("Signature", part.notVerified);
        return true;
    }
    entries.signatureChecked = true;
    entries.signature = verifySignature(content.mid((int)keyOffset, (int)signatureSize),
                                        content.mid((int)(keyOffset + signatureSize), (int)signatureSize),
                                        entries.hashAlgorithm, part.data);
    if (entries.signature == IntegrityResults::NotVerified)
        info.notVerified("Signature", "how it is signed isn't known");
    else
        info.result("Signature", entries.signature == IntegrityResults::Valid);
    return true;
}

static bool readGuidEntry(const UByteArray & data, const SignedPart & part, VolumeEntries & entries,
                          ItemInfo & info)
{
    EFI_FIRMWARE_VOLUME_EXT_ENTRY_GUID_TYPE entry;
    if (!ByteReader(data).read(0, entry))
        return false;
    const UByteArray content = data.mid((int)sizeof(entry));
    const UByteArray format(reinterpret_cast<const char*>(&entry.FormatType), sizeof(EFI_GUID));
    if (format == EFI_FIRMWARE_CONTENTS_SIGNED_GUID)
        return readSignatureEntry(content, part, entries, info);
    if (format == VOLUME_NAME_GUID) {
        entries.name = fieldText(content.constData(), (size_t)content.size());
        info.text("Volume name", entries.name);
        return true;
    }
    info.text("Unknown entry GUID", guidToUString(entry.FormatType, false));
    info.size("  Entry size", (UINT32)data.size());
    return true;
}

static bool readEntry(const UByteArray & data, const UINT16 type, const SignedPart & part, VolumeEntries & entries,
                      ItemInfo & info)
{
    if (type == EFI_FV_EXT_TYPE_GUID_TYPE)
        return readGuidEntry(data, part, entries, info);
    if (type == EFI_FV_EXT_TYPE_USED_SIZE_TYPE) {
        EFI_FIRMWARE_VOLUME_EXT_ENTRY_USED_SIZE_TYPE entry;
        if (!ByteReader(data).read(0, entry))
            return false;
        info.size("Used size", entry.UsedSize);
        return true;
    }
    info.hex("Unknown entry type", type);
    info.size("  Entry size", (UINT32)data.size());
    return true;
}

// A signature covers the volume up to the length in its header, which the data must hold
static SignedPart signedPart(const UByteArray & volume, const UINT32 end, const bool verify)
{
    SignedPart part;
    part.notVerified = NULL;
    EFI_FIRMWARE_VOLUME_HEADER volumeHeader;
    const bool whole = ByteReader(volume).read(0, volumeHeader)
        && volumeHeader.FvLength == (UINT64)volume.size()
        && end <= (UINT32)volume.size();
    if (!whole)
        part.notVerified = "the volume is cut short";
    else if (!verify)
        part.notVerified = "the image has too many signed volumes";
    else
        part.data = volume.mid((int)end);
    return part;
}

VolumeEntries readVolumeEntries(const UByteArray & volume, const UINT32 offset, const UINT32 end,
                                const bool verify, ItemInfo & info)
{
    VolumeEntries entries;
    entries.invalidOffset = 0;
    entries.signature = 0;
    entries.hashAlgorithm = 0;
    entries.signatureChecked = false;
    const SignedPart part = signedPart(volume, end, verify);
    const ByteReader reader(volume);
    EFI_FIRMWARE_VOLUME_EXT_ENTRY entry;
    UINT32 current = offset;
    while ((UINT64)current + sizeof(entry) <= end && reader.read(current, entry)) {
        if (entry.ExtEntryType == EFI_FV_EXT_TYPE_END)
            break;
        const UINT16 size = entry.ExtEntrySize;
        if (size < sizeof(entry)
            || size > end - current
            || !readEntry(volume.mid((int)current, size), entry.ExtEntryType, part, entries, info)) {
            entries.invalidOffset = current;
            break;
        }
        current += size;
    }
    return entries;
}
