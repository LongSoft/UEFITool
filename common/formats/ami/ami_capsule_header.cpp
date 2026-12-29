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

#include <algorithm>
#include <cstddef>

#include "../../bytereader.h"
#include "../../crypto/rsa.h"
#include "../../databases.h"
#include "../../iteminfo.h"
#include "../../messages.h"
#include "../../parsercontext.h"
#include "../../records.h"
#include "../../types.h"
#include "../../utility.h"
#include "../uefi/uefi_pkcs7.h"
#include "../uefi/uefi_section.h"
#include "ami_hashed_rom_layout.h"
#include "ami_rom_layout.h"

// AMI Aptio signed extended capsule GUID
extern const UByteArray APTIO_SIGNED_CAPSULE_GUID // 4A3CA68B-7723-48FB-803D-578CC1FEC44D
    ("\x8B\xA6\x3C\x4A\x23\x77\xFB\x48\x80\x3D\x57\x8C\xC1\xFE\xC4\x4D", 16);
// AMI Aptio unsigned extended capsule GUID
extern const UByteArray APTIO_UNSIGNED_CAPSULE_GUID // 14EEBB90-890A-43DB-AED1-5D3C4588A418
    ("\x90\xBB\xEE\x14\x0A\x89\xDB\x43\xAE\xD1\x5D\x3C\x45\x88\xA4\x18", 16);
extern const UByteArray MSI_FW_CAPSULE_HEADER_FILE_GUID // 414D94AD-998D-47D2-BFCD-4E882241DE32
    ("\xAD\x94\x4D\x41\x8D\x99\xD2\x47\xBF\xCD\x4E\x88\x22\x41\xDE\x32", 16);

extern const UByteArray AMI_CAPSULE_HEADER_SECTION_GUID // 5A88641B-BBB9-4AA6-80F7-498AE407C31F
    ("\x1B\x64\x88\x5A\xB9\xBB\xA6\x4A\x80\xF7\x49\x8A\xE4\x07\xC3\x1F", 16);
extern const UByteArray AMI_HASHED_HEADER_SECTION_GUID // 72A45C4B-F348-408F-B913-F7839F247CE2
    ("\x4B\x5C\xA4\x72\x48\xF3\x8F\x40\xB9\x13\xF7\x83\x9F\x24\x7C\xE2", 16);

std::vector<ItemInfo::BitName> aptioCapsuleFlagNames()
{
    const std::vector<ItemInfo::BitName> own = {
        { APTIO_CAPSULE_FLAG_PSS, "PSS padding" },
        { APTIO_CAPSULE_FLAG_HEADER_SIGNED, "header signed" },
        { APTIO_CAPSULE_FLAG_KEY_SIGNED, "root signs modulus only" },
        { APTIO_CAPSULE_FLAG_EMPTY, "not signed" },
        { APTIO_CAPSULE_FLAG_HMFT, "hashed ROM layout" },
    };
    std::vector<ItemInfo::BitName> names = uefiCapsuleFlagNames();
    names.insert(names.end(), own.begin(), own.end());
    return names;
}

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
void findLeakedAptioKeys(const ByteReader & header, UString & signingKey, UString & rootKey)
{
    const UINT32 signingKeyOffset = sizeof(APTIO_CAPSULE_HEADER) + sizeof(WIN_CERTIFICATE_UEFI_GUID);
    EFI_CERT_BLOCK_RSA2048_SHA256 signingBlock;
    if (!header.read(signingKeyOffset, signingBlock))
        return;
    signingKey = leakedKeyLookup(rsa2048PublicKeyPem(signingBlock.PublicKey));
    EFI_CERT_BLOCK_RSA2048_SHA256 rootBlock;
    if (header.read(signingKeyOffset + sizeof(signingBlock), rootBlock))
        rootKey = leakedKeyLookup(rsa2048PublicKeyPem(rootBlock.PublicKey));
}

