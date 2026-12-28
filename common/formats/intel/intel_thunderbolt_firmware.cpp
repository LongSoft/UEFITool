/* intel_thunderbolt_firmware.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.
 */

#include "intel_thunderbolt_firmware.h"

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

#include "../../bytereader.h"
#include "../../messages.h"
#include "../../parsercontext.h"
#include "../../rawarea.h"
#include "../../records.h"
#include "../../types.h"
#include "../../utility.h"
#include "../controllers/controller_firmware.h"
#include "../formats.h"

static const UINT32 BITS_PER_BYTE = 8;
static const UINT32 THUNDERBOLT_WORD_SIZE = sizeof(UINT32);
static const UINT32 RSA_3072_KEY_SIZE = 0x180;

// The places of the parts that make up the signature, from the start of the firmware
struct SignatureParts {
    INTEL_THUNDERBOLT_SIGNED_HEADER header;
    UINT32 headerOffset;
    UINT32 keyOffset;
    UINT32 signatureOffset;
    UINT32 listOffset; // Of the second list, or 0 if there is none
    UINT32 signedSize;
};

// The names of the controllers by their PCI device ID
static const char* deviceName(const UINT16 id)
{
    static const struct {
        UINT16 id;
        const char* name;
    } devices[] = {
        { 0x0B26, "Goshen Ridge" }, { 0x0D9C, "Hayden Bridge" },  { 0x1136, "Maple Ridge" },
        { 0x1137, "Maple Ridge" },  { 0x1576, "Alpine Ridge" },   { 0x1578, "Alpine Ridge" },
        { 0x15C0, "Alpine Ridge" }, { 0x15D3, "Alpine Ridge C" }, { 0x15DA, "Alpine Ridge C" },
        { 0x15E7, "Titan Ridge" },  { 0x15EA, "Titan Ridge" },    { 0x15EE, "Retimer" },
        { 0x15EF, "Titan Ridge" },  { 0x5786, "Barlow Ridge" },
    };
    for (size_t i = 0; i < sizeof(devices) / sizeof(devices[0]); i++) {
        if (devices[i].id == id)
            return devices[i].name;
    }
    return "";
}

// Whether the label in front of the offset has the name. Spaces and FFh fill it up, in one of several ways
static bool hasLabel(const ByteReader & reader, const UINT64 offset, const char* name)
{
    char label[THUNDERBOLT_LABEL_SIZE];
    if (!reader.read(offset, label))
        return false;
    const size_t length = strlen(name);
    if (memcmp(label, name, length) != 0)
        return false;
    for (size_t i = length; i < sizeof(label); i++) {
        if (label[i] != ' ' && (UINT8)label[i] != ERASED_BYTE)
            return false;
    }
    return true;
}

// Whether a field of the header leads behind the label
static bool leadsToLabel(const ByteReader & reader, const UINT32 firmware, const UINT32 field, const char* name)
{
    return field >= THUNDERBOLT_LABEL_SIZE
        && hasLabel(reader, (UINT64)firmware + field - THUNDERBOLT_LABEL_SIZE, name);
}

// Finds the parts of the signature by their labels, as nothing else tells where they are. The first of each counts
static void findSignatureParts(const ByteReader & reader, const UINT32 firmware, SignatureParts & parts)
{
    for (UINT32 offset = 0; offset < THUNDERBOLT_MAX_SIZE; offset += THUNDERBOLT_LABEL_ALIGNMENT) {
        const UINT64 label = (UINT64)firmware + offset;
        LE_UINT32 start = { };
        if (!reader.read(label, start))
            return;
        const UINT32 counted = offset + THUNDERBOLT_LABEL_SIZE;
        const UINT32 content = counted + THUNDERBOLT_WORD_SIZE; // Behind the count of its words
        // Data can repeat the other labels many times, so the names are compared only where one starts
        UINT32* part = NULL;
        const char* name = "";
        switch (start) {
            case THUNDERBOLT_HEADER_LABEL:
                part = &parts.headerOffset;
                name = "CSS";
                break;
            case THUNDERBOLT_KEY_LABEL:
                part = &parts.keyOffset;
                name = "RSA+EXP";
                break;
            case THUNDERBOLT_SIGNATURE_LABEL:
                part = &parts.signatureOffset;
                name = "SEC DGST";
                break;
            case THUNDERBOLT_LIST_LABEL:
                part = &parts.listOffset;
                name = "skip list";
                break;
            case THUNDERBOLT_LIST_LABEL2:
                part = &parts.listOffset;
                name = "SKIPLIST";
                break;
            default: continue;
        }
        if (*part != 0 || !hasLabel(reader, label, name))
            continue;
        *part = content;
        if (part == &parts.listOffset)
            *part = counted;
    }
}

