/* intel_fsp.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of the boot manifest of Intel's FSP, called through the table of formats.
 */

#include "intel_fsp.h"

#include <cstring>
#include <string>
#include <vector>

#include "../../bytereader.h"
#include "../../crypto/rsa.h"
#include "../../crypto/sha2.h"
#include "../../iteminfo.h"
#include "../../parsercontext.h"
#include "../../records.h"
#include "../../types.h"
#include "../../utility.h"
#include "../formats.h"
#include "../uefi/uefi_file.h"
#include "intel_key_signature.h"

#define ADDRESS_SPACE_SIZE 0x100000000ULL

// Real manifests name three components with five hashes each. Data can hold the signature of one at every few
// bytes, so reading what follows it has to stay cheap
#define MAX_FSP_COMPONENTS 8
#define MAX_FSP_HASHES     8

struct FspHash {
    UINT16 algorithm;
    std::vector<UINT8> bytes;
};

struct FspComponent {
    UINT8 number;
    std::vector<FspHash> hashes;
    std::vector<INTEL_FSP_RANGE> ranges;
};

struct FspManifest {
    INTEL_FSP_MANIFEST_HEADER header;
    std::vector<FspComponent> components; // The first one is the one that isn't known
};

static bool readHashes(const ByteReader & reader, UINT64 & offset, FspComponent & component)
{
    INTEL_FSP_HASH_LIST list;
    if (!reader.read(offset, list) || list.Count > MAX_FSP_HASHES)
        return false;
    const UINT64 end = offset + list.Size;
    component.number = list.Component;
    offset += sizeof(list);
    for (UINT32 i = 0; i < list.Count; i++) {
        INTEL_FSP_HASH_HEADER hashHeader;
        FspHash hash;
        if (!reader.read(offset, hashHeader)
            || !reader.readArray(offset + sizeof(hashHeader), hashHeader.Size, hash.bytes))
            return false;
        hash.algorithm = hashHeader.Algorithm;
        component.hashes.push_back(hash);
        offset += sizeof(hashHeader) + hashHeader.Size;
    }
    return offset == end;
}

// Returns false if the lists don't end at the key signature
static bool readManifest(const ByteReader & reader, const UINT32 offset, FspManifest & manifest)
{
    const INTEL_BOOT_GUARD_MANIFEST_HEADER & header = manifest.header.Header;
    if (!reader.read(offset, manifest.header)
        || header.Signature != INTEL_FSP_MANIFEST_SIGNATURE
        || header.Version != INTEL_FSP_MANIFEST_VERSION)
        return false;
    UINT64 position = (UINT64)offset + sizeof(manifest.header);
    FspComponent unknown;
    if (!readHashes(reader, position, unknown))
        return false;
    manifest.components.assign(1, unknown);

    UINT8 count = 0;
    if (!reader.read(position + INTEL_FSP_COMPONENT_COUNT, count) || count > MAX_FSP_COMPONENTS)
        return false;
    position += INTEL_FSP_COMPONENT_COUNT + sizeof(count);
    for (UINT32 i = 0; i < count; i++) {
        FspComponent component;
        if (!readHashes(reader, position, component))
            return false;
        manifest.components.push_back(component);
    }
    // The ranges of the components follow in the same order
    for (UINT32 i = 1; i <= count; i++) {
        FspComponent & component = manifest.components[i];
        INTEL_FSP_RANGE_LIST list;
        if (!reader.read(position, list)
            || list.Component != component.number
            || !reader.readArray(position + sizeof(list), list.Count, component.ranges))
            return false;
        position += sizeof(list) + list.Count * sizeof(INTEL_FSP_RANGE);
    }
    return position == (UINT64)offset + header.KeySignatureOffset;
}

// The body of a raw file outside of a volume stays with its file
UINT32 intelFspManifestSize(RawAreaSearch & search, const UINT32 offset)
{
    FspManifest manifest;
    if (!readManifest(search.reader, offset, manifest))
        return 0;
    const UINT64 end =
        intelKeySignatureEnd(search.reader, (UINT64)offset + manifest.header.Header.KeySignatureOffset);
    if (end == 0)
        return 0;
    const UINT32 size = (UINT32)(end - offset);
    return isBodyOfRawFile(search.reader, offset, size) ? 0 : size;
}