static void checkKeys(ParserContext & context, const ByteReader & reader, const UModelIndex & index)
{
    UString leakedSigningKey;
    UString leakedRootKey;
    findLeakedAptioKeys(reader, leakedSigningKey, leakedRootKey);
    if (!leakedSigningKey.isEmpty()) {
        context.model->addInfo(index, leakedKeyInfo("Signing key is leaked", leakedSigningKey));
        context.msgWarning(AmiMessages::CapsuleSigningKeyLeaked,
                           UString("Aptio capsule header copy is signed with a leaked key (")
                               + leakedSigningKey
                               + UString("), anyone can sign a modified image"),
                           index);
    }
    if (!leakedRootKey.isEmpty()) {
        context.model->addInfo(index, leakedKeyInfo("Root key is leaked", leakedRootKey));
        context.msgWarning(AmiMessages::CapsuleRootKeyLeaked,
                           UString("Aptio capsule header copy holds a leaked root key (")
                               + leakedRootKey
                               + UString("), anyone can sign capsules for firmware that trusts it"),
                           index);
    }
}

// Where the certificate's data starts: the block of the signing key, or the SignedData of a PKCS#7 certificate
static const UINT32 CERTIFICATE_DATA_OFFSET = sizeof(APTIO_CAPSULE_HEADER) + sizeof(WIN_CERTIFICATE_UEFI_GUID);
// The block of the root key follows that of the signing key, even behind a certificate whose length leaves it out
static const UINT32 ROOT_BLOCK_OFFSET = CERTIFICATE_DATA_OFFSET + sizeof(EFI_CERT_BLOCK_RSA2048_SHA256);

static AptioSignedRange signedRange(const bool inHeader, const UINT32 offset, const UINT32 size)
{
    AptioSignedRange range;
    range.inHeader = inHeader;
    range.offset = offset;
    range.size = size;
    return range;
}

// A signature never made is one byte repeated: zeros in copies built without a signature, other values in some
// root keys' signatures that were never filled in
static bool signatureMissing(const UINT8* signature, const UINT32 size)
{
    for (UINT32 i = 1; i < size; i++) {
        if (signature[i] != signature[0])
            return false;
    }
    return true;
}

// AMI pads signatures with PKCS#1 v1.5 or with PSS, and the signature itself shows which
static rsa_signature_check checkRsa2048(const EFI_CERT_BLOCK_RSA2048_SHA256 & block, const UByteArray & data)
{
    const UINT8* bytes = reinterpret_cast<const UINT8*>(data.constData());
    const rsa_signature_check pkcs1 =
        rsa_check_signature(block.PublicKey, sizeof(block.PublicKey), RSA2048_SHA256_SECTION_EXPONENT,
                            block.Signature, sizeof(block.Signature), TCG_SIGNATURE_SCHEME_ID_RSASSA,
                            TCG_HASH_ALGORITHM_ID_SHA256, bytes, (UINT32)data.size());
    if (pkcs1 == RSA_SIGNATURE_VALID)
        return pkcs1;
    const rsa_signature_check pss =
        rsa_check_signature(block.PublicKey, sizeof(block.PublicKey), RSA2048_SHA256_SECTION_EXPONENT,
                            block.Signature, sizeof(block.Signature), TCG_SIGNATURE_SCHEME_ID_RSAPSS,
                            TCG_HASH_ALGORITHM_ID_SHA256, bytes, (UINT32)data.size());
    if (pss == RSA_SIGNATURE_VALID || pkcs1 == RSA_SIGNATURE_NOT_SUPPORTED)
        return pss;
    return pkcs1;
}

// The ranges the signature covers where the header holds a hashed ROM layout: the layout alone, whose hashes cover
// the image
static const char* signedLayout(const UByteArray & header, const APTIO_CAPSULE_HEADER & capsuleHeader,
                                std::vector<AptioSignedRange> & ranges)
{
    const UINT32 offset = capsuleHeader.RomLayoutOffset;
    const UINT32 size = amiHashedRomLayoutSize(header.mid((int)offset));
    if (size == 0)
        return "its header holds a table that isn't known";
    if (capsuleHeader.CapsuleHeader.Flags & APTIO_CAPSULE_FLAG_HEADER_SIGNED)
        return "its flags aren't known together";
    ranges.push_back(signedRange(true, offset, size));
    return NULL;
}

