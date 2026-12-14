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

#include "../../bytereader.h"
#include "../../ffs.h"
#include "../../iteminfo.h"
#include "../../parsercontext.h"
#include "../../utility.h"
#include "../../crypto/sha2.h"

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

bool readFasrManifest(const UByteArray & data, const UINT32 offset, FasrManifest & manifest)
{
    const ByteReader reader(data);
    if (!reader.read(offset, manifest.header) || manifest.header.Signature != FASR_MANIFEST_SIGNATURE)
        return false;
    const UINT64 signatureOffset = (UINT64)offset + manifest.header.SignatureOffset;
    const UINT64 signatureStart = signatureOffset + sizeof(manifest.signatureSize);
    if (manifest.header.SignatureOffset < sizeof(manifest.header)
        || !reader.read(signatureOffset, manifest.signatureSize)
        || !reader.fits(signatureStart, manifest.signatureSize))
        return false;
    manifest.size = (UINT32)(signatureStart + manifest.signatureSize - offset);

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

// Whether all events and PCR values could be read. Those of a list that ends early are none to compare
static bool reportDamage(ParserContext & context, const FasrManifest & manifest, const UINT32 base,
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
    return manifest.eventsEnd == FASR_LIST_COMPLETE && manifest.pcrValuesEnd == FASR_LIST_COMPLETE;
}

static void addPcrValues(ParserContext & context, const FasrManifest & manifest, const UINT32 base,
                         const UModelIndex & item, ItemInfo & text)
{
    const std::map<UINT32, UByteArray> replayed = replayEvents(manifest.events);
    for (size_t i = 0; i < manifest.pcrValues.size(); i++) {
        const FasrPcrValue & stored = manifest.pcrValues[i];
        const std::map<UINT32, UByteArray>::const_iterator found = replayed.find(stored.pcr);
        UByteArray computed(SHA256_HASH_SIZE, '\x00');
        if (found != replayed.end())
            computed = found->second;
        UString line = hexBytes(byteString(stored.value));
        if (computed == stored.value) {
            line += UString(", matches its events");
        }
        else {
            line += UString(", its events give ") + hexBytes(byteString(computed));
            context.msgError(FasrMessages::PcrValueDiffers,
                             usprintf("PCR%u of the FASR manifest at %Xh differs from the value its events give",
                                      stored.pcr, base),
                             item);
        }
        text.text(("PCR" + std::to_string(stored.pcr) + " (SHA256)").c_str(), line);
    }
}

static UString manifestText(ParserContext & context, const FasrManifest & manifest, const UINT32 base,
                            const UModelIndex & item)
{
    const EFI_TIME time = manifest.header.BuildTime;
    ItemInfo text;
    text.hex("Version", manifest.header.Version);
    text.text("Build time",
              usprintf("%04u-%02u-%02u %02u:%02u:%02u", time.Year, time.Month, time.Day, time.Hour, time.Minute,
                       time.Second));
    addPcrValues(context, manifest, base, item, text);
    for (size_t i = 0; i < manifest.events.size(); i++)
        text.text(("Event " + std::to_string(i)).c_str(), eventText(manifest.events[i]));
    text.hex("Signature size", manifest.signatureSize);
    return usprintf("FASR manifest found at base %Xh\n", base) + text.toString() + UString("\n");
}

static bool hasSignature(const ByteReader & reader, const UINT64 offset)
{
    UINT64 signature = 0;
    return reader.read(offset, signature) && signature == FASR_MANIFEST_SIGNATURE;
}

USTATUS showFasrManifests(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                          const UModelIndex & item, ItemInfo & info)
{
    const ByteReader reader(data);
    if (!hasSignature(reader, localOffset) || !reader.fits(localOffset, sizeof(FASR_MANIFEST_HEADER)))
        return U_INVALID_PARAMETER;

    UINT32 offset = localOffset;
    UINT32 count = 0;
    while (hasSignature(reader, offset)) {
        const UINT32 base = context.model->base(item) + offset;
        FasrManifest manifest;
        if (!readFasrManifest(data, offset, manifest)) {
            context.msgError(FasrMessages::ManifestTooBig,
                             usprintf("FASR manifest at %Xh doesn't fit in its item", base), item);
            break;
        }
        if (!reportDamage(context, manifest, base, item))
            break;
        context.securityInfo += manifestText(context, manifest, base, item);
        count++;
        offset += manifest.size;
    }
    info.hex("Local offset", localOffset, 8);
    info.number("Manifests", count);
    return U_SUCCESS;
}