static UString versionText(const INTEL_FSP_MANIFEST_HEADER & header)
{
    return usprintf("%02X.%02X.%04X.%04X", header.Major, header.Minor, header.Revision, header.Build);
}

static ItemInfo manifestInfo(const INTEL_FSP_MANIFEST_HEADER & header)
{
    ItemInfo info;
    info.hex("Version", header.Header.Version, 2);
    info.text("FSP version", versionText(header));
    return info;
}

USTATUS parseIntelFspManifest(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                              const UModelIndex & parent)
{
    TreeModel* model = context.model;
    INTEL_FSP_MANIFEST_HEADER header;
    if (!ByteReader(data).read(0, header))
        return U_INVALID_PARAMETER;
    const UModelIndex index =
        model->addItem(localOffset, Types::FspManifest, 0, UString("Intel FSP boot manifest"), UString(),
                       manifestInfo(header).toString(), data.left(sizeof(header)), data.mid(sizeof(header)),
                       UByteArray(), fixedStateInRawArea(model, parent), parent);
    if (model->inImage(index))
        context.verifyLater(ItemLists::IntelFspManifests, index);
    return U_SUCCESS;
}

USTATUS showIntelFspManifest(const UByteArray & data, const UINT32 offset, ItemInfo & info)
{
    FspManifest manifest;
    if (!readManifest(ByteReader(data), offset, manifest))
        return U_INVALID_PARAMETER;
    info.hex("Local offset", offset, 8);
    info.hex("Manifest version", manifest.header.Header.Version, 2);
    info.text("FSP version", versionText(manifest.header));
    return U_SUCCESS;
}

static UString componentName(const UINT8 number)
{
    switch (number) {
        case INTEL_FSP_COMPONENT_T: return UString("FSP-T");
        case INTEL_FSP_COMPONENT_M: return UString("FSP-M");
        case INTEL_FSP_COMPONENT_S: return UString("FSP-S");
    }
    return usprintf("Component %02Xh", number);
}

static std::string textOf(const std::vector<UINT8> & bytes)
{
    return std::string(bytes.begin(), bytes.end());
}

// The hashes and ranges of a component. Only FSP-T runs in place and has addresses, the ranges of the others count
// from their starts
static UString componentLines(const FspComponent & component)
{
    const UString name = componentName(component.number);
    const char* placeLabel = component.number == INTEL_FSP_COMPONENT_T ? "Address" : "Offset";
    UString lines;
    for (size_t i = 0; i < component.hashes.size(); i++) {
        const FspHash & hash = component.hashes[i];
        lines += name + UString(" hash (") + hashTypeToUString(hash.algorithm) + UString("): ");
        lines += hexBytes(textOf(hash.bytes)) + UString("\n");
    }
    if (component.ranges.empty())
        return lines;
    lines += name + UString(" ranges:\n");
    for (size_t i = 0; i < component.ranges.size(); i++) {
        const INTEL_FSP_RANGE & range = component.ranges[i];
        const bool isHashed = (range.Flags & INTEL_FSP_RANGE_NOT_HASHED) == 0;
        const char* end = isHashed ? "\n" : ", not hashed\n";
        lines += usprintf("Flags: %08Xh, %s: %08Xh, Size: %08Xh", range.Flags, placeLabel, range.Base, range.Size);
        lines += UString(end);
    }
    return lines;
}

// The key and the signature for the Security tab
static UString keyLines(const IntelKeySignature & keySignature)
{
    ItemInfo exponent;
    exponent.hex("Public key exponent", keySignature.exponent);
    ItemInfo scheme;
    scheme.hex("Signature scheme", keySignature.signatureHeader.Scheme, 4);
    UString lines = exponent.toString() + UString("Public key:");
    lines += hexBytes(textOf(keySignature.key), true) + UString("\n") + scheme.toString();
    lines += UString("RSA signature:") + hexBytes(textOf(keySignature.signature), true) + UString("\n");
    return lines;
}