static const size_t MAX_SIGNED_AREAS = 1024; // Each is compared with the others, and real maps have far fewer

// The ranges the signature covers: the areas of the map with the signed attribute in its order, the header up to
// the certificate's data if the flags say so, and the map with its last entry, whose size is 0
static const char* listSignedRanges(const UByteArray & header, const UByteArray & image,
                                    std::vector<AptioSignedRange> & ranges)
{
    const ByteReader reader(header);
    APTIO_CAPSULE_HEADER capsuleHeader;
    if (!reader.read(0, capsuleHeader) || capsuleHeader.RomLayoutOffset == 0)
        return "it has no map of the signed areas";
    if (capsuleHeader.CapsuleHeader.Flags & APTIO_CAPSULE_FLAG_HMFT)
        return signedLayout(header, capsuleHeader, ranges);
    UINT64 total = 0;
    UINT32 offset = capsuleHeader.RomLayoutOffset;
    AMI_ROM_AREA area;
    for (;; offset += sizeof(area)) {
        if (!reader.read(offset, area))
            return "its map has no end";
        if (area.Size == 0)
            break;
        if ((area.Attributes & AMI_ROM_AREA_SIGNED) == 0)
            continue;
        if ((UINT64)area.Offset + area.Size > (UINT64)image.size())
            return "a signed area lies outside the image";
        // Areas of real maps overlap a little, and the signed data stays below twice the image, which keeps
        // what a damaged map makes of it small
        total += area.Size;
        if (total > 2 * (UINT64)image.size())
            return "its signed areas add up to twice the image";
        if (ranges.size() == MAX_SIGNED_AREAS)
            return "its map has too many signed areas";
        ranges.push_back(signedRange(false, area.Offset, area.Size));
    }
    if (capsuleHeader.CapsuleHeader.Flags & APTIO_CAPSULE_FLAG_HEADER_SIGNED)
        ranges.push_back(signedRange(true, 0, CERTIFICATE_DATA_OFFSET));
    const UINT32 mapEnd = offset + sizeof(area);
    ranges.push_back(signedRange(true, capsuleHeader.RomLayoutOffset, mapEnd - capsuleHeader.RomLayoutOffset));
    return NULL;
}

static UByteArray signedData(const UByteArray & header, const UByteArray & image,
                             const std::vector<AptioSignedRange> & ranges)
{
    UByteArray data;
    for (size_t i = 0; i < ranges.size(); i++) {
        const UByteArray & source = ranges[i].inHeader ? header : image;
        data += source.mid((int)ranges[i].offset, (int)ranges[i].size);
    }
    return data;
}

static void notVerified(AptioSignature & signature, const char* reason)
{
    signature.result = IntegrityResults::NotVerified;
    signature.reason = reason;
    signature.info.notVerified("Signature", reason);
}

static bool findSignedRanges(ParserContext & context, const UByteArray & header, const UByteArray & image,
                             AptioSignature & signature)
{
    const char* reason = listSignedRanges(header, image, signature.ranges);
    UINT64 total = 0;
    for (size_t i = 0; i < signature.ranges.size(); i++)
        total += signature.ranges[i].size;
    signature.isTooMuch = reason == NULL && !context.mayHashJoined(total);
    if (signature.isTooMuch)
        reason = "there is too much to hash";
    if (reason == NULL)
        return true;
    signature.ranges.clear();
    notVerified(signature, reason);
    return false;
}

