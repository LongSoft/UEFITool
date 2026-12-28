/* fasr_manifest.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.
 */

#include "fasr_manifest.h"

#include <cstring>
#include <map>
#include <string>
#include <vector>

#include "../../bytereader.h"
#include "../../iteminfo.h"
#include "../../parsercontext.h"
#include "../../records.h"
#include "../../types.h"
#include "../../utility.h"
#include "../../crypto/sha2.h"
#include "../formats.h"
#include "../uefi/uefi_pkcs7.h"
#include "../uefi/uefi_file.h"

static_assert(sizeof(FASR_PCR_VALUE().Hash) == SHA256_HASH_SIZE, "the hashes of the manifests are of SHA-256");

static UByteArray hashBytes(const UINT8 (&hash)[SHA256_HASH_SIZE])
{
    return UByteArray(reinterpret_cast<const char*>(hash), sizeof(hash));
}

static bool isOneSha256(const UINT32 hashCount, const UINT16 algorithm)
{
    return hashCount == 1 && algorithm == TCG_HASH_ALGORITHM_ID_SHA256;
}

static FasrListEnd readEvents(const ByteReader & reader, FasrManifest & manifest)
{
    UINT64 offset = manifest.header.EventOffset;
    for (UINT32 i = 0; i < manifest.header.EventCount; i++) {
        FASR_EVENT_HEADER header;
        UINT8 hash[SHA256_HASH_SIZE];
        UINT32 dataSize = 0;
        std::vector<char> bytes;
        if (i == FASR_MAX_EVENTS || !reader.read(offset, header))
            return FASR_LIST_TOO_BIG;
        if (!isOneSha256(header.HashCount, header.HashAlgorithm))
            return FASR_LIST_HASHES_UNKNOWN;
        offset += sizeof(header);
        if (!reader.read(offset, hash) || !reader.read(offset + sizeof(hash), dataSize))
            return FASR_LIST_TOO_BIG;
        offset += sizeof(hash) + sizeof(dataSize);
        if (!reader.readArray(offset, dataSize, bytes))
            return FASR_LIST_TOO_BIG;
        offset += dataSize;
        const FasrEvent found = { header.PcrIndex, header.EventType, hashBytes(hash),
                                  UByteArray(bytes.data(), (int)bytes.size()) };
        manifest.events.push_back(found);
    }
    return FASR_LIST_COMPLETE;
}

static FasrListEnd readPcrValues(const ByteReader & reader, FasrManifest & manifest)
{
    UINT64 offset = manifest.header.PcrOffset;
    for (UINT32 i = 0; i < manifest.header.PcrCount; i++) {
        FASR_PCR_VALUE value;
        if (i == FASR_MAX_PCR_VALUES || !reader.read(offset, value))
            return FASR_LIST_TOO_BIG;
        if (!isOneSha256(value.HashCount, value.HashAlgorithm))
            return FASR_LIST_HASHES_UNKNOWN;
        const FasrPcrValue found = { value.PcrIndex, hashBytes(value.Hash) };
        manifest.pcrValues.push_back(found);
        offset += sizeof(value);
    }
    return FASR_LIST_COMPLETE;
}

// Reads the header and the size of the manifest, which ends with its signature
static bool readSize(const ByteReader & reader, const UINT32 offset, FasrManifest & manifest)
{
    if (!reader.read(offset, manifest.header) || manifest.header.Signature != FASR_MANIFEST_SIGNATURE)
        return false;
    const UINT64 signatureOffset = (UINT64)offset + manifest.header.SignatureOffset;
    const UINT64 signatureStart = signatureOffset + sizeof(manifest.signatureSize);
    if (manifest.header.SignatureOffset < sizeof(manifest.header)
        || !reader.read(signatureOffset, manifest.signatureSize)
        || !reader.fits(signatureStart, manifest.signatureSize))
        return false;
    manifest.size = (UINT32)(signatureStart + manifest.signatureSize - offset);
    return true;
}

