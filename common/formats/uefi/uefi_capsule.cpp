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
#include "../../databases.h"
#include "../../iteminfo.h"
#include "../../parsercontext.h"
#include "../../rawarea.h"
#include "../../records.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "../../utility.h"
#include "../ami/ami_capsule_header.h"
#include "uefi_fmp_capsule.h"
#include "uefi_section.h"

// Standard FMP capsule GUID
extern const UByteArray EFI_FMP_CAPSULE_GUID // 6DCBD5ED-E82D-4C44-BDA1-7194199AD92A
    ("\xED\xD5\xCB\x6D\x2D\xE8\x44\x4C\xBD\xA1\x71\x94\x19\x9A\xD9\x2A", 16);
// Standard EFI capsule GUID
extern const UByteArray EFI_CAPSULE_GUID // 3B6686BD-0D76-4030-B70E-B5519E2FC5A0
    ("\xBD\x86\x66\x3B\x76\x0D\x30\x40\xB7\x0E\xB5\x51\x9E\x2F\xC5\xA0", 16);
// Intel capsule GUID
extern const UByteArray INTEL_CAPSULE_GUID // 539182B9-ABB5-4391-B69A-E3A943F72FCC
    ("\xB9\x82\x91\x53\xB5\xAB\x91\x43\xB6\x9A\xE3\xA9\x43\xF7\x2F\xCC", 16);
// Lenovo capsule GUID
extern const UByteArray LENOVO_CAPSULE_GUID // E20BAFD3-9914-4F4F-9537-3129E090EB3C
    ("\xD3\xAF\x0B\xE2\x14\x99\x4F\x4F\x95\x37\x31\x29\xE0\x90\xEB\x3C", 16);
// Another Lenovo capsule GUID
extern const UByteArray LENOVO2_CAPSULE_GUID // 25B5FE76-8243-4A5C-A9BD-7EE3246198B5
    ("\x76\xFE\xB5\x25\x43\x82\x5C\x4A\xA9\xBD\x7E\xE3\x24\x61\x98\xB5", 16);
// Toshiba capsule GUID
extern const UByteArray TOSHIBA_CAPSULE_GUID // 3BE07062-1D51-45D2-832B-F093257ED461
    ("\x62\x70\xE0\x3B\x51\x1D\xD2\x45\x83\x2B\xF0\x93\x25\x7E\xD4\x61", 16);

// The GUIDs of capsules with the UEFI header
static bool hasUefiCapsuleGuid(const UByteArray & capsule)
{
    static const UByteArray* const guids[] = { &EFI_CAPSULE_GUID, &EFI_FMP_CAPSULE_GUID, &INTEL_CAPSULE_GUID,
                                               &LENOVO_CAPSULE_GUID, &LENOVO2_CAPSULE_GUID };
    for (size_t i = 0; i < sizeof(guids) / sizeof(guids[0]); i++) {
        if (capsule.startsWith(*guids[i]))
            return true;
    }
    return false;
}

static bool isAptioCapsule(const UByteArray & capsule)
{
    return capsule.startsWith(APTIO_SIGNED_CAPSULE_GUID) || capsule.startsWith(APTIO_UNSIGNED_CAPSULE_GUID);
}

// Capsules of a platform's own firmware carry its ESRT GUID, which no list of GUIDs can hold. A header of the UEFI
// layout that spans the whole file, with no reserved flag bits set, marks one, unless a capsule of another layout
// with a header of its own starts with that GUID
static bool hasUefiLayout(const UByteArray & capsule, const EFI_CAPSULE_HEADER & header)
{
    const bool spansFile = header.HeaderSize >= sizeof(EFI_CAPSULE_HEADER)
        && header.HeaderSize < header.CapsuleImageSize
        && header.CapsuleImageSize == (UINT32)capsule.size();
    if (!spansFile || (header.Flags & EFI_CAPSULE_HEADER_FLAG_RESERVED) != 0)
        return false;
    return !capsule.startsWith(TOSHIBA_CAPSULE_GUID) && !isAptioCapsule(capsule);
}

std::vector<ItemInfo::BitName> uefiCapsuleFlagNames()
{
    const std::vector<ItemInfo::BitName> names = {
        { EFI_CAPSULE_HEADER_FLAG_PERSIST_ACROSS_RESET, "persist across reset" },
        { EFI_CAPSULE_HEADER_FLAG_POPULATE_SYSTEM_TABLE, "populate system table" },
        { EFI_CAPSULE_HEADER_FLAG_INITIATE_RESET, "initiate reset" },
    };
    return names;
}

// The lines of the header that all capsules have
static ItemInfo capsuleInfo(const EFI_GUID & guid, const UINT32 imageSize, const UINT32 flags,
                            const std::vector<ItemInfo::BitName> & flagNames = uefiCapsuleFlagNames())
{
    ItemInfo info;
    info.text("Capsule GUID", guidToUString(guid, false));
    info.size("Image size", imageSize);
    info.bitsByMask("Flags", flags, flagNames, 8);
    return info;
}