// An image picked out of more data, such as the end of a whole flash in a capsule, may be the wrong one, so a
// signature that fails over it isn't known to be invalid
static void setResult(AptioSignature & signature, const bool valid, const bool imageIsCertain)
{
    if (!valid && !imageIsCertain) {
        notVerified(signature, "the image it signs isn't certain");
        return;
    }
    signature.result = integrityResultOf(valid);
    signature.info.result("Signature", valid);
}

// The root key signs the signing key's certificate block from the certificate's header on, or the modulus of the
// signing key alone. Firmware that trusts the signing key leaves the root key zero
static void verifyRoot(const UByteArray & header, const UINT32 flags, AptioSignature & signature)
{
    const ByteReader reader(header);
    EFI_CERT_BLOCK_RSA2048_SHA256 root;
    const UINT32 rootKeyOffset = ROOT_BLOCK_OFFSET + offsetof(EFI_CERT_BLOCK_RSA2048_SHA256, PublicKey);
    if (!reader.read(ROOT_BLOCK_OFFSET, root) || isFilledWith(reader, rootKeyOffset, sizeof(root.PublicKey), 0))
        return;
    if (signatureMissing(root.Signature, sizeof(root.Signature))) {
        signature.info.text("Root signature", UString("not set"));
        return;
    }
    UINT32 offset = sizeof(APTIO_CAPSULE_HEADER);
    UINT32 size = ROOT_BLOCK_OFFSET - offset;
    if (flags & APTIO_CAPSULE_FLAG_KEY_SIGNED) {
        offset = CERTIFICATE_DATA_OFFSET + offsetof(EFI_CERT_BLOCK_RSA2048_SHA256, PublicKey);
        size = sizeof(root.PublicKey);
    }
    const rsa_signature_check check = checkRsa2048(root, header.mid((int)offset, (int)size));
    if (check == RSA_SIGNATURE_NOT_SUPPORTED) {
        signature.rootResult = IntegrityResults::NotVerified;
        signature.info.notVerified("Root signature", "the key isn't supported");
        return;
    }
    signature.rootResult = integrityResultOf(check == RSA_SIGNATURE_VALID);
    signature.rootRanges.push_back(signedRange(true, offset, size));
    signature.info.result("Root signature", check == RSA_SIGNATURE_VALID);
}

static void verifyRsa2048(ParserContext & context, const UByteArray & header, const UByteArray & image,
                          const bool imageIsCertain, AptioSignature & signature)
{
    const ByteReader reader(header);
    EFI_CERT_BLOCK_RSA2048_SHA256 block;
    if (!reader.read(CERTIFICATE_DATA_OFFSET, block)) {
        notVerified(signature, "the certificate is cut short");
        return;
    }
    if (signatureMissing(block.Signature, sizeof(block.Signature))) {
        signature.info.text("Signature", UString("not set"));
        return;
    }
    const UByteArray hashType(reinterpret_cast<const char*>(&block.HashType), sizeof(EFI_GUID));
    if (hashType != EFI_HASH_ALGORITHM_SHA256_GUID) {
        notVerified(signature, "its hash isn't SHA-256");
        return;
    }
    if (!findSignedRanges(context, header, image, signature))
        return;
    const rsa_signature_check check = checkRsa2048(block, signedData(header, image, signature.ranges));
    if (check == RSA_SIGNATURE_NOT_SUPPORTED) {
        notVerified(signature, "the key isn't supported");
        return;
    }
    setResult(signature, check == RSA_SIGNATURE_VALID, imageIsCertain);
}