bool readFasrManifest(const UByteArray & data, const UINT32 offset, FasrManifest & manifest)
{
    if (!readSize(ByteReader(data), offset, manifest))
        return false;

    // Everything else is in front of the signature
    const UByteArray contents = data.mid((int)offset, (int)manifest.header.SignatureOffset);
    const ByteReader contentsReader(contents);
    manifest.events.clear();
    manifest.pcrValues.clear();
    manifest.eventsEnd = readEvents(contentsReader, manifest);
    manifest.pcrValuesEnd = readPcrValues(contentsReader, manifest);
    return true;
}

static UString eventTypeName(const UINT32 type)
{
    switch (type) {
        case TCG_EV_NO_ACTION:                  return UString("EV_NO_ACTION");
        case TCG_EV_SEPARATOR:                  return UString("EV_SEPARATOR");
        case TCG_EV_S_CRTM_CONTENTS:            return UString("EV_S_CRTM_CONTENTS");
        case TCG_EV_S_CRTM_VERSION:             return UString("EV_S_CRTM_VERSION");
        case TCG_EV_EFI_PLATFORM_FIRMWARE_BLOB: return UString("EV_EFI_PLATFORM_FIRMWARE_BLOB");
    }
    return usprintf("event type %08Xh", type);
}

// The locality that an event starts PCR0 at, or -1 for all other events
static int startupLocality(const FasrEvent & event)
{
    const char signature[] = "StartupLocality";
    if (event.type != TCG_EV_NO_ACTION || event.data.size() != sizeof(signature) + 1)
        return -1;
    if (memcmp(event.data.constData(), signature, sizeof(signature)) != 0)
        return -1;
    return (UINT8)event.data.at(sizeof(signature));
}

// Events have a string as their data when it names what they measure
static UString eventDataText(const UByteArray & data)
{
    const int length = (int)data.size() - 1;
    bool isString = length > 0 && data.at(length) == 0;
    for (int i = 0; i < length && isString; i++)
        isString = data.at(i) >= ' ' && data.at(i) <= '~';
    if (!isString)
        return usprintf("data %Xh bytes", (UINT32)data.size());
    return uFromLatin1(data.constData(), length);
}

static UString eventText(const FasrEvent & event)
{
    UString text = usprintf("PCR%u, ", event.pcr) + eventTypeName(event.type);
    text += UString(", SHA256: ") + hexBytes(byteString(event.hash)) + UString(", ");
    const int locality = startupLocality(event);
    if (locality >= 0)
        return text + usprintf("StartupLocality %d", locality);
    return text + eventDataText(event.data);
}

// The hash of each event extends its PCR, but those of EV_NO_ACTION events don't. One of these can set the value
// that PCR0 starts with, all others start with zeros
static std::map<UINT32, UByteArray> replayEvents(const std::vector<FasrEvent> & events)
{
    std::map<UINT32, UByteArray> values;
    for (size_t i = 0; i < events.size(); i++) {
        const FasrEvent & event = events[i];
        const int locality = startupLocality(event);
        if (locality >= 0) {
            UByteArray start(SHA256_HASH_SIZE, '\x00');
            start[SHA256_HASH_SIZE - 1] = (char)locality;
            values[event.pcr] = start;
        }
        if (event.type == TCG_EV_NO_ACTION)
            continue;
        if (values.find(event.pcr) == values.end())
            values[event.pcr] = UByteArray(SHA256_HASH_SIZE, '\x00');
        values[event.pcr] = hashOf(TCG_HASH_ALGORITHM_ID_SHA256, values[event.pcr] + event.hash);
    }
    return values;
}

// Those of a list that ends early are none to compare
static bool isComplete(const FasrManifest & manifest)
{
    return manifest.eventsEnd == FASR_LIST_COMPLETE && manifest.pcrValuesEnd == FASR_LIST_COMPLETE;
}

