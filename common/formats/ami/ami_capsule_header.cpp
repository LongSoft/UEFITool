/* ami_capsule_header.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of the copy of the Aptio capsule header, called for the section that holds it.
 */

#include "ami_capsule_header.h"

#include <cstddef>

#include "../../bytereader.h"
#include "../../ffs.h"
#include "../../iteminfo.h"
#include "../../keydatabase.h"
#include "../../messagenumbers.h"
#include "../../parsercontext.h"
#include "../../types.h"
#include "../../utility.h"
#include "ami_rom_layout.h"

extern const UByteArray AMI_CAPSULE_HEADER_SECTION_GUID // 5A88641B-BBB9-4AA6-80F7-498AE407C31F
    ("\x1B\x64\x88\x5A\xB9\xBB\xA6\x4A\x80\xF7\x49\x8A\xE4\x07\xC3\x1F", 16);

static UString certificateName(const UByteArray & type)
{
    if (type == EFI_CERT_TYPE_RSA2048_SHA256_GUID)
        return UString("RSA2048/SHA256");
    if (type == EFI_CERT_TYPE_PKCS7_GUID)
        return UString("PKCS#7");
    return UString("unknown, GUID ")
        + guidToUString(readUnaligned(reinterpret_cast<const EFI_GUID*>(type.constData())), false);
}

// Copies for firmware built without a signature have zeros as the certificate, or its header with zeros behind
// it. Those of RSA2048/SHA256 keep the GUIDs of the hashes, with zeros as the keys and signatures
static bool signatureSet(const ByteReader & reader, const WIN_CERTIFICATE_UEFI_GUID & certificate,
                         const UByteArray & type)
{
    const UINT32 dataOffset = sizeof(APTIO_CAPSULE_HEADER) + sizeof(certificate);
    if (type == EFI_CERT_TYPE_RSA2048_SHA256_GUID) {
        const UINT32 signatureOffset = dataOffset + offsetof(EFI_CERT_BLOCK_RSA2048_SHA256, Signature);
        return !isFilledWith(reader, signatureOffset, sizeof(EFI_CERT_BLOCK_RSA2048_SHA256::Signature), 0);
    }
    return certificate.Header.Length > sizeof(certificate)
        && !isFilledWith(reader, dataOffset, certificate.Header.Length - sizeof(certificate), 0);
}

// The certificate of an RSA2048/SHA256 signature holds the key that signs the image, and then the root key that
// signs that key, which the firmware trusts. Firmware that trusts the signing key leaves the root zero
static void checkKeys(ParserContext & context, const ByteReader & reader, const UModelIndex & index)
{
    const UINT32 signingKeyOffset = sizeof(APTIO_CAPSULE_HEADER) + sizeof(WIN_CERTIFICATE_UEFI_GUID);
    EFI_CERT_BLOCK_RSA2048_SHA256 signingKey;
    if (!reader.read(signingKeyOffset, signingKey))
        return;
    const UString leakedSigningKey = leakedKeyLookup(rsa2048PublicKeyPem(signingKey.PublicKey));
    if (!leakedSigningKey.isEmpty()) {
        context.model->addInfo(index, leakedKeyInfo("Signing key is leaked", leakedSigningKey));
        context.msgWarning(AmiMessages::CapsuleSigningKeyLeaked,
                           UString("Aptio capsule header copy is signed with a leaked key (")
                               + leakedSigningKey
                               + UString("), anyone can sign a modified image"),
                           index);
    }
    EFI_CERT_BLOCK_RSA2048_SHA256 rootKey;
    if (!reader.read(signingKeyOffset + sizeof(signingKey), rootKey))
        return;
    const UString leakedRootKey = leakedKeyLookup(rsa2048PublicKeyPem(rootKey.PublicKey));
    if (!leakedRootKey.isEmpty()) {
        context.model->addInfo(index, leakedKeyInfo("Root key is leaked", leakedRootKey));
        context.msgWarning(AmiMessages::CapsuleRootKeyLeaked,
                           UString("Aptio capsule header copy holds a leaked root key (")
                               + leakedRootKey
                               + UString("), anyone can sign capsules for firmware that trusts it"),
                           index);
    }
}

USTATUS parseAmiCapsuleHeader(ParserContext & context, const UModelIndex & index)
{
    TreeModel* model = context.model;
    const UByteArray data = model->body(index);
    const ByteReader reader(data);
    APTIO_CAPSULE_HEADER header;
    if (!reader.read(0, header) || !data.startsWith(APTIO_SIGNED_CAPSULE_GUID))
        return U_INVALID_CAPSULE;
    // Copies made without a map have zero as its offset. The certificate lies in front of the map
    UINT32 headerSize = sizeof(header);
    if (header.RomLayoutOffset != 0)
        headerSize = header.RomLayoutOffset;
    if (headerSize < sizeof(header) || headerSize > (UINT32)data.size())
        return U_INVALID_CAPSULE;

    ItemInfo info;
    info.text("Capsule GUID", guidToUString(header.CapsuleHeader.CapsuleGuid, false));
    info.size("Capsule image size", header.CapsuleHeader.CapsuleImageSize);
    info.hex("Flags", header.CapsuleHeader.Flags, 8);
    WIN_CERTIFICATE_UEFI_GUID certificate;
    const bool hasCertificate = reader.read(sizeof(header), certificate) && certificate.Header.Length != 0;
    const UByteArray certificateType =
        data.mid((int)(sizeof(header) + sizeof(certificate.Header)), sizeof(EFI_GUID));
    const bool isSigned = hasCertificate && signatureSet(reader, certificate, certificateType);
    if (hasCertificate)
        info.phrases("Certificate type", certificateName(certificateType));
    else
        info.text("Certificate", UString("not set"));
    if (hasCertificate && !isSigned)
        info.text("Signature", UString("not set"));
    const UModelIndex headerIndex = model->addItem(
        model->headerSize(index), Types::AptioCapsuleHeader, 0, UString("AMI Aptio capsule header"), UString(),
        info.lines(), data.left(headerSize), data.mid(headerSize), UByteArray(), Movable, index);
    if (hasCertificate && certificateType == EFI_CERT_TYPE_RSA2048_SHA256_GUID)
        checkKeys(context, reader, headerIndex);

    // The map of the areas the signature covers has the layout of AMI's older ROM layout table
    if (header.RomLayoutOffset != 0)
        parseAmiOlderRomLayout(context, headerIndex);
    return U_SUCCESS;
}