// A PKCS#7 certificate holds a bare SignedData of the same data, and no root key
static void verifyPkcs7(ParserContext & context, const UByteArray & header, const UByteArray & image,
                        const WIN_CERTIFICATE_UEFI_GUID & certificate, const bool imageIsCertain,
                        AptioSignature & signature)
{
    const ByteReader reader(header);
    const UINT64 end = (UINT64)sizeof(APTIO_CAPSULE_HEADER) + certificate.Header.Length;
    const bool fits = certificate.Header.Length > sizeof(certificate) && end <= (UINT64)header.size();
    if (!fits) {
        notVerified(signature, "the certificate is cut short");
        return;
    }
    const UINT32 dataSize = certificate.Header.Length - sizeof(certificate);
    if (isFilledWith(reader, CERTIFICATE_DATA_OFFSET, dataSize, 0)) {
        signature.info.text("Signature", UString("not set"));
        return;
    }
    if (!findSignedRanges(context, header, image, signature))
        return;
    const Pkcs7Signature pkcs7 =
        verifyPkcs7Signature(context, header.mid((int)CERTIFICATE_DATA_OFFSET, (int)dataSize),
                             signedData(header, image, signature.ranges));
    addPkcs7Signer(signature.info, pkcs7);
    if (pkcs7.notVerified != NULL) {
        notVerified(signature, pkcs7.notVerified);
        return;
    }
    setResult(signature, pkcs7.result == IntegrityResults::Valid, imageIsCertain);
}

AptioSignature verifyAptioSignature(ParserContext & context, const UByteArray & header, const UByteArray & image,
                                    const bool imageIsCertain)
{
    AptioSignature signature;
    const ByteReader reader(header);
    APTIO_CAPSULE_HEADER capsuleHeader;
    WIN_CERTIFICATE_UEFI_GUID certificate = { };
    if (!reader.read(0, capsuleHeader) || !reader.read(sizeof(capsuleHeader), certificate)) {
        notVerified(signature, "the header is cut short");
        return signature;
    }
    const UINT32 flags = capsuleHeader.CapsuleHeader.Flags;
    const UByteArray type(reinterpret_cast<const char*>(&certificate.CertType), sizeof(EFI_GUID));
    if (flags & ~APTIO_CAPSULE_KNOWN_FLAGS) {
        notVerified(signature, "its flags aren't known");
        return signature;
    }
    if (type == EFI_CERT_TYPE_PKCS7_GUID) {
        verifyPkcs7(context, header, image, certificate, imageIsCertain, signature);
        return signature;
    }
    if (type != EFI_CERT_TYPE_RSA2048_SHA256_GUID) {
        notVerified(signature, "its certificate type isn't known");
        return signature;
    }
    verifyRsa2048(context, header, image, imageIsCertain, signature);
    verifyRoot(header, flags, signature);
    return signature;
}

// Some maps list an area twice, which the signature covers twice, but which is one range of the image
static bool listedBefore(const std::vector<AptioSignedRange> & ranges, const size_t i)
{
    return std::find(ranges.begin(), ranges.begin() + i, ranges[i]) != ranges.begin() + i;
}

static void addRanges(ParserContext & context, const UModelIndex & source, const UINT8 mechanism,
                      const UINT8 result, const std::vector<AptioSignedRange> & ranges, const UINT32 headerOffset,
                      const UINT32 imageOffset)
{
    if (result == 0 || ranges.empty())
        return;
    context.integrityGroups += 1;
    for (size_t i = 0; i < ranges.size(); i++) {
        if (listedBefore(ranges, i))
            continue;
        const UINT32 base = ranges[i].inHeader ? headerOffset : imageOffset;
        context.addIntegrity(source, mechanism, TCG_HASH_ALGORITHM_ID_SHA256, result, context.integrityGroups,
                             base + ranges[i].offset, ranges[i].size);
    }
}

static void addRangeLines(ItemInfo & info, const char* label, const std::vector<AptioSignedRange> & ranges,
                          const UINT32 headerOffset, const UINT32 imageOffset)
{
    for (size_t i = 0; i < ranges.size(); i++) {
        if (listedBefore(ranges, i))
            continue;
        const UINT32 base = ranges[i].inHeader ? headerOffset : imageOffset;
        info.text(label, usprintf("%Xh, size %Xh", base + ranges[i].offset, ranges[i].size));
    }
}