static void reportDamage(ParserContext & context, const FasrManifest & manifest, const UINT32 base,
                         const UModelIndex & item)
{
    const UINT32 event = (UINT32)manifest.events.size();
    const UINT32 value = (UINT32)manifest.pcrValues.size();
    if (manifest.eventsEnd == FASR_LIST_TOO_BIG) {
        context.msgError(FasrMessages::EventTooBig,
                         usprintf("Event %u of the FASR manifest at %Xh doesn't fit in it", event, base), item);
    }
    else if (manifest.eventsEnd == FASR_LIST_HASHES_UNKNOWN) {
        context.msgError(
            FasrMessages::EventHashesUnknown,
            usprintf("Event %u of the FASR manifest at %Xh has hashes other than one SHA-256", event, base), item);
    }
    else if (manifest.pcrValuesEnd == FASR_LIST_TOO_BIG) {
        context.msgError(FasrMessages::PcrValueTooBig,
                         usprintf("PCR value %u of the FASR manifest at %Xh doesn't fit in it", value, base),
                         item);
    }
    else if (manifest.pcrValuesEnd == FASR_LIST_HASHES_UNKNOWN) {
        context.msgError(
            FasrMessages::PcrHashesUnknown,
            usprintf("PCR value %u of the FASR manifest at %Xh has hashes other than one SHA-256", value, base),
            item);
    }
}

// What the events give for each PCR value of the manifest, in the same order
static std::vector<UByteArray> computePcrValues(const FasrManifest & manifest)
{
    const std::map<UINT32, UByteArray> replayed = replayEvents(manifest.events);
    std::vector<UByteArray> computed;
    for (size_t i = 0; i < manifest.pcrValues.size(); i++) {
        const std::map<UINT32, UByteArray>::const_iterator found = replayed.find(manifest.pcrValues[i].pcr);
        if (found != replayed.end())
            computed.push_back(found->second);
        else
            computed.push_back(UByteArray(SHA256_HASH_SIZE, '\x00'));
    }
    return computed;
}

static void addPcrValues(ParserContext & context, const FasrManifest & manifest,
                         const std::vector<UByteArray> & computed, const UModelIndex & item, ItemInfo & text)
{
    for (size_t i = 0; i < manifest.pcrValues.size(); i++) {
        const FasrPcrValue & stored = manifest.pcrValues[i];
        UString line = hexBytes(byteString(stored.value));
        if (computed[i] == stored.value) {
            line += UString(", matches its events");
        }
        else {
            line += UString(", its events give ") + hexBytes(byteString(computed[i]));
            context.msgError(FasrMessages::PcrValueDiffers,
                             usprintf("PCR%u of the FASR manifest at %Xh differs from the value its events give",
                                      stored.pcr, context.model->base(item)),
                             item);
        }
        text.text(("PCR" + std::to_string(stored.pcr) + " (SHA256)").c_str(), line);
    }
}

static UString buildTimeText(const FasrManifest & manifest)
{
    const EFI_TIME time = manifest.header.BuildTime;
    return usprintf("%04u-%02u-%02u %02u:%02u:%02u", time.Year, time.Month, time.Day, time.Hour, time.Minute,
                    time.Second);
}

static UString manifestText(ParserContext & context, const FasrManifest & manifest,
                            const std::vector<UByteArray> & computed, const UModelIndex & item)
{
    ItemInfo text;
    text.hex("Version", manifest.header.Version);
    text.text("Build time", buildTimeText(manifest));
    addPcrValues(context, manifest, computed, item, text);
    for (size_t i = 0; i < manifest.events.size(); i++)
        text.text(("Event " + std::to_string(i)).c_str(), eventText(manifest.events[i]));
    text.hex("Signature size", manifest.signatureSize);
    return usprintf("FASR manifest found at base %Xh\n", context.model->base(item))
        + text.toString()
        + UString("\n");
}

UINT32 fasrManifestSize(RawAreaSearch & search, const UINT32 offset)
{
    FasrManifest manifest;
    if (!readSize(search.reader, offset, manifest) || isBodyOfRawFile(search.reader, offset, manifest.size))
        return 0;
    return manifest.size;
}

