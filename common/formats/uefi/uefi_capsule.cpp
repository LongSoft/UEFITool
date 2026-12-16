/* uefi_capsule.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of capsules.
 */

#include "uefi_capsule.h"

#include "../../bytereader.h"
#include "../../ffs.h"
#include "../../keydatabase.h"
#include "../../parsercontext.h"
#include "../../records.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "../../utility.h"
#include "../ami/ami_capsule_header.h"
#include "uefi_fmp_capsule.h"

USTATUS parseCapsule(ParserContext & context, const UByteArray & capsule, const UINT32 localOffset,
                     const UModelIndex & parent, UModelIndex & index)
{
    TreeModel* model = context.model;
    // Check buffer size to be more than or equal to size of EFI_CAPSULE_HEADER
    const ByteReader reader(capsule);
    EFI_CAPSULE_HEADER uefiHeader;
    if (!reader.read(0, uefiHeader)) {
        return U_ITEM_NOT_FOUND;
    }

    // Capsules of a platform's own firmware carry its ESRT GUID, which no list of GUIDs can hold. A header of the
    // UEFI layout that spans the whole file, with no reserved flag bits set, marks one, unless a capsule of
    // another layout with a header of its own starts with that GUID
    const bool uefiLayout = uefiHeader.HeaderSize >= sizeof(EFI_CAPSULE_HEADER)
        && uefiHeader.HeaderSize < uefiHeader.CapsuleImageSize
        && uefiHeader.CapsuleImageSize == (UINT32)capsule.size()
        && (uefiHeader.Flags & EFI_CAPSULE_HEADER_FLAG_RESERVED) == 0
        && !capsule.startsWith(TOSHIBA_CAPSULE_GUID)
        && !capsule.startsWith(APTIO_SIGNED_CAPSULE_GUID)
        && !capsule.startsWith(APTIO_UNSIGNED_CAPSULE_GUID);

    UINT32 capsuleHeaderSize = 0;
    // Check buffer for being normal EFI capsule header
    if (capsule.startsWith(EFI_CAPSULE_GUID)
        || capsule.startsWith(EFI_FMP_CAPSULE_GUID)
        || capsule.startsWith(INTEL_CAPSULE_GUID)
        || capsule.startsWith(LENOVO_CAPSULE_GUID)
        || capsule.startsWith(LENOVO2_CAPSULE_GUID)
        || uefiLayout) {
        // Get info
        const EFI_CAPSULE_HEADER & capsuleHeader = uefiHeader;

        // Check sanity of HeaderSize and CapsuleImageSize values
        if (capsuleHeader.HeaderSize < sizeof(EFI_CAPSULE_HEADER)
            || capsuleHeader.HeaderSize > (UINT32)capsule.size()
            || capsuleHeader.HeaderSize > capsuleHeader.CapsuleImageSize) {
            context.msgError(CapsuleMessages::UefiHeaderSizeInvalid,
                             usprintf("UEFI capsule header size of %Xh (%u) bytes is invalid",
                                      capsuleHeader.HeaderSize, capsuleHeader.HeaderSize));
            return U_INVALID_CAPSULE;
        }
        if (capsuleHeader.CapsuleImageSize > (UINT32)capsule.size()) {
            context.msgError(CapsuleMessages::UefiImageSizeInvalid,
                             usprintf("UEFI capsule image size of %Xh (%u) bytes is invalid",
                                      capsuleHeader.CapsuleImageSize, capsuleHeader.CapsuleImageSize));
            return U_INVALID_CAPSULE;
        }

        capsuleHeaderSize = capsuleHeader.HeaderSize;
        UString name("UEFI capsule");
        UString info = UString("Capsule GUID: ")
            + guidToUString(capsuleHeader.CapsuleGuid, false)
            + usprintf("\nImage size: %Xh (%u)\nFlags: %08Xh", capsuleHeader.CapsuleImageSize - capsuleHeaderSize,
                       capsuleHeader.CapsuleImageSize - capsuleHeaderSize, capsuleHeader.Flags);

        // The list of payloads in a capsule for the firmware management protocol belongs to the header
        FmpCapsule fmp;
        const bool isFmp = capsule.startsWith(EFI_FMP_CAPSULE_GUID);
        if (isFmp) {
            const UByteArray content =
                capsule.mid(capsuleHeaderSize, capsuleHeader.CapsuleImageSize - capsuleHeaderSize);
            readFmpCapsule(content, fmp);
            info += fmp.capsuleInfo.below();
            capsuleHeaderSize += fmp.payloadOffset;
        }
        UByteArray header = capsule.left(capsuleHeaderSize);
        UByteArray body = capsule.mid(capsuleHeaderSize);

        // Add tree item
        index = model->addItem(localOffset, Types::Capsule, Subtypes::UefiCapsule, name, UString(), info, header,
                               body, UByteArray(), Fixed, parent);
        if (isFmp) {
            if (fmp.result == FmpCapsule::Valid)
                return parseFmpPayload(context, fmp, index);
            if (fmp.result == FmpCapsule::UnsupportedKind)
                context.msgWarning(
                    CapsuleMessages::FmpKindUnsupported,
                    UString("FMP capsule of an unsupported kind, its headers are parsed as part of the "
                            "image"),
                    index);
            else
                context.msgError(CapsuleMessages::FmpPayloadInvalid,
                                 UString("Payload of the FMP capsule doesn't fit in it"), index);
        }
    }
    // Check buffer for being Toshiba capsule header
    else if (capsule.startsWith(TOSHIBA_CAPSULE_GUID)) {
        // Get info
        TOSHIBA_CAPSULE_HEADER capsuleHeader;
        if (!reader.read(0, capsuleHeader)) {
            return U_INVALID_CAPSULE;
        }

        // Check sanity of HeaderSize and FullSize values
        if (capsuleHeader.HeaderSize < sizeof(TOSHIBA_CAPSULE_HEADER)
            || capsuleHeader.HeaderSize > (UINT32)capsule.size()
            || capsuleHeader.HeaderSize > capsuleHeader.FullSize) {
            context.msgError(CapsuleMessages::ToshibaHeaderSizeInvalid,
                             usprintf("Toshiba capsule header size of %Xh (%u) bytes is invalid",
                                      capsuleHeader.HeaderSize, capsuleHeader.HeaderSize));
            return U_INVALID_CAPSULE;
        }
        if (capsuleHeader.FullSize > (UINT32)capsule.size()) {
            context.msgError(CapsuleMessages::ToshibaFullSizeInvalid,
                             usprintf("Toshiba capsule full size of %Xh (%u) bytes is invalid",
                                      capsuleHeader.FullSize, capsuleHeader.FullSize));
            return U_INVALID_CAPSULE;
        }

        capsuleHeaderSize = capsuleHeader.HeaderSize;
        UByteArray header = capsule.left(capsuleHeaderSize);
        UByteArray body = capsule.mid(capsuleHeaderSize);
        UString name("Toshiba capsule");
        UString info = UString("Capsule GUID: ")
            + guidToUString(capsuleHeader.CapsuleGuid, false)
            + usprintf("\nImage size: %Xh (%u)\nFlags: %08Xh", capsuleHeader.FullSize - capsuleHeaderSize,
                       capsuleHeader.FullSize - capsuleHeaderSize, capsuleHeader.Flags);

        // Add tree item
        index = model->addItem(localOffset, Types::Capsule, Subtypes::ToshibaCapsule, name, UString(), info,
                               header, body, UByteArray(), Fixed, parent);
    }
    // Check buffer for being extended Aptio capsule header
    else if (capsule.startsWith(APTIO_SIGNED_CAPSULE_GUID) || capsule.startsWith(APTIO_UNSIGNED_CAPSULE_GUID)) {
        bool signedCapsule = capsule.startsWith(APTIO_SIGNED_CAPSULE_GUID);

        if ((UINT32)capsule.size() <= sizeof(APTIO_CAPSULE_HEADER)) {
            context.msgError(CapsuleMessages::AmiTooSmall,
                             UString("AMI capsule image file is smaller than minimum size of 20h (32) bytes"));
            return U_INVALID_CAPSULE;
        }

        // Get info
        APTIO_CAPSULE_HEADER capsuleHeader;
        if (!reader.read(0, capsuleHeader)) {
            return U_INVALID_CAPSULE;
        }

        // Check sanity of RomImageOffset and CapsuleImageSize values
        if (capsuleHeader.RomImageOffset < sizeof(APTIO_CAPSULE_HEADER)
            || capsuleHeader.RomImageOffset > (UINT32)capsule.size()
            || capsuleHeader.RomImageOffset > capsuleHeader.CapsuleHeader.CapsuleImageSize) {
            context.msgError(CapsuleMessages::AmiImageOffsetInvalid,
                             usprintf("AMI capsule image offset of %Xh (%u) bytes is invalid",
                                      capsuleHeader.RomImageOffset, capsuleHeader.RomImageOffset));
            return U_INVALID_CAPSULE;
        }
        if (capsuleHeader.CapsuleHeader.CapsuleImageSize > (UINT32)capsule.size()) {
            context.msgError(CapsuleMessages::AmiImageSizeInvalid,
                             usprintf("AMI capsule image size of %Xh (%u) bytes is invalid",
                                      capsuleHeader.CapsuleHeader.CapsuleImageSize,
                                      capsuleHeader.CapsuleHeader.CapsuleImageSize));
            return U_INVALID_CAPSULE;
        }

        capsuleHeaderSize = capsuleHeader.RomImageOffset;
        UByteArray header = capsule.left(capsuleHeaderSize);
        UByteArray body = capsule.mid(capsuleHeaderSize);
        UString name("AMI Aptio capsule");
        UString info = UString("Capsule GUID: ")
            + guidToUString(capsuleHeader.CapsuleHeader.CapsuleGuid, false)
            + usprintf("\nImage size: %Xh (%u)\nFlags: %08Xh",
                       capsuleHeader.CapsuleHeader.CapsuleImageSize - capsuleHeaderSize,
                       capsuleHeader.CapsuleHeader.CapsuleImageSize - capsuleHeaderSize,
                       capsuleHeader.CapsuleHeader.Flags);

        // A UEFI RSA2048/SHA256 certificate follows the header: the key that signs the capsule, then the root key
        // that signs that key, which the firmware trusts. Images that trust the signing key leave the root zero
        UString leakedSigningKey, leakedRootKey;
        const ByteReader headerReader(header);
        WIN_CERTIFICATE_UEFI_GUID certificate;
        EFI_CERT_BLOCK_RSA2048_SHA256 signingKey, rootKey;
        const UINT32 signingKeyOffset = sizeof(APTIO_CAPSULE_HEADER) + sizeof(WIN_CERTIFICATE_UEFI_GUID);
        if (signedCapsule
            && headerReader.read(sizeof(APTIO_CAPSULE_HEADER), certificate)
            && UByteArray(reinterpret_cast<const char*>(&certificate.CertType), sizeof(EFI_GUID))
                == EFI_CERT_TYPE_RSA2048_SHA256_GUID
            && headerReader.read(signingKeyOffset, signingKey)) {
            leakedSigningKey = leakedKeyLookup(rsa2048PublicKeyPem(signingKey.PublicKey));
            if (headerReader.read(signingKeyOffset + sizeof(EFI_CERT_BLOCK_RSA2048_SHA256), rootKey))
                leakedRootKey = leakedKeyLookup(rsa2048PublicKeyPem(rootKey.PublicKey));
        }
        if (!leakedSigningKey.isEmpty())
            info += leakedKeyInfo("Signing key is leaked", leakedSigningKey);
        if (!leakedRootKey.isEmpty())
            info += leakedKeyInfo("Root key is leaked", leakedRootKey);

        // The signed image is the end of the body, which can hold more in a file of the whole flash
        const UINT32 imageSize = capsuleHeader.CapsuleHeader.CapsuleImageSize - capsuleHeaderSize;
        const UINT32 imageOffset = (UINT32)body.size() - imageSize;
        AptioSignature signature;
        if (signedCapsule) {
            signature = verifyAptioSignature(header, body.mid(imageOffset, imageSize), imageOffset == 0);
            info += signature.info.below();
        }

        // Add tree item
        index = model->addItem(localOffset, Types::Capsule,
                               signedCapsule ? Subtypes::AptioSignedCapsule : Subtypes::AptioUnsignedCapsule, name,
                               UString(), info, header, body, UByteArray(), Fixed, parent);
        const UINT32 capsuleBase = model->base(index);
        addAptioSignatureFacts(context, signature, index, capsuleBase,
                               capsuleBase + capsuleHeaderSize + imageOffset);

        // Show message about possible Aptio signature break
        if (signedCapsule) {
            context.msgInfo(CapsuleMessages::AptioSigned,
                            UString("Aptio capsule signature may become invalid after image modifications"),
                            index);
        }
        if (!leakedSigningKey.isEmpty()) {
            context.msgWarning(CapsuleMessages::AptioSigningKeyLeaked,
                               UString("Aptio capsule is signed with a leaked key (")
                                   + leakedSigningKey
                                   + UString("), anyone can sign a modified one"),
                               index);
        }
        if (!leakedRootKey.isEmpty()) {
            context.msgWarning(CapsuleMessages::AptioRootKeyLeaked,
                               UString("Aptio capsule root key is leaked (")
                                   + leakedRootKey
                                   + UString("), anyone can sign capsules for firmware that trusts it"),
                               index);
        }
        if (signature.result == IntegrityResults::Invalid)
            context.msgError(CapsuleMessages::AptioSignatureInvalid, UString("Aptio capsule signature is invalid"),
                             index);
        if (signature.rootResult == IntegrityResults::Invalid)
            context.msgError(CapsuleMessages::AptioRootSignatureInvalid,
                             UString("Aptio capsule root signature of the signing key is invalid"), index);
        // A failure the parser can't explain, such as a form of the header it doesn't know, isn't an error
        if (signature.result == IntegrityResults::NotVerified)
            context.msgWarning(CapsuleMessages::AptioSignatureNotVerified,
                               UString("Aptio capsule signature isn't verified, ") + UString(signature.reason),
                               index);
    }

    // Capsule present
    if (capsuleHeaderSize > 0) {
        UModelIndex imageIndex;

        // Try parsing as some image
        return context.parseImage(capsule.mid(capsuleHeaderSize), capsuleHeaderSize, index, imageIndex);
    }

    return U_ITEM_NOT_FOUND;
}
