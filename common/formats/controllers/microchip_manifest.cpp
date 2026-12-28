/* microchip_manifest.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of the directory and the manifest for a Microchip controller, called through the table of formats.
 */

#include "microchip_manifest.h"

#include <algorithm>
#include <string>
#include <utility>
#include <vector>

#include "../../bytereader.h"
#include "../../crypto/rsa.h"
#include "../../iteminfo.h"
#include "../../parsercontext.h"
#include "../../records.h"
#include "../../types.h"
#include "../../utility.h"
#include "../formats.h"
#include "../intel/intel_fit.h"
#include "controller_firmware.h"

UINT32 controllerDirectorySize(RawAreaSearch & search, const UINT32 offset)
{
    const ByteReader & reader = search.reader;
    const UINT32 size =
        sizeof(CONTROLLER_DIRECTORY_HEADER) + CONTROLLER_DIRECTORY_ENTRIES * sizeof(CONTROLLER_DIRECTORY_ENTRY);
    CONTROLLER_DIRECTORY_HEADER header;
    if (!reader.read(offset, header)
        || header.Signature != CONTROLLER_DIRECTORY_SIGNATURE
        || bigEndian32(header.Version) != CONTROLLER_DIRECTORY_VERSION)
        return 0;
    for (UINT32 i = 0; i < CONTROLLER_DIRECTORY_ENTRIES; i++) {
        CONTROLLER_DIRECTORY_ENTRY entry;
        if (!reader.read((UINT64)offset + sizeof(header) + i * sizeof(entry), entry)
            || bigEndian32(entry.Offset) < size
            || bigEndian32(entry.Size) == 0)
            return 0;
    }
    return size;
}

USTATUS parseControllerDirectory(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                                 const UModelIndex & parent)
{
    TreeModel* model = context.model;
    const ByteReader reader(data);
    CONTROLLER_DIRECTORY_HEADER header;
    if (!reader.read(0, header))
        return U_INVALID_PARAMETER;

    ItemInfo info;
    info.number("Entries", CONTROLLER_DIRECTORY_ENTRIES);
    info.text(
        "Firmware version",
        usprintf("%X.%X", bigEndian32(header.FirmwareMajorVersion), bigEndian32(header.FirmwareMinorVersion)));
    const UModelIndex index = model->addItem(
        localOffset, Types::ControllerDirectory, Subtypes::MicrochipControllerTable, UString("NFHM directory"),
        UString(), info.toString(), data.left(sizeof(header)), data.mid(sizeof(header)), UByteArray(), parent);
    // The location of an entry tells what it leads to
    static const char* const names[CONTROLLER_DIRECTORY_ENTRIES] = { "Main firmware", "Backup firmware",
                                                                     "Manifest" };
    for (UINT32 i = 0; i < CONTROLLER_DIRECTORY_ENTRIES; i++) {
        const UINT32 offset = sizeof(header) + i * sizeof(CONTROLLER_DIRECTORY_ENTRY);
        CONTROLLER_DIRECTORY_ENTRY entry;
        if (!reader.read(offset, entry))
            break;
        ItemInfo entryInfo;
        entryInfo.hex("Data offset", bigEndian32(entry.Offset));
        entryInfo.size("Data size", bigEndian32(entry.Size));
        entryInfo.hex("PFR header offset", bigEndian32(entry.PfrHeaderOffset));
        entryInfo.size("PFR header size", bigEndian32(entry.PfrHeaderSize));
        model->addItem(offset, Types::ControllerDirectoryEntry, Subtypes::MicrochipControllerTable,
                       UString(names[i]), UString(), entryInfo.toString(), data.mid(offset, sizeof(entry)),
                       UByteArray(), UByteArray(), index);
    }
    return U_SUCCESS;
}

struct ControllerRangeList {
    CONTROLLER_RANGE_LIST_HEADER header;
    std::vector<std::pair<UINT32, UINT32>> ranges; // The first and the last byte of each
    UINT32 headerSize;                             // With the ranges
    UINT32 size;                                   // With the key
};