// The signature covers the manifest up to its key. The header of the signature states the scheme of PKCS#1 v1.5,
// but the signature is RSASSA-PSS
static ItemInfo verifySignature(ParserContext & context, const UModelIndex & item, const UByteArray & bytes,
                                const UINT32 keyOffset, const IntelKeySignature & keySignature)
{
    static const char* const label = "Signature";
    const bool isRsa = keySignature.keyHeader.KeyAlgorithm == INTEL_BOOT_GUARD_KEY_ALGORITHM_RSA;
    const std::vector<UINT8> key(keySignature.key.rbegin(), keySignature.key.rend());
    const std::vector<UINT8> signature(keySignature.signature.rbegin(), keySignature.signature.rend());
    UINT16 algorithm = 0;
    rsa_signature_check check = RSA_SIGNATURE_NOT_SUPPORTED;
    if (isRsa) {
        algorithm = keySignature.signatureHeader.HashAlgorithm;
        check = rsa_check_signature(key.data(), (UINT32)key.size(), keySignature.exponent, signature.data(),
                                    (UINT32)signature.size(), TCG_SIGNATURE_SCHEME_ID_RSAPSS, algorithm,
                                    reinterpret_cast<const UINT8*>(bytes.constData()), keyOffset);
    }

    ItemInfo info;
    UINT8 result = IntegrityResults::NotVerified;
    if (check != RSA_SIGNATURE_NOT_SUPPORTED) {
        const bool isValid = check == RSA_SIGNATURE_VALID;
        result = isValid ? IntegrityResults::Valid : IntegrityResults::Invalid;
        info.result(label, isValid);
    }
    else if (isRsa) {
        info.notVerified(label, "it isn't supported");
        info.text("Unsupported type",
                  hashTypeToUString(algorithm) + usprintf(", %u-bit key", keySignature.keyHeader.KeySize));
    }
    else {
        info.notVerified(label, "the key isn't supported");
    }
    context.integrityGroups++;
    context.addIntegrity(item, IntegrityMechanisms::FspManifestSignature, algorithm, result,
                         context.integrityGroups, context.model->base(item), keyOffset);
    context.addSignatureBlock(item, context.model->base(item) + keyOffset,
                              context.model->base(item) + (UINT32)keySignature.end);
    if (result == IntegrityResults::Invalid) {
        context.msgError(FspMessages::ManifestSignatureInvalid,
                         UString("Intel FSP boot manifest signature is invalid"), item);
    }
    return info;
}

static const FspHash* findVerifiableHash(const FspComponent & component)
{
    for (size_t i = 0; i < component.hashes.size(); i++) {
        const FspHash & hash = component.hashes[i];
        const size_t size = hash.bytes.size();
        if ((hash.algorithm == TCG_HASH_ALGORITHM_ID_SHA384 && size == SHA384_HASH_SIZE)
            || (hash.algorithm == TCG_HASH_ALGORITHM_ID_SHA256 && size == SHA256_HASH_SIZE))
            return &hash;
    }
    return NULL;
}

// The places of the hashed ranges in the image, or the reason why they can't be verified
static const char* findHashedRanges(ParserContext & context, const FspComponent & component,
                                    const UINT64 addressDiff, std::vector<std::pair<UINT32, UINT32>> & places)
{
    const UINT64 imageSize = (UINT64)context.openedImage.size();
    UINT64 total = 0;
    for (size_t i = 0; i < component.ranges.size(); i++) {
        const INTEL_FSP_RANGE & range = component.ranges[i];
        if (range.Flags & INTEL_FSP_RANGE_NOT_HASHED)
            continue;
        const UINT64 offset = (UINT64)range.Base - addressDiff;
        if (range.Base < addressDiff || offset + range.Size > imageSize)
            return "a range lies outside of the image";
        total += range.Size;
        const UINT32 size = range.Size;
        places.push_back(std::make_pair((UINT32)offset, size));
    }
    if (places.empty())
        return "it has no ranges";
    return context.takeHashingBudget(total) ? NULL : "there is too much to hash";
}