// The image behind the header is parsed like any image
static USTATUS parseCapsuleImage(ParserContext & context, const UByteArray & capsule, const UINT32 headerSize,
                                 const UModelIndex & index)
{
    UModelIndex imageIndex;
    return parseImage(context, capsule.mid(headerSize), headerSize, index, imageIndex);
}

// The header of an FMP capsule goes on with the list of its payloads. A valid payload is an item of its own, and
// the headers of any other are parsed as part of the image
static USTATUS parseUefiCapsule(ParserContext & context, const UByteArray & capsule,
                                const EFI_CAPSULE_HEADER & header, const UINT32 localOffset,
                                const UModelIndex & parent, UModelIndex & index)
{
    if (header.HeaderSize < sizeof(EFI_CAPSULE_HEADER)
        || header.HeaderSize > (UINT32)capsule.size()
        || header.HeaderSize > header.CapsuleImageSize) {
        context.msgError(CapsuleMessages::UefiHeaderSizeInvalid,
                         usprintf("UEFI capsule header size of %Xh (%u) bytes is invalid", header.HeaderSize,
                                  header.HeaderSize));
        return U_INVALID_CAPSULE;
    }
    if (header.CapsuleImageSize > (UINT32)capsule.size()) {
        context.msgError(CapsuleMessages::UefiImageSizeInvalid,
                         usprintf("UEFI capsule image size of %Xh (%u) bytes is invalid", header.CapsuleImageSize,
                                  header.CapsuleImageSize));
        return U_INVALID_CAPSULE;
    }

    const UINT32 imageSize = header.CapsuleImageSize - header.HeaderSize;
    ItemInfo info = capsuleInfo(header.CapsuleGuid, imageSize, header.Flags);
    UINT32 headerSize = header.HeaderSize;
    FmpCapsule fmp;
    const bool isFmp = capsule.startsWith(EFI_FMP_CAPSULE_GUID);
    if (isFmp) {
        readFmpCapsule(capsule.mid(headerSize, imageSize), fmp);
        info.add(fmp.capsuleInfo);
        headerSize += fmp.payloadOffset;
    }
    index = context.model->addItem(localOffset, Types::Capsule, Subtypes::UefiCapsule, UString("UEFI capsule"),
                                   UString(), info.lines(), capsule.left(headerSize), capsule.mid(headerSize),
                                   UByteArray(), Fixed, parent);
    if (!isFmp)
        return parseCapsuleImage(context, capsule, headerSize, index);
    if (fmp.result == FmpCapsule::Valid)
        return parseFmpPayload(context, fmp, index);
    if (fmp.result == FmpCapsule::UnsupportedKind) {
        context.msgWarning(
            CapsuleMessages::FmpKindUnsupported,
            UString("FMP capsule of an unsupported kind, its headers are parsed as part of the image"), index);
    }
    else {
        context.msgError(CapsuleMessages::FmpPayloadInvalid,
                         UString("Payload of the FMP capsule doesn't fit in it"), index);
    }
    return parseCapsuleImage(context, capsule, headerSize, index);
}

static USTATUS parseToshibaCapsule(ParserContext & context, const UByteArray & capsule, const UINT32 localOffset,
                                   const UModelIndex & parent, UModelIndex & index)
{
    TOSHIBA_CAPSULE_HEADER header;
    if (!ByteReader(capsule).read(0, header))
        return U_INVALID_CAPSULE;
    if (header.HeaderSize < sizeof(TOSHIBA_CAPSULE_HEADER)
        || header.HeaderSize > (UINT32)capsule.size()
        || header.HeaderSize > header.FullSize) {
        context.msgError(CapsuleMessages::ToshibaHeaderSizeInvalid,
                         usprintf("Toshiba capsule header size of %Xh (%u) bytes is invalid", header.HeaderSize,
                                  header.HeaderSize));
        return U_INVALID_CAPSULE;
    }
    if (header.FullSize > (UINT32)capsule.size()) {
        context.msgError(
            CapsuleMessages::ToshibaFullSizeInvalid,
            usprintf("Toshiba capsule full size of %Xh (%u) bytes is invalid", header.FullSize, header.FullSize));
        return U_INVALID_CAPSULE;
    }

    const ItemInfo info = capsuleInfo(header.CapsuleGuid, header.FullSize - header.HeaderSize, header.Flags);
    index = context.model->addItem(
        localOffset, Types::Capsule, Subtypes::ToshibaCapsule, UString("Toshiba capsule"), UString(), info.lines(),
        capsule.left(header.HeaderSize), capsule.mid(header.HeaderSize), UByteArray(), Fixed, parent);
    return parseCapsuleImage(context, capsule, header.HeaderSize, index);
}

// Only the keys of an RSA2048/SHA256 certificate can be compared with the leaked ones
static bool hasRsa2048Certificate(const ByteReader & header)
{
    WIN_CERTIFICATE_UEFI_GUID certificate;
    if (!header.read(sizeof(APTIO_CAPSULE_HEADER), certificate))
        return false;
    const UByteArray type(reinterpret_cast<const char*>(&certificate.CertType), sizeof(EFI_GUID));
    return type == EFI_CERT_TYPE_RSA2048_SHA256_GUID;
}