// Reads the list at an offset in a manifest of the given start and size
static bool readControllerRangeList(const ByteReader & reader, const UINT32 manifest, const UINT32 manifestSize,
                                    const UINT32 offset, ControllerRangeList & list)
{
    if (!reader.read((UINT64)manifest + offset, list.header)
        || list.header.Marker != CONTROLLER_RANGE_LIST_MARKER
        || list.header.RangeCount == 0)
        return false;
    const UINT32 count = list.header.RangeCount;
    const UINT32 end = CONTROLLER_RANGE_LIST_END_OFFSET + list.header.End;
    list.headerSize = sizeof(list.header) + 2 * count * sizeof(UINT32);
    if (end < offset + list.headerSize || end > manifestSize)
        return false;
    list.size = end - offset;
    list.ranges.clear();
    for (UINT32 i = 0; i < count; i++) {
        const UINT64 place = (UINT64)manifest + offset + sizeof(list.header) + i * sizeof(UINT32);
        std::pair<UINT32, UINT32> range;
        if (!reader.read(place, range.first) || !reader.read(place + count * sizeof(UINT32), range.second))
            return false;
        list.ranges.push_back(range);
    }
    return true;
}

UINT32 controllerManifestSize(RawAreaSearch & search, const UINT32 offset)
{
    const ByteReader & reader = search.reader;
    CONTROLLER_MANIFEST_HEADER header;
    if (!reader.read(offset, header) || header.Signature != CONTROLLER_MANIFEST_SIGNATURE)
        return 0;
    if (header.Size <= sizeof(header) || header.Size > CONTROLLER_MANIFEST_MAX_SIZE)
        return 0;
    if (!reader.fits(offset, header.Size))
        return 0;
    ControllerRangeList list;
    UINT32 end = sizeof(header);
    while (end < header.Size) {
        if (!readControllerRangeList(reader, offset, header.Size, end, list))
            return 0;
        end += list.size;
    }
    return header.Size;
}

// How the signature of a list is made
static UString controllerSignatureMethod(const UINT8 method)
{
    const UINT8 kind = method & CONTROLLER_SIGNATURE_KIND;
    if (kind == CONTROLLER_SIGNATURE_NONE)
        return UString("none");
    UString text = kind == CONTROLLER_SIGNATURE_RSA ? "RSA" : "unknown";
    text += (method & CONTROLLER_SIGNATURE_HASH) == 0 ? ", SHA-256" : ", unknown hash";
    text += (method & CONTROLLER_SIGNATURE_PADDING) == 0 ? ", PKCS#1" : ", unknown padding";
    return text;
}

USTATUS parseControllerManifest(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                                const UModelIndex & parent)
{
    TreeModel* model = context.model;
    const ByteReader reader(data);
    const UINT32 headerSize = sizeof(CONTROLLER_MANIFEST_HEADER);
    CONTROLLER_MANIFEST_HEADER header;
    if (!reader.read(0, header))
        return U_INVALID_PARAMETER;
    std::vector<ControllerRangeList> lists;
    for (UINT32 offset = headerSize; offset < (UINT32)data.size(); offset += lists.back().size) {
        ControllerRangeList list;
        if (!readControllerRangeList(reader, 0, (UINT32)data.size(), offset, list))
            return U_INVALID_PARAMETER;
        lists.push_back(list);
    }

    ItemInfo info;
    info.hex("Revision", header.Revision);
    info.number("Range lists", lists.size());
    const UModelIndex index = model->addItem(
        localOffset, Types::ControllerManifest, Subtypes::MicrochipControllerTable, UString("OPFN manifest"),
        UString(), info.toString(), data.left(headerSize), data.mid(headerSize), UByteArray(), parent);
    UINT32 offset = headerSize;
    for (size_t i = 0; i < lists.size(); i++) {
        const ControllerRangeList & list = lists[i];
        ItemInfo listInfo;
        listInfo.number("Ranges", list.ranges.size());
        for (size_t j = 0; j < list.ranges.size(); j++) {
            const std::string label = "Range " + std::to_string(j + 1);
            listInfo.range(label.c_str(), list.ranges[j].first, list.ranges[j].second);
        }
        listInfo.named("Signature method", list.header.SignatureMethod,
                       controllerSignatureMethod(list.header.SignatureMethod), 2);
        listInfo.range("Signature location", list.header.SignatureStart, list.header.SignatureEnd);
        model->addItem(offset, Types::ControllerRangeList, Subtypes::MicrochipControllerTable,
                       UString("Flash ranges"), UString(), listInfo.toString(), data.mid(offset, list.headerSize),
                       data.mid(offset + list.headerSize, list.size - list.headerSize), UByteArray(), index);
        offset += list.size;
    }
    if (model->inImage(index))
        context.verifyLater(ItemLists::ControllerManifests, index);
    return U_SUCCESS;
}