static ItemInfo verifyHash(ParserContext & context, const UModelIndex & item, const FspComponent & component,
                           const UINT64 addressDiff)
{
    static const char* const label = "FSP-T hash";
    ItemInfo info;
    const FspHash* stored = findVerifiableHash(component);
    if (!stored) {
        info.notVerified(label, "its algorithm isn't supported");
        return info;
    }
    std::vector<std::pair<UINT32, UINT32>> places;
    const char* reason = findHashedRanges(context, component, addressDiff, places);
    if (reason != NULL) {
        info.notVerified(label, reason);
        return info;
    }

    UByteArray data;
    for (size_t i = 0; i < places.size(); i++)
        data += context.openedImage.mid(places[i].first, places[i].second);
    UINT8 hash[SHA384_HASH_SIZE];
    if (stored->algorithm == TCG_HASH_ALGORITHM_ID_SHA384)
        sha384(data.constData(), (unsigned long)data.size(), hash);
    else
        sha256(data.constData(), (unsigned long)data.size(), hash);
    const bool isValid = memcmp(hash, stored->bytes.data(), stored->bytes.size()) == 0;
    const UINT8 result = isValid ? IntegrityResults::Valid : IntegrityResults::Invalid;
    context.integrityGroups++;
    for (size_t i = 0; i < places.size(); i++) {
        context.addIntegrity(item, IntegrityMechanisms::FspHash, stored->algorithm, result,
                             context.integrityGroups, places[i].first, places[i].second);
    }
    if (!isValid) {
        context.msgError(FspMessages::FspTHashInvalid,
                         UString("FSP-T has an invalid hash in the Intel FSP boot manifest"), item);
    }
    info.result(label, isValid);
    return info;
}

// itemAddress is the address at which the processor sees the manifest
static void verifyManifest(ParserContext & context, const UModelIndex & item, const UINT64 itemAddress)
{
    TreeModel* model = context.model;
    const UByteArray bytes = model->header(item) + model->body(item);
    const ByteReader reader(bytes);
    FspManifest manifest;
    if (!readManifest(reader, 0, manifest))
        return;
    const UINT32 keyOffset = manifest.header.Header.KeySignatureOffset;
    IntelKeySignature keySignature;
    if (!readIntelKeySignature(reader, keyOffset, keySignature))
        return;

    ItemInfo results = verifySignature(context, item, bytes, keyOffset, keySignature);
    UString & security = context.securityInfo;
    security += usprintf("Intel FSP boot manifest found at base %Xh\n", model->base(item));
    security += manifestInfo(manifest.header).toString();
    for (size_t i = 0; i < manifest.components.size(); i++) {
        const FspComponent & component = manifest.components[i];
        security += componentLines(component);
        if (component.number == INTEL_FSP_COMPONENT_T)
            results.add(verifyHash(context, item, component, itemAddress - model->base(item)));
    }
    model->addInfoLine(item, results.lines());
    if (keySignature.keyHeader.KeyAlgorithm == INTEL_BOOT_GUARD_KEY_ALGORITHM_RSA)
        security += keyLines(keySignature);
    security += results.toString() + UString("\n");
}

// The boot block can come in several copies, and the addresses of each one are those of the last, which is the one
// the processor starts from. Without a volume top file the flash image still ends at 4 GB
void verifyIntelFspManifests(ParserContext & context)
{
    const std::vector<UModelIndex> & manifests = context.itemsToVerify[ItemLists::IntelFspManifests];
    if (manifests.empty())
        return;
    UINT64 imageDiff = context.imageState.addressDiff;
    if (imageDiff >= ADDRESS_SPACE_SIZE)
        imageDiff = ADDRESS_SPACE_SIZE - context.openedImage.size();
    const UINT64 itemAddress = imageDiff + context.model->base(manifests.back());
    for (size_t i = 0; i < manifests.size() && i < MAX_VERIFIED_ITEMS; i++)
        verifyManifest(context, manifests[i], itemAddress);
}