// The signature is a PKCS#7 SignedData of everything in front of its size field
static ItemProtection addFasrSignature(ParserContext & context, ItemInfo & info, const UByteArray & data,
                                       const FasrManifest & manifest)
{
    const UINT32 signatureStart = manifest.header.SignatureOffset + (UINT32)sizeof(manifest.signatureSize);
    const UByteArray signature = data.mid((int)signatureStart, (int)manifest.signatureSize);
    const UByteArray signedData = data.left((int)manifest.header.SignatureOffset);
    const Pkcs7Signature result = verifyPkcs7Signature(context, signature, signedData);
    addPkcs7Signer(info, result);
    if (result.notVerified)
        info.notVerified("Signature", result.notVerified);
    else
        info.result("Signature", result.result == IntegrityResults::Valid);
    const ItemProtection protection = { IntegrityMechanisms::FasrSignature,
                                        result.hashAlgorithm,
                                        result.result,
                                        { 0, manifest.header.SignatureOffset },
                                        { manifest.header.SignatureOffset,
                                          manifest.size - manifest.header.SignatureOffset } };
    return protection;
}

USTATUS parseFasrManifest(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                          const UModelIndex & parent)
{
    FasrManifest manifest;
    if (!readFasrManifest(data, 0, manifest))
        return U_INVALID_PARAMETER;
    const std::vector<UByteArray> computed = computePcrValues(manifest);

    ItemInfo info;
    info.hex("Version", manifest.header.Version);
    info.text("Build time", buildTimeText(manifest));
    info.number("Event count", manifest.header.EventCount);
    info.number("PCR count", manifest.header.PcrCount);
    if (!isComplete(manifest)) {
        info.notVerified("PCR values", "the manifest is damaged");
    }
    else if (!computed.empty()) {
        bool isValid = true;
        for (size_t i = 0; i < computed.size(); i++)
            isValid = isValid && computed[i] == manifest.pcrValues[i].value;
        info.result("PCR values", isValid);
    }
    info.hex("Signature size", manifest.signatureSize);
    const ItemProtection protection = addFasrSignature(context, info, data, manifest);

    const int headerSize = (int)sizeof(FASR_MANIFEST_HEADER);
    const UModelIndex item =
        context.model->addItem(localOffset, Types::FasrManifest, 0, UString("FASR manifest"), UString(),
                               info.lines(), data.left(headerSize), data.mid(headerSize), UByteArray(), parent);
    context.addOwnProtection(item, protection);
    if (protection.result == IntegrityResults::Invalid)
        context.msgError(FasrMessages::SignatureInvalid,
                         usprintf("Signature of the FASR manifest at %Xh is invalid", context.model->base(item)),
                         item);
    if (isComplete(manifest)) {
        context.securityInfo += manifestText(context, manifest, computed, item);
        context.verifyLater(ItemLists::FasrManifests, item);
    }
    else {
        reportDamage(context, manifest, context.model->base(item), item);
    }
    return U_SUCCESS;
}

namespace {

struct HashedVolumes {
    std::map<std::string, std::vector<UModelIndex>> byHash;
    bool isComplete; // Or the limit for hashing was reached
};

}

static void hashVolumes(ParserContext & context, const UModelIndex & index, HashedVolumes & volumes)
{
    const TreeModel* model = context.model;
    if (!volumes.isComplete || !model->inImage(index))
        return;
    if (model->type(index) == Types::Volume) {
        volumes.isComplete = context.takeHashingBudget(model->fullSize(index));
        if (!volumes.isComplete)
            return;
        const UByteArray hash = hashOf(TCG_HASH_ALGORITHM_ID_SHA256, model->full(index));
        volumes.byHash[byteString(hash)].push_back(index);
    }
    for (int i = 0; i < model->rowCount(index); i++)
        hashVolumes(context, model->index(i, 0, index), volumes);
}