static bool isDigit(const char c)
{
    return c >= '0' && c <= '9';
}

UINT32 controllerBiosVersionSize(RawAreaSearch & search, const UINT32 offset)
{
    const ByteReader & reader = search.reader;
    CONTROLLER_BIOS_VERSION_HEADER header;
    if (!reader.read(offset, header)
        || header.Signature != CONTROLLER_BIOS_VERSION_SIGNATURE
        || !reader.fits(offset, CONTROLLER_BIOS_VERSION_PAGE_SIZE))
        return 0;
    size_t length = 0;
    while (length < sizeof(header.Version) && header.Version[length] > ' ' && header.Version[length] <= '~')
        length++;
    if (length == 0 || length == sizeof(header.Version) || header.Version[length] != 0)
        return 0;
    const size_t digits = sizeof(header.BuildTime) - 1;
    for (size_t i = 0; i < digits; i++) {
        if (!isDigit(header.BuildTime[i]))
            return 0;
    }
    return header.BuildTime[digits] == 0 ? CONTROLLER_BIOS_VERSION_PAGE_SIZE : 0;
}

USTATUS parseControllerBiosVersion(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                                   const UModelIndex & parent)
{
    const ByteReader reader(data);
    CONTROLLER_BIOS_VERSION_HEADER header;
    if (!reader.read(0, header))
        return U_INVALID_PARAMETER;

    const UString version(header.Version);
    ItemInfo info;
    info.text("BIOS version", version);
    const char* rollback = header.Version + CONTROLLER_ROLLBACK_VERSION_DOT;
    const bool hasRollback = version.length() == sizeof(header.Version) - 1 && rollback[0] == '.';
    if (hasRollback && isDigit(rollback[1]) && isDigit(rollback[2]))
        info.number("Rollback version", (UINT32)std::stoul(std::string(rollback + 1, 2)));
    const std::string time(header.BuildTime);
    const std::string shownTime = time.substr(0, 2) + ":" + time.substr(2, 2) + ":" + time.substr(4, 2);
    info.text("Build time", UString(shownTime.c_str()));
    context.model->addItem(localOffset, Types::ControllerBiosVersion, Subtypes::MicrochipControllerTable,
                           UString("SGVI BIOS version"), version, info.toString(), data.left(sizeof(header)),
                           data.mid(sizeof(header)), UByteArray(), parent);
    return U_SUCCESS;
}

// The modulus of an RSA-2048 key in the form of PKCS#1, whose exponent is 65537, or an empty string for others
static std::string rsaModulus(const UByteArray & key)
{
    static const char start[] = "\x30\x82\x01\x0A\x02\x82\x01\x01\x00";
    static const char end[] = "\x02\x03\x01\x00\x01";
    const std::string bytes(key.constData(), key.size());
    const size_t startSize = sizeof(start) - 1;
    const size_t endSize = sizeof(end) - 1;
    const size_t modulusSize = 0x100;
    if (bytes.size() != startSize + modulusSize + endSize
        || bytes.compare(0, startSize, start, startSize) != 0
        || bytes.compare(startSize + modulusSize, endSize, end, endSize) != 0)
        return std::string();
    return bytes.substr(startSize, modulusSize);
}