// The messages of an Aptio capsule come once it is an item, in the order of its info
static void reportAptioCapsule(ParserContext & context, const UModelIndex & index, const bool signedCapsule,
                               const UString & leakedSigningKey, const UString & leakedRootKey,
                               const AptioSignature & signature)
{
    if (signedCapsule) {
        context.msgInfo(CapsuleMessages::AptioSigned,
                        UString("Aptio capsule signature may become invalid after image modifications"), index);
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
                           UString("Aptio capsule signature isn't verified, ") + UString(signature.reason), index);
}

static USTATUS parseAptioCapsule(ParserContext & context, const UByteArray & capsule, const UINT32 localOffset,
                                 const UModelIndex & parent, UModelIndex & index)
{
    if ((UINT32)capsule.size() <= sizeof(APTIO_CAPSULE_HEADER)) {
        context.msgError(CapsuleMessages::AmiTooSmall,
                         UString("AMI capsule image file is smaller than minimum size of 20h (32) bytes"));
        return U_INVALID_CAPSULE;
    }
    APTIO_CAPSULE_HEADER header;
    if (!ByteReader(capsule).read(0, header))
        return U_INVALID_CAPSULE;
    const UINT32 capsuleSize = header.CapsuleHeader.CapsuleImageSize;
    if (header.RomImageOffset < sizeof(APTIO_CAPSULE_HEADER)
        || header.RomImageOffset > (UINT32)capsule.size()
        || header.RomImageOffset > capsuleSize) {
        context.msgError(CapsuleMessages::AmiImageOffsetInvalid,
                         usprintf("AMI capsule image offset of %Xh (%u) bytes is invalid", header.RomImageOffset,
                                  header.RomImageOffset));
        return U_INVALID_CAPSULE;
    }
    if (capsuleSize > (UINT32)capsule.size()) {
        context.msgError(
            CapsuleMessages::AmiImageSizeInvalid,
            usprintf("AMI capsule image size of %Xh (%u) bytes is invalid", capsuleSize, capsuleSize));
        return U_INVALID_CAPSULE;
    }

    const bool signedCapsule = capsule.startsWith(APTIO_SIGNED_CAPSULE_GUID);
    const UINT32 headerSize = header.RomImageOffset;
    const UByteArray headerData = capsule.left(headerSize);
    const UByteArray body = capsule.mid(headerSize);
    const UINT32 imageSize = capsuleSize - headerSize;
    ItemInfo info = capsuleInfo(header.CapsuleHeader.CapsuleGuid, imageSize, header.CapsuleHeader.Flags,
                                aptioCapsuleFlagNames());
    UString leakedSigningKey;
    UString leakedRootKey;
    const ByteReader headerReader(headerData);
    if (signedCapsule && hasRsa2048Certificate(headerReader))
        findLeakedAptioKeys(headerReader, leakedSigningKey, leakedRootKey);
    if (!leakedSigningKey.isEmpty())
        info.phrases("Signing key is leaked", leakedSigningKey);
    if (!leakedRootKey.isEmpty())
        info.phrases("Root key is leaked", leakedRootKey);

    // The signed image is the end of the body, which can hold more in a file of the whole flash
    const UINT32 imageOffset = (UINT32)body.size() - imageSize;
    AptioSignature signature;
    if (signedCapsule) {
        signature = verifyAptioSignature(headerData, body.mid(imageOffset, imageSize), imageOffset == 0);
        info.add(signature.info);
    }
    const UINT8 subtype = signedCapsule ? Subtypes::AptioSignedCapsule : Subtypes::AptioUnsignedCapsule;
    index = context.model->addItem(localOffset, Types::Capsule, subtype, UString("AMI Aptio capsule"), UString(),
                                   info.lines(), headerData, body, UByteArray(), Fixed, parent);
    const UINT32 capsuleBase = context.model->base(index);
    addAptioSignatureFacts(context, signature, index, capsuleBase, capsuleBase + headerSize + imageOffset);
    reportAptioCapsule(context, index, signedCapsule, leakedSigningKey, leakedRootKey, signature);
    return parseCapsuleImage(context, capsule, headerSize, index);
}

USTATUS parseCapsule(ParserContext & context, const UByteArray & capsule, const UINT32 localOffset,
                     const UModelIndex & parent, UModelIndex & index)
{
    EFI_CAPSULE_HEADER uefiHeader;
    if (!ByteReader(capsule).read(0, uefiHeader))
        return U_ITEM_NOT_FOUND;
    if (hasUefiCapsuleGuid(capsule) || hasUefiLayout(capsule, uefiHeader))
        return parseUefiCapsule(context, capsule, uefiHeader, localOffset, parent, index);
    if (capsule.startsWith(TOSHIBA_CAPSULE_GUID))
        return parseToshibaCapsule(context, capsule, localOffset, parent, index);
    if (isAptioCapsule(capsule))
        return parseAptioCapsule(context, capsule, localOffset, parent, index);
    return U_ITEM_NOT_FOUND;
}