void addAptioSignatureFacts(ParserContext & context, const AptioSignature & signature, const UModelIndex & source,
                            const UINT32 headerOffset, const UINT32 imageOffset)
{
    if (signature.result == 0 && signature.rootResult == 0)
        return;
    TreeModel* model = context.model;
    ItemInfo ranges;
    if (model->inImage(source)) {
        addRanges(context, source, IntegrityMechanisms::AptioSignature, signature.result, signature.ranges,
                  headerOffset, imageOffset);
        addRanges(context, source, IntegrityMechanisms::AptioRootSignature, signature.rootResult,
                  signature.rootRanges, headerOffset, imageOffset);
        addRangeLines(ranges, "Signed range", signature.ranges, headerOffset, imageOffset);
        addRangeLines(ranges, "Root-signed range", signature.rootRanges, headerOffset, imageOffset);
    }
    context.securityInfo += model->name(source) + usprintf(" found at base %Xh\n", model->base(source));
    context.securityInfo += ranges.toString() + signature.info.toString() + UString("\n");
}

UByteArray aptioHeaderImage(const TreeModel* model, const UModelIndex & index, const APTIO_CAPSULE_HEADER & header,
                            UModelIndex & image)
{
    image = UModelIndex();
    if (header.CapsuleHeader.CapsuleImageSize <= header.RomImageOffset)
        return UByteArray();
    const UINT32 size = header.CapsuleHeader.CapsuleImageSize - header.RomImageOffset;
    for (image = index.parent(); image.isValid(); image = image.parent()) {
        if (model->fullSize(image) == size)
            return model->header(image) + model->body(image) + model->tail(image);
    }
    image = model->index(0, 0);
    if (!image.isValid() || model->fullSize(image) <= size) {
        image = UModelIndex();
        return UByteArray();
    }
    return (model->header(image) + model->body(image) + model->tail(image)).left((int)size);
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
    info.bitsByMask("Flags", header.CapsuleHeader.Flags, aptioCapsuleFlagNames(), 8);
    WIN_CERTIFICATE_UEFI_GUID certificate = { };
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

    // The firmware doesn't verify the copy, and genuine images fail with it, so its result is only shown
    AptioSignature signature;
    UModelIndex image;
    const bool hasHashes = (header.CapsuleHeader.Flags & APTIO_CAPSULE_FLAG_HMFT) != 0;
    if (isSigned && hasHashes)
        signature = verifyAptioSignature(context, data, UByteArray(), true);
    else if (isSigned) {
        const UByteArray imageData = aptioHeaderImage(model, index, header, image);
        // An item of the image's size is the image, the start of a larger file only may be
        const bool imageIsCertain = image.isValid() && (UINT32)imageData.size() == model->fullSize(image);
        if (imageData.isEmpty())
            notVerified(signature, "the image it signs isn't found");
        else
            signature = verifyAptioSignature(context, data, imageData, imageIsCertain);
    }
    info.add(signature.info);
    const UModelIndex headerIndex =
        model->addItem(model->headerSize(index), Types::AptioCapsuleHeader, 0, UString("AMI Aptio capsule header"),
                       UString(), info.lines(), data.left(headerSize), data.mid(headerSize), UByteArray(), index);
    // Without its image a copy has no signed ranges, and the Security tab lists its result alone
    const UINT32 imageBase = image.isValid() ? model->base(image) : 0;
    addAptioSignatureFacts(context, signature, headerIndex, model->base(headerIndex), imageBase);
    if (signature.isTooMuch)
        context.imageState.romLayoutsNotHashed.push_back(headerIndex);
    if (hasCertificate && certificateType == EFI_CERT_TYPE_RSA2048_SHA256_GUID)
        checkKeys(context, reader, headerIndex);

    // The map of the areas the signature covers has the layout of AMI's older ROM layout table
    if (hasHashes)
        parseAmiHashedRomLayout(context, headerIndex);
    else if (header.RomLayoutOffset != 0)
        parseAmiOlderRomLayout(context, headerIndex);
    return U_SUCCESS;
}