// Returns false unless all parts of the signature lie in the part that is signed, and that part in the data
static bool findSignature(const ByteReader & reader, const UINT32 firmware, SignatureParts & parts)
{
    parts = SignatureParts();
    findSignatureParts(reader, firmware, parts);
    if (parts.headerOffset == 0 || parts.keyOffset == 0 || parts.signatureOffset == 0)
        return false;
    const INTEL_THUNDERBOLT_SIGNED_HEADER & header = parts.header;
    if (!reader.read((UINT64)firmware + parts.headerOffset, parts.header)
        || header.Type != THUNDERBOLT_SIGNED_TYPE
        || header.VendorId != THUNDERBOLT_SIGNED_VENDOR)
        return false;
    if (header.Size <= header.HeaderSize
        || header.Size - header.HeaderSize > THUNDERBOLT_MAX_SIZE / THUNDERBOLT_WORD_SIZE)
        return false;
    parts.signedSize = (header.Size - header.HeaderSize) * THUNDERBOLT_WORD_SIZE;
    const UINT32 lastPart = std::max(std::max(parts.keyOffset, parts.signatureOffset),
                                     std::max(parts.headerOffset + (UINT32)sizeof(header), parts.listOffset));
    return lastPart < parts.signedSize && reader.fits(firmware, parts.signedSize);
}

UINT32 intelThunderboltFirmwareSize(RawAreaSearch & search, const UINT32 offset)
{
    INTEL_THUNDERBOLT_HEADER header;
    SignatureParts parts;
    if (!search.reader.read(offset, header)
        || !leadsToLabel(search.reader, offset, header.ArcParameters, "ARC PARM")
        || !leadsToLabel(search.reader, offset, header.Drom, "DROM")
        || !findSignature(search.reader, offset, parts))
        return 0;
    return parts.signedSize;
}

// The Castagnoli CRC, with the lowest bit first
static UINT32 crc32c(const UByteArray & data)
{
    const UINT32 polynomial = 0x82F63B78;
    const UINT32 start = 0xFFFFFFFF;
    UINT32 crc = start;
    for (int i = 0; i < (int)data.size(); i++) {
        crc ^= (UINT8)data.at(i);
        for (UINT32 bit = 0; bit < BITS_PER_BYTE; bit++) {
            const bool isSet = (crc & 1) != 0;
            crc >>= 1;
            if (isSet)
                crc ^= polynomial;
        }
    }
    return ~crc;
}

// What an entry of the DROM holds, or nothing if there is none of this kind
static UByteArray dromEntry(const UByteArray & drom, const UINT32 firstEntry, const UINT8 kind)
{
    const ByteReader reader(drom);
    INTEL_THUNDERBOLT_DROM_ENTRY entry;
    for (UINT32 offset = firstEntry; reader.read(offset, entry); offset += entry.Size) {
        if (entry.Size < sizeof(entry) || !reader.fits(offset, entry.Size))
            break;
        if ((entry.Kind & THUNDERBOLT_DROM_ENTRY_PORT) == 0
            && (entry.Kind & THUNDERBOLT_DROM_ENTRY_INDEX_MASK) == kind)
            return drom.mid(offset + sizeof(entry), entry.Size - sizeof(entry));
    }
    return UByteArray();
}

static void addNamed(ItemInfo & info, const char* label, const UINT16 id, const UString & name)
{
    if (name.isEmpty())
        info.hex(label, id, 4);
    else
        info.named(label, id, name, 4);
}

// Shows the board that the DROM describes. Retimers have a label for it too, but other data there, so only one
// with the right checksum is shown. The checksum of the unit's number is wrong in updates, as they leave it out
static void describeBoard(const UByteArray & firmware, const UINT32 offset, ItemInfo & info)
{
    INTEL_THUNDERBOLT_DROM header;
    if (!ByteReader(firmware).read(offset, header))
        return;
    const UINT32 dataOffset = offsetof(INTEL_THUNDERBOLT_DROM, Revision);
    const UINT32 size = dataOffset + (header.DataSize & THUNDERBOLT_DROM_SIZE_MASK);
    const UByteArray drom = firmware.mid(offset, size);
    if ((UINT32)drom.size() != size || crc32c(drom.mid(dataOffset)) != header.DataCrc32c)
        return;
    UINT32 firstEntry = sizeof(header) + sizeof(INTEL_THUNDERBOLT_DROM_BOARD);
    UByteArray numbers = drom.mid(sizeof(header), sizeof(INTEL_THUNDERBOLT_DROM_BOARD));
    if (header.Revision == THUNDERBOLT_DROM_USB4_REVISION) {
        firstEntry = sizeof(header);
        const UByteArray product = dromEntry(drom, firstEntry, THUNDERBOLT_DROM_PRODUCT);
        numbers =
            product.mid(offsetof(INTEL_THUNDERBOLT_DROM_PRODUCT, Board), sizeof(INTEL_THUNDERBOLT_DROM_BOARD));
    }
    const UByteArray vendorText = dromEntry(drom, firstEntry, THUNDERBOLT_DROM_VENDOR_NAME);
    const UByteArray modelText = dromEntry(drom, firstEntry, THUNDERBOLT_DROM_MODEL_NAME);
    const UString vendor = fieldText(vendorText.constData(), vendorText.size());
    const UString model = fieldText(modelText.constData(), modelText.size());
    INTEL_THUNDERBOLT_DROM_BOARD board;
    if (ByteReader(numbers).read(0, board)) {
        addNamed(info, "Board vendor", board.VendorId, vendor);
        addNamed(info, "Board model", board.ModelId, model);
        return;
    }
    if (!vendor.isEmpty())
        info.text("Board vendor", vendor);
    if (!model.isEmpty())
        info.text("Board model", model);
}