// Where the flash starts in the opened image, which the ranges count from
struct ControllerFlash {
    INT64 start;         // Negative when the image lacks the first bytes of the flash
    const char* unknown; // Why the start isn't known, or NULL
};

// A flash descriptor lies at the start of the flash. Without one, the flash ends at 4 GB, and the ranges reach up
// to its end, so they tell its size
static ControllerFlash findControllerFlash(const ParserContext & context, const UModelIndex & item,
                                           const std::vector<ControllerRangeList> & lists)
{
    ControllerFlash flash = { 0, NULL };
    const UModelIndex image = context.model->findParentOfType(item, Types::Image);
    if (image.isValid() && context.model->subtype(image) == Subtypes::IntelImage) {
        flash.start = context.model->base(image);
        return flash;
    }
    UINT64 size = 0;
    for (size_t i = 0; i < lists.size(); i++) {
        for (size_t j = 0; j < lists[i].ranges.size(); j++)
            size = std::max(size, (UINT64)lists[i].ranges[j].second + 1);
    }
    if (context.imageState.addressDiff >= 0x100000000ULL)
        flash.unknown = "the flash start isn't known";
    else if ((size & (size - 1)) != 0)
        flash.unknown = "the flash size isn't known";
    else
        flash.start = 0x100000000LL - (INT64)size - (INT64)context.imageState.addressDiff;
    return flash;
}

// Finds the bytes from first to last of the flash in the opened image
static bool findInImage(const ParserContext & context, const ControllerFlash & flash, const UINT32 first,
                        const UINT32 last, UINT32 & offset, UINT32 & size)
{
    const INT64 start = flash.start + first;
    const INT64 end = flash.start + last + 1;
    if (first > last || start < 0 || end > (INT64)context.openedImage.size())
        return false;
    offset = (UINT32)start;
    size = (UINT32)(end - start);
    return true;
}

// The signature covers the bytes of all ranges in the order of the list. Returns why it can't be verified, or
// NULL with the result in valid
static const char* verifyControllerRanges(ParserContext & context, const UModelIndex & item,
                                          const ControllerRangeList & list, const ControllerFlash & flash,
                                          bool & valid)
{
    const UByteArray key = context.model->body(item);
    if (key.isEmpty())
        return "the list has no key";
    const std::string modulus = rsaModulus(key);
    if (modulus.empty())
        return "the key can't be read";
    context.securityInfo += UString("RSA public key:") + hexBytes(modulus, true) + UString("\n");

    UINT64 total = 0;
    for (size_t i = 0; i < list.ranges.size(); i++) {
        if (list.ranges[i].first > list.ranges[i].second)
            return "a range is empty";
        total += (UINT64)list.ranges[i].second - list.ranges[i].first + 1;
    }
    if (flash.unknown != NULL)
        return flash.unknown;
    std::vector<std::pair<UINT32, UINT32>> places; // The offset and the size of each range in the image
    for (size_t i = 0; i < list.ranges.size(); i++) {
        std::pair<UINT32, UINT32> place;
        if (!findInImage(context, flash, list.ranges[i].first, list.ranges[i].second, place.first, place.second))
            return "the image doesn't hold a range";
        places.push_back(place);
    }
    UINT32 signatureOffset = 0;
    UINT32 signatureSize = 0;
    if (!findInImage(context, flash, list.header.SignatureStart, list.header.SignatureEnd, signatureOffset,
                     signatureSize))
        return "the image doesn't hold it";
    if (signatureSize != modulus.size())
        return "its size doesn't fit the key";

    if (!context.mayHashJoined(total))
        return "there is too much to hash";
    UByteArray data;
    for (size_t i = 0; i < places.size(); i++)
        data += context.openedImage.mid(places[i].first, places[i].second);
    const std::string signature(context.openedImage.constData() + signatureOffset, signatureSize);
    const auto result = rsa_check_signature(
        reinterpret_cast<const UINT8*>(modulus.data()), (UINT32)modulus.size(), CONTROLLER_RSA_EXPONENT,
        reinterpret_cast<const UINT8*>(signature.data()), signatureSize, TCG_SIGNATURE_SCHEME_ID_RSASSA,
        TCG_HASH_ALGORITHM_ID_SHA256, reinterpret_cast<const UINT8*>(data.constData()), (UINT32)data.size());
    valid = result == RSA_SIGNATURE_VALID;
    const UINT8 integrity = integrityResultOf(valid);
    context.integrityGroups++;
    for (size_t i = 0; i < places.size(); i++)
        context.addIntegrity(item, IntegrityMechanisms::ControllerRanges, TCG_HASH_ALGORITHM_ID_SHA256, integrity,
                             context.integrityGroups, places[i].first, places[i].second);
    context.securityInfo += UString("RSA signature:") + hexBytes(signature, true) + UString("\n");
    if (!valid)
        context.msgError(MicrochipMessages::RangeSignatureInvalid,
                         UString("The signature of the flash ranges in the OPFN manifest is invalid"), item);
    return NULL;
}

