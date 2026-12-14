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
#include "../../ffs.h"
#include "../../iteminfo.h"
#include "../../utility.h"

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

// Behind the certificate's header and the GUID of the hash are the public key and the signature, both of one size.
// Both are zeros in volumes that have room for a signature, but were built without one
static bool readSignatureEntry(const UByteArray & content, ItemInfo & info)
{
    WIN_CERTIFICATE_UEFI_GUID certificate;
    const UINT32 keyOffset = sizeof(certificate) + sizeof(EFI_GUID);
    const ByteReader reader(content);
    if (!reader.read(0, certificate) || (UINT32)content.size() < keyOffset)
        return false;
    info.phrases("Certificate type",
                 certificateName(content.mid((int)sizeof(certificate.Header), sizeof(EFI_GUID))));
    const UINT32 signatureSize = ((UINT32)content.size() - keyOffset) / 2;
    if (isFilledWith(reader, (UINT64)keyOffset + signatureSize, signatureSize, 0))
        info.text("Signature", UString("not set"));
    else if (isFilledWith(reader, keyOffset, signatureSize, 0))
        info.notVerified("Signature", "the key isn't set");
    else
        info.notVerified("Signature", "it isn't supported");
    return true;
}

static bool readGuidEntry(const UByteArray & data, VolumeEntries & entries, ItemInfo & info)
{
    EFI_FIRMWARE_VOLUME_EXT_ENTRY_GUID_TYPE entry;
    if (!ByteReader(data).read(0, entry))
        return false;
    const UByteArray content = data.mid((int)sizeof(entry));
    const UByteArray format(reinterpret_cast<const char*>(&entry.FormatType), sizeof(EFI_GUID));
    if (format == EFI_FIRMWARE_CONTENTS_SIGNED_GUID)
        return readSignatureEntry(content, info);
    if (format == VOLUME_NAME_GUID) {
        entries.name = fieldText(content.constData(), (size_t)content.size());
        info.text("Volume name", entries.name);
        return true;
    }
    info.text("Unknown entry GUID", guidToUString(entry.FormatType, false));
    info.size("  Entry size", (UINT32)data.size());
    return true;
}

static bool readEntry(const UByteArray & data, const UINT16 type, VolumeEntries & entries, ItemInfo & info)
{
    if (type == EFI_FV_EXT_TYPE_GUID_TYPE)
        return readGuidEntry(data, entries, info);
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

VolumeEntries readVolumeEntries(const UByteArray & volume, const UINT32 offset, const UINT32 end, ItemInfo & info)
{
    VolumeEntries entries;
    entries.invalidOffset = 0;
    const ByteReader reader(volume);
    EFI_FIRMWARE_VOLUME_EXT_ENTRY entry;
    UINT32 current = offset;
    while ((UINT64)current + sizeof(entry) <= end && reader.read(current, entry)) {
        if (entry.ExtEntryType == EFI_FV_EXT_TYPE_END)
            break;
        const UINT16 size = entry.ExtEntrySize;
        if (size < sizeof(entry)
            || size > end - current
            || !readEntry(volume.mid((int)current, size), entry.ExtEntryType, entries, info)) {
            entries.invalidOffset = current;
            break;
        }
        current += size;
    }
    return entries;
}