// An image can have several copies of a volume, and each one that fits is a measured one
static void addMeasuredVolumes(ParserContext & context, const UModelIndex & item,
                               const std::vector<UModelIndex> & volumes)
{
    for (size_t i = 0; i < volumes.size(); i++) {
        context.integrityGroups++;
        context.addIntegrity(item, IntegrityMechanisms::FasrVolumeHash, TCG_HASH_ALGORITHM_ID_SHA256,
                             IntegrityResults::Valid, context.integrityGroups, context.model->base(volumes[i]),
                             context.model->fullSize(volumes[i]));
    }
}

static void findMeasuredVolumes(ParserContext & context, const UModelIndex & item, const HashedVolumes & volumes)
{
    TreeModel* model = context.model;
    FasrManifest manifest;
    if (!readFasrManifest(model->full(item), 0, manifest))
        return;
    bool hasVolumes = false;
    bool isValid = true;
    for (size_t i = 0; i < manifest.events.size(); i++) {
        const FasrEvent & event = manifest.events[i];
        if (event.type != TCG_EV_EFI_PLATFORM_FIRMWARE_BLOB)
            continue;
        hasVolumes = true;
        const std::map<std::string, std::vector<UModelIndex>>::const_iterator found =
            volumes.byHash.find(byteString(event.hash));
        if (found != volumes.byHash.end()) {
            addMeasuredVolumes(context, item, found->second);
            continue;
        }
        isValid = false;
        UINT8 result = IntegrityResults::NotVerified;
        if (volumes.isComplete)
            result = IntegrityResults::Invalid;
        context.addUnplacedHash(item, IntegrityMechanisms::FasrVolumeHash, TCG_HASH_ALGORITHM_ID_SHA256, result);
        if (volumes.isComplete) {
            context.msgWarning(FasrMessages::MeasuredVolumeMissing,
                               usprintf("Event %u of the FASR manifest at %Xh (", (UINT32)i, model->base(item))
                                   + eventDataText(event.data)
                                   + UString(") measures no volume of the image"),
                               item);
        }
    }
    if (!hasVolumes)
        return;
    ItemInfo info;
    if (isValid || volumes.isComplete)
        info.result("Measured volumes", isValid);
    else
        info.notVerified("Measured volumes", "there is too much to hash");
    model->addInfoLine(item, info.lines());
}

void verifyFasrManifests(ParserContext & context)
{
    const std::vector<UModelIndex> & manifests = context.itemsToVerify[ItemLists::FasrManifests];
    if (manifests.empty())
        return;
    HashedVolumes volumes;
    volumes.isComplete = true;
    hashVolumes(context, context.model->index(0, 0), volumes);
    for (size_t i = 0; i < manifests.size() && i < MAX_VERIFIED_ITEMS; i++)
        findMeasuredVolumes(context, manifests[i], volumes);
    context.leaveUnverified(manifests, MAX_VERIFIED_ITEMS, "Measured volumes", "FASR manifests",
                            IntegrityMechanisms::FasrVolumeHash, TCG_HASH_ALGORITHM_ID_SHA256);
}

static bool hasSignature(const ByteReader & reader, const UINT64 offset)
{
    UINT64 signature = 0;
    return reader.read(offset, signature) && signature == FASR_MANIFEST_SIGNATURE;
}

USTATUS showFasrManifests(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                          const UModelIndex & item, ItemInfo & info)
{
    if (!hasSignature(ByteReader(data), localOffset))
        return U_INVALID_PARAMETER;

    // Each manifest is an item, and the one behind the last is only another if it is damaged
    const TreeModel* model = context.model;
    UModelIndex next = item;
    UINT32 nextOffset = localOffset;
    UINT32 count = 0;
    while (next.isValid() && model->type(next) == Types::FasrManifest) {
        count++;
        next = model->index(next.row() + 1, 0, item.parent());
        nextOffset = 0;
    }
    const UByteArray behind = model->full(next);
    if (hasSignature(ByteReader(behind), nextOffset)) {
        context.msgError(FasrMessages::ManifestTooBig,
                         usprintf("FASR manifest at %Xh doesn't fit in its item", model->base(next) + nextOffset),
                         next);
    }
    info.hex("Local offset", localOffset, 8);
    info.number("Manifests", count);
    return U_SUCCESS;
}