void verifyControllerManifests(ParserContext & context, const UModelIndex &)
{
    TreeModel* model = context.model;
    const std::vector<UModelIndex> & manifests = context.itemsToVerify[ItemLists::ControllerManifests];
    context.leaveUnverified(manifests, MAX_VERIFIED_CONTROLLER_MANIFESTS, "Flash ranges", "OPFN manifests",
                            IntegrityMechanisms::ControllerRanges, TCG_HASH_ALGORITHM_ID_SHA256);
    for (size_t i = 0; i < manifests.size() && i < MAX_VERIFIED_CONTROLLER_MANIFESTS; i++) {
        const UModelIndex & manifest = manifests[i];
        const UByteArray data = model->header(manifest) + model->body(manifest);
        const ByteReader reader(data);
        std::vector<ControllerRangeList> lists((size_t)model->rowCount(manifest));
        UINT32 offset = sizeof(CONTROLLER_MANIFEST_HEADER);
        for (size_t j = 0; j < lists.size(); j++) {
            if (!readControllerRangeList(reader, 0, (UINT32)data.size(), offset, lists[j]))
                return;
            offset += lists[j].size;
        }
        const ControllerFlash flash = findControllerFlash(context, manifest, lists);
        context.securityInfo += usprintf("OPFN manifest found at base %Xh\n", model->base(manifest));
        for (size_t j = 0; j < lists.size(); j++) {
            const UModelIndex item = model->index((int)j, 0, manifest);
            ItemInfo ranges;
            for (size_t k = 0; k < lists[j].ranges.size(); k++)
                ranges.range("Flash range", lists[j].ranges[k].first, lists[j].ranges[k].second);
            context.securityInfo += ranges.toString();

            bool valid = false;
            const char* reason = verifyControllerRanges(context, item, lists[j], flash, valid);
            ItemInfo signature;
            if (reason != NULL)
                signature.notVerified("Signature", reason);
            else
                signature.result("Signature", valid);
            context.securityInfo += signature.toString();

            ItemInfo info;
            if (!rsaModulus(model->body(item)).empty())
                info.text("Key", UString("RSA, 2048 bits"));
            else if (model->hasEmptyBody(item))
                info.text("Key", UString("none"));
            else
                info.text("Key", UString("unknown"));
            info.add(signature);
            model->addInfo(item, info.toString());
        }
        context.securityInfo += UString("\n");
    }
}
