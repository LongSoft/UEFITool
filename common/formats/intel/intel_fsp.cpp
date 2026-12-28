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

#include <algorithm>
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
#include "intel_fsp_info.h"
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
            || hashHeader.Size > SHA512_HASH_SIZE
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
                       UByteArray(), parent);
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
        result = integrityResultOf(isValid);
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

// The bytes that a component's ranges lie in: those of the data from start on, where the first one has the number
// that origin gives in the ranges
struct FspComponentPlace {
    const UByteArray* data;
    UINT64 start;
    UINT64 size;
    UINT64 origin;
    bool isImage;        // Or unpacked data, whose bytes no integrity record can name
    const char* outside; // The reason when a range doesn't lie in these bytes
};

typedef std::vector<std::pair<UINT32, UINT32>> FspRangePlaces;

// The places of the hashed ranges in the data, or the reason why they can't be verified
static const char* findHashedRanges(ParserContext & context, const FspComponent & component,
                                    const FspComponentPlace & place, FspRangePlaces & places)
{
    UINT64 total = 0;
    for (size_t i = 0; i < component.ranges.size(); i++) {
        const INTEL_FSP_RANGE & range = component.ranges[i];
        if (range.Flags & INTEL_FSP_RANGE_NOT_HASHED)
            continue;
        const UINT64 offset = (UINT64)range.Base - place.origin;
        if (range.Base < place.origin || offset + range.Size > place.size)
            return place.outside;
        total += range.Size;
        const UINT32 size = range.Size;
        places.push_back(std::make_pair((UINT32)(place.start + offset), size));
    }
    if (places.empty())
        return "it has no ranges";
    return context.mayHashJoined(total) ? NULL : "there is too much to hash";
}

static bool isRightHash(const UByteArray & image, const FspRangePlaces & places, const FspHash & stored)
{
    UByteArray data;
    for (size_t i = 0; i < places.size(); i++)
        data += image.mid(places[i].first, places[i].second);
    UINT8 hash[SHA384_HASH_SIZE];
    if (stored.algorithm == TCG_HASH_ALGORITHM_ID_SHA384)
        sha384(data.constData(), (unsigned long)data.size(), hash);
    else
        sha256(data.constData(), (unsigned long)data.size(), hash);
    return memcmp(hash, stored.bytes.data(), stored.bytes.size()) == 0;
}

// What the check of a component's hash came to
struct FspHashCheck {
    FspHashCheck() : stored(NULL), reason("it isn't found"), isValid(false), isImage(false) { }

    const FspHash* stored;
    const char* reason; // Why the hash isn't verified, or NULL
    FspRangePlaces places;
    bool isValid;
    bool isImage; // The places are places in the image
};

static void checkHash(ParserContext & context, const FspComponent & component, const FspComponentPlace & place,
                      FspHashCheck & check)
{
    check.places.clear();
    check.isImage = place.isImage;
    check.reason = findHashedRanges(context, component, place, check.places);
    if (check.reason == NULL)
        check.isValid = isRightHash(*place.data, check.places, *check.stored);
}

// The component whose info header the item is. Its offsets count from the start of the volume with the header
static void checkComponent(ParserContext & context, const FspComponent & component, const UModelIndex & infoHeader,
                           FspHashCheck & check)
{
    const TreeModel* model = context.model;
    const UModelIndex volume = model->findParentOfType(infoHeader, Types::Volume);
    if (!volume.isValid())
        return;
    FspComponentPlace place = { };
    place.outside = "a range lies outside of it";
    place.size = intelFspComponentSize(model, infoHeader);
    if (model->inImage(volume)) {
        place.data = &context.openedImage;
        place.start = model->base(volume);
        place.isImage = true;
        place.size = std::min(place.size, (UINT64)context.openedImage.size() - place.start);
        checkHash(context, component, place, check);
        return;
    }
    const UModelIndex holder = model->parent(volume);
    if (!context.takeHashingBudget(model->fullSize(holder))) {
        check.reason = "there is too much to hash";
        return;
    }
    // Offsets below unpacked data count from its start, all others from the header of the item around them
    const UINT32 headerSize = model->holdsUnpackedData(holder) ? 0 : model->headerSize(holder);
    const UByteArray bytes = model->wholeBody(holder).mid(model->offset(volume) - headerSize);
    place.data = &bytes;
    place.size = std::min(place.size, (UINT64)bytes.size());
    checkHash(context, component, place, check);
}