static void addDate(ItemInfo & info, const UINT32 date)
{
    const UINT16 year = (UINT16)(date >> 16);
    const UINT8 month = (UINT8)(date >> 8);
    const UINT8 day = (UINT8)date;
    const UINT16 firstYear = 0x2000;
    const UINT16 lastYear = 0x2099;
    if (isBcdDate(day, month, year, firstYear, lastYear))
        info.text("Signature date", usprintf("%04X-%02X-%02X", year, month, day));
    else
        info.hex("Signature date", date, 8);
}

// Reads the places of a list that the signature leaves out. Returns false if one isn't in the signed part
static bool readPlaces(const ByteReader & reader, const UINT32 offset, const UINT32 count, const UINT32 signedSize,
                       std::vector<ItemRange> & places)
{
    for (UINT32 i = 0; i < count; i++) {
        LE_UINT32 entry = { };
        if (!reader.read((UINT64)offset + (UINT64)i * sizeof(entry), entry))
            return false;
        const ItemRange place = { entry & THUNDERBOLT_PLACE_OFFSET_MASK, entry >> THUNDERBOLT_PLACE_SIZE_SHIFT };
        if ((UINT64)place.offset + place.size > signedSize)
            return false;
        if (place.size != 0)
            places.push_back(place);
    }
    return true;
}

static bool readBothLists(const ByteReader & reader, const SignatureParts & parts, std::vector<ItemRange> & places)
{
    const UINT32 count = parts.header.PlaceCount;
    const UINT32 list = parts.headerOffset + (UINT32)offsetof(INTEL_THUNDERBOLT_SIGNED_HEADER, Places);
    if (count > THUNDERBOLT_FIRST_PLACES || !readPlaces(reader, list, count, parts.signedSize, places))
        return false;
    if (parts.listOffset == 0)
        return true;
    LE_UINT32 secondCount = { };
    return reader.read(parts.listOffset, secondCount)
        && secondCount <= THUNDERBOLT_MAX_LIST_PLACES
        && readPlaces(reader, parts.listOffset + (UINT32)sizeof(secondCount), secondCount, parts.signedSize,
                      places);
}

static bool startsEarlier(const ItemRange & first, const ItemRange & second)
{
    return first.offset < second.offset;
}

// What the signature covers: what lies between the places in the signed part, and the header, which is in one of
// the places, but is hashed in front of the rest
static std::vector<ItemRange> coveredRanges(std::vector<ItemRange> places, const SignatureParts & parts)
{
    const UINT32 signedSize = parts.signedSize;
    const bool hasPlaces = !places.empty();
    std::sort(places.begin(), places.end(), startsEarlier);
    const ItemRange end = { signedSize, 0 };
    places.push_back(end);
    std::vector<ItemRange> covered;
    UINT32 start = 0;
    for (size_t i = 0; i < places.size(); i++) {
        if (places[i].offset > start) {
            const ItemRange range = { start, places[i].offset - start };
            covered.push_back(range);
        }
        start = std::max(start, places[i].offset + places[i].size);
    }
    if (hasPlaces) {
        const ItemRange header = { parts.headerOffset, (UINT32)sizeof(parts.header) };
        covered.push_back(header);
        std::sort(covered.begin(), covered.end(), startsEarlier);
    }
    return covered;
}

// The key and the signature, both with the lowest byte first, or empty ones for a kind of key that isn't known
struct KeyAndSignature {
    std::string key;
    std::string signature;
    UINT16 algorithm;
};

static KeyAndSignature readKey(const UByteArray & firmware, const SignatureParts & parts)
{
    const ByteReader reader(firmware);
    KeyAndSignature found = { std::string(), std::string(), TCG_HASH_ALGORITHM_ID_SHA256 };
    UINT32 size = RSA_2048_KEY_SIZE;
    if (parts.header.KeySize == RSA_3072_KEY_SIZE / THUNDERBOLT_WORD_SIZE) {
        size = RSA_3072_KEY_SIZE;
        found.algorithm = TCG_HASH_ALGORITHM_ID_SHA384;
    }
    LE_UINT32 exponent = { };
    if (parts.header.KeySize != size / THUNDERBOLT_WORD_SIZE
        || !reader.read((UINT64)parts.keyOffset + size, exponent)
        || exponent != CONTROLLER_RSA_EXPONENT
        || !reader.fits(parts.signatureOffset, size))
        return found;
    found.key = byteString(firmware.mid(parts.keyOffset, size));
    found.signature = byteString(firmware.mid(parts.signatureOffset, size));
    return found;
}

// Verifies the signature with the key next to it, which tells that nothing was changed, but not who made the
// firmware. It covers the header and then the signed part, with zeros in the places of both lists
static bool isSignatureValid(const UByteArray & firmware, const SignatureParts & parts,
                             const std::vector<ItemRange> & places, const KeyAndSignature & signedBy)
{
    UByteArray data = firmware.left(parts.signedSize);
    for (size_t i = 0; i < places.size(); i++)
        std::fill_n(data.data() + places[i].offset, places[i].size, '\0');
    const UByteArray header = firmware.mid(parts.headerOffset, sizeof(parts.header));
    return controllerSignatureValid(signedBy.key, signedBy.signature, header + data);
}

// Records what the signature covers, in all of its ranges, and where it lies itself
static void addSignatureRecords(ParserContext & context, const UModelIndex & index,
                                const std::vector<ItemRange> & covered, const UINT16 algorithm, const UINT8 result,
                                const ItemRange & own)
{
    if (!index.isValid() || !context.model->inImage(index))
        return;
    const UINT32 base = context.model->base(index);
    context.integrityGroups++;
    for (size_t i = 0; i < covered.size(); i++)
        context.addIntegrity(index, IntegrityMechanisms::ControllerSignature, algorithm, result,
                             context.integrityGroups, base + covered[i].offset, covered[i].size);
    context.addSignatureBlock(index, base + own.offset, base + own.offset + own.size);
}

USTATUS parseIntelThunderboltFirmware(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                                      const UModelIndex & parent)
{
    const ByteReader reader(data);
    INTEL_THUNDERBOLT_HEADER header;
    SignatureParts parts;
    if (!reader.read(0, header) || !findSignature(reader, 0, parts))
        return U_INVALID_PARAMETER;
    ControllerFirmwareInfo item("Intel Thunderbolt controller firmware", Types::ThunderboltFirmware,
                                Subtypes::IntelControllerFirmware);
    item.headerSize = sizeof(header);
    const UString name(deviceName(header.DeviceId));
    const UString version = usprintf("%X.%02X", header.VersionMajor, header.VersionMinor);
    item.text = version;
    if (!name.isEmpty())
        item.text = name + UString(" ") + version;
    addNamed(item.info, "Device ID", header.DeviceId, name);
    item.info.text("Version", version);
    item.info.yesNo("Host controller", (header.Kind & THUNDERBOLT_KIND_HOST) != 0);
    item.info.size("Flash size", THUNDERBOLT_FLASH_SIZE_UNIT << (header.FlashSize & THUNDERBOLT_FLASH_SIZE_MASK));
    describeBoard(data, header.Drom, item.info);
    addDate(item.info, parts.header.Date);

    std::vector<ItemRange> places;
    const bool listsValid = readBothLists(reader, parts, places);
    if (!listsValid)
        places.clear();
    const KeyAndSignature signedBy = readKey(data, parts);
    UINT8 result = IntegrityResults::NotVerified;
    if (signedBy.key.empty()) {
        item.results.notVerified("Signature", "the kind of its key is unknown");
    }
    else {
        const bool valid = listsValid && isSignatureValid(data, parts, places, signedBy);
        result = integrityResultOf(valid);
        item.results.result("Signature", valid);
        item.addKey("RSA public key", signedBy.key);
        item.addKey("RSA signature", signedBy.signature);
        if (!valid)
            item.addError(ControllerMessages::ThunderboltSignatureInvalid, "signature is invalid");
    }

    const UModelIndex index = addControllerFirmware(context, data, localOffset, parent, item);
    const ItemRange own = { parts.signatureOffset, (UINT32)signedBy.signature.size() };
    addSignatureRecords(context, index, coveredRanges(places, parts), signedBy.algorithm, result, own);
    // The firmware of the USB-C controller can lie in it
    (void)parseRawArea(context, index);
    return U_SUCCESS;
}