// The info headers of a component's kind, in the order of the image
static std::vector<UModelIndex> infoHeadersOf(ParserContext & context, const UINT8 component)
{
    const UINT8 subtype = component == INTEL_FSP_COMPONENT_M ? Subtypes::FspMInfoHeader : Subtypes::FspSInfoHeader;
    const std::vector<UModelIndex> & all = context.itemsToVerify[ItemLists::IntelFspInfoHeaders];
    std::vector<UModelIndex> found;
    for (size_t i = 0; i < all.size() && found.size() < MAX_VERIFIED_ITEMS; i++)
        if (context.model->subtype(all[i]) == subtype)
            found.push_back(all[i]);
    return found;
}

static const char* hashLabel(const UINT8 component)
{
    switch (component) {
        case INTEL_FSP_COMPONENT_T: return "FSP-T hash";
        case INTEL_FSP_COMPONENT_M: return "FSP-M hash";
        case INTEL_FSP_COMPONENT_S: return "FSP-S hash";
    }
    return NULL;
}

static ItemInfo hashResult(ParserContext & context, const UModelIndex & item, const FspComponent & component,
                           const FspHashCheck & check)
{
    ItemInfo info;
    if (check.reason != NULL) {
        info.notVerified(hashLabel(component.number), check.reason);
        return info;
    }
    if (check.isImage) {
        context.integrityGroups++;
        for (size_t i = 0; i < check.places.size(); i++) {
            context.addIntegrity(item, IntegrityMechanisms::FspHash, check.stored->algorithm,
                                 integrityResultOf(check.isValid), context.integrityGroups, check.places[i].first,
                                 check.places[i].second);
        }
    }
    if (!check.isValid) {
        context.msgError(FspMessages::ComponentHashInvalid,
                         componentName(component.number)
                             + UString(" has an invalid hash in the Intel FSP boot manifest"),
                         item);
    }
    info.result(hashLabel(component.number), check.isValid);
    return info;
}

// Which of the manifests this is, and the address at which the processor sees it
struct FspManifestPlace {
    size_t number;
    size_t count;
    UINT64 address;
};

// FSP-T runs in place, so its ranges are addresses. Each copy of the boot block comes with its own FSP-M and
// FSP-S. If there aren't as many of them as manifests, it is enough that one of them fits
static ItemInfo verifyHash(ParserContext & context, const UModelIndex & item, const FspComponent & component,
                           const FspManifestPlace & manifest)
{
    FspHashCheck check;
    check.stored = findVerifiableHash(component);
    if (!check.stored) {
        check.reason = "its algorithm isn't supported";
    }
    else if (component.number == INTEL_FSP_COMPONENT_T) {
        FspComponentPlace place = { };
        place.data = &context.openedImage;
        place.size = (UINT64)context.openedImage.size();
        place.origin = manifest.address - context.model->base(item);
        place.outside = "a range lies outside of the image";
        place.isImage = true;
        checkHash(context, component, place, check);
    }
    else {
        const std::vector<UModelIndex> headers = infoHeadersOf(context, component.number);
        const bool isPaired = headers.size() == manifest.count;
        const size_t first = isPaired ? manifest.number : 0;
        const size_t end = isPaired ? first + 1 : headers.size();
        for (size_t i = first; i < end && !check.isValid; i++)
            checkComponent(context, component, headers[i], check);
    }
    return hashResult(context, item, component, check);
}

static void verifyManifest(ParserContext & context, const UModelIndex & item, const FspManifestPlace & place)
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
        if (hashLabel(component.number) != NULL)
            results.add(verifyHash(context, item, component, place));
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
    FspManifestPlace place = { };
    place.count = manifests.size();
    place.address = imageDiff + context.model->base(manifests.back());
    for (size_t i = 0; i < manifests.size() && i < MAX_VERIFIED_ITEMS; i++) {
        place.number = i;
        verifyManifest(context, manifests[i], place);
    }
    context.leaveUnverified(manifests, MAX_VERIFIED_ITEMS, "Signature", "FSP manifests",
                            IntegrityMechanisms::FspManifestSignature, TCG_HASH_ALGORITHM_ID_SHA256);
}
