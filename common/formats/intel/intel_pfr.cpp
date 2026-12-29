/* intel_pfr.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of the signed blocks of Intel's platform firmware resilience (PFR), and the checks of their signatures
 and of the flash ranges that the manifests in them describe.
 */

#include "intel_pfr.h"

#include <algorithm>
#include <cstring>
#include <map>
#include <string>
#include <vector>

#include "../../bytereader.h"
#include "../../crypto/ecdsa.h"
#include "../../crypto/sha2.h"
#include "../../iteminfo.h"
#include "../../parsercontext.h"
#include "../../rawarea.h"
#include "../../records.h"
#include "../../types.h"
#include "../../utility.h"
#include "../formats.h"
#include "intel_fit.h"
#include "intel_pfr_update.h"

// A range of the flash, with the hash that a manifest has of it. Most ranges of the platform's manifest have none
struct PfrRange {
    PFR_RANGE_DEFINITION definition;
    UINT16 algorithm; // Of the hash, or 0 without one
    std::vector<UINT8> hash;
};

// Returns the size of the range's definition with its hashes, or 0 when there is none
static UINT32 readPfrRange(const ByteReader & reader, const UINT32 offset, PfrRange & range)
{
    range.algorithm = 0;
    range.hash.clear();
    if (!reader.read(offset, range.definition) || range.definition.Type != PFR_DEFINITION_RANGE)
        return 0;
    UINT32 size = sizeof(range.definition);
    // With both hashes, the longer one comes last
    if (range.definition.HashTypes & PFR_RANGE_HASH_SHA256) {
        range.algorithm = TCG_HASH_ALGORITHM_ID_SHA256;
        if (!reader.readArray((UINT64)offset + size, SHA256_HASH_SIZE, range.hash))
            return 0;
        size += SHA256_HASH_SIZE;
    }
    if (range.definition.HashTypes & PFR_RANGE_HASH_SHA384) {
        range.algorithm = TCG_HASH_ALGORITHM_ID_SHA384;
        if (!reader.readArray((UINT64)offset + size, SHA384_HASH_SIZE, range.hash))
            return 0;
        size += SHA384_HASH_SIZE;
    }
    return size;
}

static ItemInfo pfrRangeInfo(const PfrRange & range)
{
    ItemInfo info;
    info.hex("Range offset", range.definition.Start);
    info.size("Range size", range.definition.End - range.definition.Start);
    info.bits("Protection", range.definition.Protection,
              { "read", "write", "recovery 1", "recovery 2", "recovery 3" }, 2);
    const UString hash = hexBytes(std::string(range.hash.begin(), range.hash.end()));
    if (range.algorithm == TCG_HASH_ALGORITHM_ID_SHA256)
        info.text("SHA-256 hash", hash);
    else if (range.algorithm == TCG_HASH_ALGORITHM_ID_SHA384)
        info.text("SHA-384 hash", hash);
    return info;
}

static ItemInfo pfrSmbusRuleInfo(const PFR_SMBUS_RULE & rule)
{
    const std::string commands(reinterpret_cast<const char*>(rule.Commands), sizeof(rule.Commands));
    const std::string allCommands(sizeof(rule.Commands), '\xFF');
    ItemInfo info;
    info.number("Bus", rule.Bus);
    info.number("Rule", rule.Rule);
    info.hex("Device address", rule.DeviceAddress);
    if (commands == allCommands)
        info.text("Allowed commands", UString("all"));
    else
        info.text("Allowed commands", hexBytes(commands));
    return info;
}

static ItemInfo pfrVolumeCapabilitiesInfo(const PFR_VOLUME_CAPABILITIES & capabilities)
{
    ItemInfo info;
    info.number("Revision", capabilities.Revision);
    info.hex("Package version", capabilities.PackageVersion);
    info.hex("Layout ID", capabilities.LayoutId);
    info.bits("Update action", capabilities.UpdateAction, { "reboot" });
    return info;
}

// What the item of a definition shows. Returns the size of the definition, or 0 when its type isn't known
static UINT32 describePfrDefinition(const ByteReader & reader, const UINT32 offset, UString & name,
                                    ItemInfo & info)
{
    PfrRange range;
    PFR_SMBUS_RULE rule;
    PFR_VOLUME_ADDRESS volume;
    PFR_VOLUME_CAPABILITIES capabilities;
    PFR_ATTESTATION_ADDRESS attestation;
    const UINT32 rangeSize = readPfrRange(reader, offset, range);
    if (rangeSize != 0) {
        name = UString("Flash range");
        info = pfrRangeInfo(range);
        return rangeSize;
    }
    if (reader.read(offset, rule) && rule.Type == PFR_DEFINITION_SMBUS_RULE) {
        name = UString("SMBus rule");
        info = pfrSmbusRuleInfo(rule);
        return sizeof(rule);
    }
    if (reader.read(offset, volume) && volume.Type == PFR_DEFINITION_VOLUME_ADDRESS) {
        name = UString("Firmware volume manifest address");
        info.hex("Volume type", volume.VolumeType);
        info.hex("Manifest offset", volume.Address);
        return sizeof(volume);
    }
    if (reader.read(offset, capabilities)
        && capabilities.Type == PFR_DEFINITION_VOLUME_CAPABILITIES
        && capabilities.Size == sizeof(capabilities)) {
        name = UString("Firmware volume capabilities");
        info = pfrVolumeCapabilitiesInfo(capabilities);
        return sizeof(capabilities);
    }
    if (reader.read(offset, attestation) && attestation.Type == PFR_DEFINITION_ATTESTATION_ADDRESS) {
        name = UString("Attestation firmware manifest address");
        info.hex("Device address", attestation.DeviceAddress);
        info.hex("Manifest offset", attestation.Address);
        info.size("Manifest size", attestation.Size);
        return sizeof(attestation);
    }
    return 0;
}

// The size of a number on the curve of a key, or 0 for a curve that isn't known
static UINT32 pfrNumberSize(const PFR_KEY & key)
{
    if (key.Curve == PFR_CURVE_P256)
        return ECDSA_P256_SIZE;
    if (key.Curve == PFR_CURVE_P384)
        return ECDSA_P384_SIZE;
    return 0;
}

// The two numbers of a key or a signature, which take the first bytes of their fields
static std::string pfrNumbers(const UINT8* first, const UINT8* second, const UINT32 size)
{
    return std::string(reinterpret_cast<const char*>(first), size)
        + std::string(reinterpret_cast<const char*>(second), size);
}

static bool pfrSignatureValid(const PFR_KEY & key, const PFR_SIGNATURE & signature, const UByteArray & data)
{
    const UINT32 size = pfrNumberSize(key);
    const std::string publicKey = pfrNumbers(key.X, key.Y, size);
    const std::string numbers = pfrNumbers(signature.R, signature.S, size);
    UINT8 hash[SHA384_HASH_SIZE];
    UINT32 hashSize = SHA384_HASH_SIZE;
    if (size == ECDSA_P256_SIZE) {
        hashSize = SHA256_HASH_SIZE;
        sha256(data.constData(), (size_t)data.size(), hash);
    }
    else {
        sha384(data.constData(), (size_t)data.size(), hash);
    }
    const auto result = ecdsa_check_signature(size, reinterpret_cast<const UINT8*>(publicKey.data()),
                                              reinterpret_cast<const UINT8*>(numbers.data()), hash, hashSize);
    return result == ECDSA_SIGNATURE_VALID;
}

UINT32 pfrBlockSize(RawAreaSearch & search, const UINT32 offset)
{
    const ByteReader & reader = search.reader;
    PFR_BLOCK_HEADER blockHeader;
    UINT32 keysSignature = 0;
    if (!reader.read(offset, blockHeader) || !reader.read((UINT64)offset + PFR_BLOCK_KEYS_OFFSET, keysSignature))
        return 0;
    if (blockHeader.Signature != PFR_BLOCK_SIGNATURE || keysSignature != PFR_BLOCK_KEYS_SIGNATURE)
        return 0;
    if (blockHeader.ContentSize == 0
        || !reader.fits(offset, (UINT64)PFR_BLOCK_CONTENT_OFFSET + blockHeader.ContentSize))
        return 0;
    return PFR_BLOCK_CONTENT_OFFSET + blockHeader.ContentSize;
}

static const char pfrReportRequest[] = "This can be something new, please report it together with this image at "
                                       "https://github.com/LongSoft/UEFITool/issues";

// The definitions of a manifest, each an item
static void parsePfrManifest(ParserContext & context, const UModelIndex & index)
{
    TreeModel* model = context.model;
    const UByteArray body = model->body(index);
    const ByteReader reader(body);
    const UINT32 headerSize = model->headerSize(index);
    UINT32 offset = 0;
    UINT32 rangeCount = 0;
    for (UINT32 i = 0; i < MAX_PFR_DEFINITIONS; i++) {
        UString name;
        ItemInfo info;
        const UINT32 size = describePfrDefinition(reader, offset, name, info);
        if (size == 0)
            break;
        if (body.at(offset) == PFR_DEFINITION_RANGE)
            rangeCount++;
        model->addItem(headerSize + offset, Types::PfrBlockEntry, Subtypes::DefinitionPfrBlockEntry, name,
                       UString(), info.toString(), body.mid(offset, size), UByteArray(), UByteArray(), index);
        offset += size;
    }
    ItemInfo count;
    count.number("Range count", rangeCount);
    model->addInfoLine(index, count.toString());

    const UByteArray rest = body.mid(offset);
    if (rest.isEmpty())
        return;
    const UModelIndex padding = addPadding(model, headerSize + offset, rest, index);
    // A definition has to be known to find the next one behind it
    if (!isUniformByte(rest, PFR_DEFINITIONS_END))
        context.msgError(PfrMessages::DefinitionUnreadable,
                         usprintf("Definition of type %Xh in the Intel PFR manifest can't be read, the rest of "
                                  "the manifest is left out. ",
                                  (UINT8)rest.at(0))
                             + UString(pfrReportRequest),
                         padding);
}

// The types of ASN.1 values in the data for a certificate
static const UINT8 ASN1_BOOLEAN = 0x01;
static const UINT8 ASN1_OCTET_STRING = 0x04;
static const UINT8 ASN1_SEQUENCE = 0x30;
// Set in the size of a value when its other bits have the number of bytes that hold the size
static const UINT8 ASN1_LONG_SIZE = 0x80;
// The data for a certificate is far smaller than 64 KB, so two bytes hold any size
static const UINT32 ASN1_MAX_SIZE_BYTES = 2;

// Reads the tag and the size of an ASN.1 value, and moves the offset to its data
static bool readAsn1Value(const ByteReader & reader, UINT32 & offset, UINT8 & tag, UINT32 & size)
{
    UINT8 sizeByte = 0;
    if (!reader.read(offset, tag) || !reader.read((UINT64)offset + 1, sizeByte))
        return false;
    offset += 2;
    size = sizeByte;
    if (sizeByte & ASN1_LONG_SIZE) {
        const UINT32 count = sizeByte & ~ASN1_LONG_SIZE;
        if (count == 0 || count > ASN1_MAX_SIZE_BYTES)
            return false;
        size = 0;
        for (UINT32 i = 0; i < count; i++) {
            UINT8 byte = 0;
            if (!reader.read(offset, byte))
                return false;
            offset++;
            size = size << 8 | byte;
        }
    }
    return reader.fits(offset, size);
}

// The fields of TCG's DICE extension
static const UINT8 DICE_VENDOR = 0x80;
static const UINT8 DICE_MODEL = 0x81;
static const UINT8 DICE_VERSION = 0x82;
static const UINT8 DICE_SVN = 0x83;
static const UINT8 DICE_FIRMWARE_HASHES = 0xA6;

// What TCG's DICE certificates say about a device: its vendor, model and version, and the hash of its firmware.
// Returns no lines for data that is anything else
static ItemInfo deviceCertificateInfo(const UByteArray & data)
{
    static const char extensionId[] = "\x06\x06\x67\x81\x05\x05\x04\x01";
    static const char sha384Id[] = "\x06\x09\x60\x86\x48\x01\x65\x03\x04\x02\x02";
    const UINT32 extensionIdSize = sizeof(extensionId) - 1;
    const UINT32 sha384IdSize = sizeof(sha384Id) - 1;
    const ItemInfo nothing;
    if (data.left(extensionIdSize) != UByteArray(extensionId, extensionIdSize))
        return nothing;

    // The extension can say whether it is critical, then come a string of bytes and two sequences around the
    // fields
    const ByteReader reader(data);
    UINT32 offset = extensionIdSize;
    UINT8 tag = 0;
    UINT32 size = 0;
    if (!readAsn1Value(reader, offset, tag, size))
        return nothing;
    if (tag == ASN1_BOOLEAN) {
        offset += size;
        if (!readAsn1Value(reader, offset, tag, size))
            return nothing;
    }
    if (tag != ASN1_OCTET_STRING || !readAsn1Value(reader, offset, tag, size))
        return nothing;
    if (tag != ASN1_SEQUENCE || !readAsn1Value(reader, offset, tag, size))
        return nothing;
    if (tag != ASN1_SEQUENCE)
        return nothing;

    // The hash comes last in its field, behind the sequence with the algorithm and the tag and size of its own
    const UINT32 hashOffset = 2 + sha384IdSize + 2;
    ItemInfo info;
    const UINT32 end = offset + size;
    while (offset < end) {
        if (!readAsn1Value(reader, offset, tag, size))
            return nothing;
        const UByteArray value = data.mid(offset, size);
        const std::string bytes(value.constData(), (size_t)value.size());
        const UString text = visibleAsciiOrHex(reinterpret_cast<const UINT8*>(bytes.data()), size);
        if (tag == DICE_VENDOR)
            info.text("Vendor", text);
        else if (tag == DICE_MODEL)
            info.text("Model", text);
        else if (tag == DICE_VERSION)
            info.text("Version", text);
        else if (tag == DICE_SVN && size == 1)
            info.number("Firmware SVN", (UINT8)bytes[0]);
        else if (tag == DICE_FIRMWARE_HASHES
                 && size == hashOffset + SHA384_HASH_SIZE
                 && bytes.compare(2, sha384IdSize, sha384Id, sha384IdSize) == 0)
            info.text("Firmware SHA-384 hash", hexBytes(bytes.substr(hashOffset)));
        offset += size;
    }
    return info;
}

// Returns the size of the measurement with all its values, or 0 when there is none
static UINT32 readPfrMeasurement(const ByteReader & reader, const UINT32 offset, PFR_MEASUREMENT & measurement)
{
    if (!reader.read(offset, measurement) || measurement.ValueCount == 0 || measurement.ValueSize == 0)
        return 0;
    const UINT32 size = (UINT32)sizeof(measurement) + (UINT32)measurement.ValueCount * measurement.ValueSize;
    return reader.fits(offset, size) ? size : 0;
}

// The size of everything in front of the measurements, or 0 for a manifest whose fields or measurements don't fit.
// Only the size a 384-bit key takes is known
static UINT32 pfrAttestationHeaderSize(const UByteArray & content)
{
    const ByteReader reader(content);
    PFR_ATTESTATION_MANIFEST manifest;
    UINT8 count = 0;
    if (!reader.read(0, manifest) || manifest.Curve != PFR_CURVE_P384)
        return 0;
    const UINT32 countOffset = (UINT32)sizeof(manifest) + manifest.CertificateSize;
    if (!reader.read(countOffset, count) || count == 0)
        return 0;
    const UINT32 headerSize = countOffset + (UINT32)sizeof(UINT32);
    UINT32 offset = headerSize;
    for (UINT32 i = 0; i < count; i++) {
        PFR_MEASUREMENT measurement;
        const UINT32 size = readPfrMeasurement(reader, offset, measurement);
        if (size == 0)
            return 0;
        offset += size;
    }
    return headerSize;
}

static ItemInfo pfrAttestationInfo(const UByteArray & content, const UINT32 headerSize)
{
    static const char* const connections[] = { "SMBus", "PCIe", "USB", "KCS", "serial", "I3C" };
    const UINT32 connectionCount = sizeof(connections) / sizeof(connections[0]);
    const ByteReader reader(content);
    PFR_ATTESTATION_MANIFEST manifest = { };
    UINT8 count = 0;
    (void)reader.read(0, manifest);
    (void)reader.read(headerSize - (UINT32)sizeof(UINT32), count);
    UString connection("unknown");
    if (manifest.Connection != 0 && manifest.Connection <= connectionCount)
        connection = UString(connections[manifest.Connection - 1]);

    ItemInfo info;
    info.number("Bus", manifest.Bus);
    info.hex("Device address", manifest.DeviceAddress);
    info.named("Connection", manifest.Connection, connection);
    info.text("Key curve", UString("P-384"));
    info.add(deviceCertificateInfo(content.mid(sizeof(manifest), manifest.CertificateSize)));
    info.number("Measurement count", count);
    return info;
}

// The measurements of an attestation manifest, each an item
static void parsePfrMeasurements(TreeModel* model, const UModelIndex & index, const UINT32 count)
{
    static const char* const kinds[] = { "Immutable ROM",          "Mutable firmware",
                                         "Hardware configuration", "Firmware configuration",
                                         "Measurement manifest",   "Device mode",
                                         "Firmware version",       "Firmware SVN" };
    const UINT32 kindCount = sizeof(kinds) / sizeof(kinds[0]);
    const UByteArray body = model->body(index);
    const ByteReader reader(body);
    const UINT32 headerSize = model->headerSize(index);
    UINT32 offset = 0;
    for (UINT32 i = 0; i < count; i++) {
        PFR_MEASUREMENT measurement;
        const UINT32 size = readPfrMeasurement(reader, offset, measurement);
        if (size == 0)
            break;
        const UINT8 kind = measurement.Kind & ~PFR_MEASUREMENT_RAW_DATA;
        const bool isRawData = (measurement.Kind & PFR_MEASUREMENT_RAW_DATA) != 0;
        const char* valueKind = isRawData ? "raw data" : "hash";
        const char* name = kind < kindCount ? kinds[kind] : "Unknown measurement";

        ItemInfo info;
        info.hex("Index", measurement.Index);
        info.named("Kind", measurement.Kind, UString(valueKind));
        info.size("Value size", measurement.ValueSize);
        for (UINT32 j = 0; j < measurement.ValueCount; j++) {
            const UINT32 valueOffset = offset + sizeof(measurement) + j * measurement.ValueSize;
            const UByteArray value = body.mid(valueOffset, measurement.ValueSize);
            if (measurement.ValueSize <= MAX_PFR_SHOWN_VALUE_SIZE)
                info.text("Value", hexBytes(std::string(value.constData(), (size_t)value.size())));
            else
                info.add(deviceCertificateInfo(value));
        }
        model->addItem(headerSize + offset, Types::PfrBlockEntry, Subtypes::MeasurementPfrBlockEntry,
                       UString(name), UString(), info.toString(), body.mid(offset, sizeof(measurement)),
                       body.mid(offset + sizeof(measurement), size - sizeof(measurement)), UByteArray(), index);
        offset += size;
    }
    if (offset < (UINT32)body.size())
        addPadding(model, headerSize + offset, body.mid(offset), index);
}

// The result for a content hash, which is left zero when the block doesn't use it
enum PfrHashResult {
    PfrHashNotSet,
    PfrHashValid,
    PfrHashInvalid,
};

static PfrHashResult pfrContentHashResult(const UINT8* stored, const UINT8* computed, const UINT32 size)
{
    if ((UINT32)std::count(stored, stored + size, 0) == size)
        return PfrHashNotSet;
    return memcmp(stored, computed, size) == 0 ? PfrHashValid : PfrHashInvalid;
}

static void addPfrHashLine(ItemInfo & info, const char* label, const PfrHashResult result)
{
    if (result == PfrHashNotSet)
        info.text(label, UString("not set"));
    else
        info.result(label, result == PfrHashValid);
}

static void recordPfrContentHash(ParserContext & context, const UModelIndex & item, const PfrHashResult result,
                                 const UINT16 algorithm, const ItemRange & own)
{
    if (result == PfrHashNotSet)
        return;
    const ItemProtection protection = { IntegrityMechanisms::PfrContentHash,
                                        algorithm,
                                        integrityResultOf(result == PfrHashValid),
                                        { PFR_BLOCK_CONTENT_OFFSET,
                                          context.model->fullSize(item) - PFR_BLOCK_CONTENT_OFFSET },
                                        own };
    context.addOwnProtection(item, protection);
}

// What the type alone tells, which the two manifests of the chipset's flash share
static UINT8 pfrBlockSubtype(const UINT32 contentType)
{
    switch (contentType) {
        case PFR_CONTENT_CONTROLLER_CAPSULE:   return Subtypes::ControllerCapsulePfrBlock;
        case PFR_CONTENT_PCH_UPDATE_CAPSULE:   return Subtypes::UpdateCapsulePfrBlock;
        case PFR_CONTENT_BMC_MANIFEST:         return Subtypes::BmcManifestPfrBlock;
        case PFR_CONTENT_BMC_UPDATE_CAPSULE:   return Subtypes::BmcCapsulePfrBlock;
        case PFR_CONTENT_ATTESTATION_MANIFEST: return Subtypes::AttestationManifestPfrBlock;
        default:                               return Subtypes::UnknownPfrBlock;
    }
}

USTATUS parsePfrBlock(ParserContext & context, const UByteArray & block, const UINT32 localOffset,
                      const UModelIndex & parent)
{
    TreeModel* model = context.model;
    const ByteReader reader(block);
    PFR_BLOCK_HEADER blockHeader;
    if (!reader.read(0, blockHeader) || block.size() <= PFR_BLOCK_CONTENT_OFFSET)
        return U_INVALID_PARAMETER;

    // Other types hold other firmware
    const UByteArray content = block.mid(PFR_BLOCK_CONTENT_OFFSET);
    PFR_MANIFEST_HEADER manifest = { };
    (void)ByteReader(content).read(0, manifest);
    const bool chipsetManifest = blockHeader.ContentType == PFR_CONTENT_PCH_MANIFEST;
    const bool platformManifest = chipsetManifest && manifest.Signature == PFR_PLATFORM_MANIFEST_SIGNATURE;
    const bool volumeManifest = chipsetManifest && manifest.Signature == PFR_VOLUME_MANIFEST_SIGNATURE;
    UINT8 subtype = pfrBlockSubtype(blockHeader.ContentType);
    if (platformManifest)
        subtype = Subtypes::PlatformManifestPfrBlock;
    else if (volumeManifest)
        subtype = Subtypes::VolumeManifestPfrBlock;

    UINT8 hash256[sizeof(blockHeader.Sha256)];
    UINT8 hash384[sizeof(blockHeader.Sha384)];
    sha256(content.constData(), content.size(), hash256);
    sha384(content.constData(), content.size(), hash384);
    const PfrHashResult result256 = pfrContentHashResult(blockHeader.Sha256, hash256, sizeof(hash256));
    const PfrHashResult result384 = pfrContentHashResult(blockHeader.Sha384, hash384, sizeof(hash384));
    const bool isManifest = platformManifest || volumeManifest;
    UINT32 attestationSize = 0;
    if (subtype == Subtypes::AttestationManifestPfrBlock)
        attestationSize = pfrAttestationHeaderSize(content);

    // Get info
    ItemInfo info;
    if (subtype != Subtypes::UnknownPfrBlock)
        info.text("Content", itemSubtypeToUString(Types::PfrBlock, subtype));
    info.hex("Content type", blockHeader.ContentType);
    addPfrHashLine(info, "Content SHA-256 hash", result256);
    addPfrHashLine(info, "Content SHA-384 hash", result384);
    if (isManifest) {
        info.number("SVN", manifest.Svn);
        info.text("Revision", usprintf("%u.%u", manifest.MajorRevision, manifest.MinorRevision));
    }
    if (volumeManifest)
        info.hex("Volume type", manifest.VolumeType);
    if (attestationSize != 0)
        info.add(pfrAttestationInfo(content, attestationSize));

    // Add tree item
    UINT32 headerSize = PFR_BLOCK_CONTENT_OFFSET + attestationSize;
    if (isManifest)
        headerSize = PFR_BLOCK_CONTENT_OFFSET + (UINT32)sizeof(manifest);
    const UModelIndex index =
        model->addItem(localOffset, Types::PfrBlock, subtype, UString("Intel PFR block"), UString(),
                       info.toString(), block.left(headerSize), block.mid(headerSize), UByteArray(), parent);
    const ItemRange own256 = { offsetof(PFR_BLOCK_HEADER, Sha256), sizeof(blockHeader.Sha256) };
    const ItemRange own384 = { offsetof(PFR_BLOCK_HEADER, Sha384), sizeof(blockHeader.Sha384) };
    recordPfrContentHash(context, index, result256, TCG_HASH_ALGORITHM_ID_SHA256, own256);
    recordPfrContentHash(context, index, result384, TCG_HASH_ALGORITHM_ID_SHA384, own384);
    if (result256 == PfrHashNotSet && result384 == PfrHashNotSet)
        context.msgError(PfrMessages::ContentHashMissing, UString("Intel PFR block has no content hash"), index);
    if (result256 == PfrHashInvalid || result384 == PfrHashInvalid)
        context.msgError(PfrMessages::ContentHashInvalid,
                         UString("Content hash of the Intel PFR block is invalid"), index);
    if (subtype == Subtypes::AttestationManifestPfrBlock && attestationSize == 0)
        context.msgError(PfrMessages::AttestationManifestUnreadable,
                         UString("Intel PFR attestation manifest can't be read. ") + UString(pfrReportRequest),
                         index);
    if (model->inImage(index))
        context.verifyLater(ItemLists::IntelPfrBlocks, index);

    // A capsule leaves out some pages of the flash, so without the maps of the pages, what looks like a volume in
    // it isn't a whole one
    const bool isCapsule = subtype == Subtypes::UpdateCapsulePfrBlock;
    if (isCapsule && !pfrUpdateHasPages(context, content)) {
        context.msgError(
            PfrMessages::UpdatePagesUnreadable,
            UString("Pages of the Intel PFR update capsule can't be read. ") + UString(pfrReportRequest), index);
        return U_SUCCESS;
    }
    if (isManifest)
        parsePfrManifest(context, index);
    else if (attestationSize != 0)
        parsePfrMeasurements(model, index, (UINT8)content.at(attestationSize - sizeof(UINT32)));
    else
        (void)parseRawArea(context, index);
    return U_SUCCESS;
}

// All blocks of an image can hold the same keys, so a block only names the first one that holds its key
static UString pfrKeyText(const UString & label, const std::string & numbers, const UINT32 blockBase,
                          std::vector<std::pair<UString, UINT32>> & shownKeys)
{
    const UString text = label + hexBytes(numbers, true) + UString("\n");
    for (size_t i = 0; i < shownKeys.size(); i++) {
        if (shownKeys[i].first == text)
            return label + usprintf(" same as in the block at base %Xh\n", shownKeys[i].second);
    }
    shownKeys.push_back(std::make_pair(text, blockBase));
    return text;
}

// Returns false when the keys aren't stored in the known way
static bool readPfrKeys(const UByteArray & header, PFR_BLOCK_KEYS & keys)
{
    if (!ByteReader(header).read(PFR_BLOCK_KEYS_OFFSET, keys))
        return false;
    const bool knownTags = keys.RootKey.Tag == PFR_ROOT_KEY_TAG
        && keys.SigningKey.Tag == PFR_SIGNING_KEY_TAG
        && keys.HeaderTag == PFR_HEADER_SIGNATURE_TAG;
    return knownTags && pfrNumberSize(keys.RootKey) != 0 && pfrNumberSize(keys.SigningKey) != 0;
}

static UINT16 pfrHashAlgorithm(const PFR_KEY & key)
{
    if (pfrNumberSize(key) == ECDSA_P256_SIZE)
        return TCG_HASH_ALGORITHM_ID_SHA256;
    return TCG_HASH_ALGORITHM_ID_SHA384;
}

// The root key lies in front of the key it signs. Nothing in the block signs it, its hash is in the platform
static void recordPfrSignatures(ParserContext & context, const UModelIndex & item, const PFR_BLOCK_KEYS & keys,
                                const bool keyValid, const bool headerValid)
{
    const UINT32 signedKey =
        PFR_BLOCK_KEYS_OFFSET + offsetof(PFR_BLOCK_KEYS, SigningKey) + offsetof(PFR_KEY, Curve);
    const UINT32 keySignature = PFR_BLOCK_KEYS_OFFSET + offsetof(PFR_BLOCK_KEYS, SigningKeySignature);
    const UINT32 headerSignature = PFR_BLOCK_KEYS_OFFSET + offsetof(PFR_BLOCK_KEYS, HeaderTag);
    const UINT32 keysEnd = PFR_BLOCK_KEYS_OFFSET + sizeof(PFR_BLOCK_KEYS);
    const ItemProtection ofKey = { IntegrityMechanisms::PfrSignature,
                                   pfrHashAlgorithm(keys.RootKey),
                                   integrityResultOf(keyValid),
                                   { signedKey, keySignature - signedKey },
                                   { keySignature, headerSignature - keySignature } };
    context.addOwnProtection(item, ofKey);
    const UINT32 base = context.model->base(item);
    context.addSignatureBlock(item, base + PFR_BLOCK_KEYS_OFFSET, base + signedKey);
    const ItemProtection ofHeader = { IntegrityMechanisms::PfrSignature,
                                      pfrHashAlgorithm(keys.SigningKey),
                                      integrityResultOf(headerValid),
                                      { 0, sizeof(PFR_BLOCK_HEADER) },
                                      { headerSignature, keysEnd - headerSignature } };
    context.addOwnProtection(item, ofHeader);
}

// The root key signs the signing key, which signs the header with the hash of the content
static void verifyPfrSignatures(ParserContext & context, const UModelIndex & item,
                                std::vector<std::pair<UString, UINT32>> & shownKeys)
{
    TreeModel* model = context.model;
    const UByteArray header = model->header(item);
    PFR_BLOCK_KEYS keys;
    if (!readPfrKeys(header, keys)) {
        ItemInfo result;
        result.notVerified("Signature", "how the keys are stored isn't known");
        model->addInfoLine(item, result.toString());
        context.securityInfo += result.toString();
        return;
    }

    const UINT32 keyOffset = PFR_BLOCK_KEYS_OFFSET + offsetof(PFR_BLOCK_KEYS, SigningKey);
    const bool keyValid = pfrSignatureValid(
        keys.RootKey, keys.SigningKeySignature,
        header.mid(keyOffset + offsetof(PFR_KEY, Curve), sizeof(PFR_KEY) - offsetof(PFR_KEY, Curve)));
    const bool headerValid =
        pfrSignatureValid(keys.SigningKey, keys.HeaderSignature, header.left(sizeof(PFR_BLOCK_HEADER)));
    recordPfrSignatures(context, item, keys, keyValid, headerValid);
    if (!keyValid)
        context.untrustedSignatures.push_back(std::make_pair(item, (UINT8)IntegrityResults::Valid));
    const UINT32 rootSize = pfrNumberSize(keys.RootKey);
    const UINT32 signingSize = pfrNumberSize(keys.SigningKey);
    const UINT32 base = model->base(item);
    context.securityInfo += pfrKeyText(usprintf("ECDSA P-%u root key:", rootSize * 8),
                                       pfrNumbers(keys.RootKey.X, keys.RootKey.Y, rootSize), base, shownKeys);
    context.securityInfo +=
        pfrKeyText(usprintf("ECDSA P-%u signing key %Xh:", signingSize * 8, keys.SigningKey.KeyId),
                   pfrNumbers(keys.SigningKey.X, keys.SigningKey.Y, signingSize), base, shownKeys);
    context.securityInfo +=
        pfrKeyText(UString("Signing key signature:"),
                   pfrNumbers(keys.SigningKeySignature.R, keys.SigningKeySignature.S, rootSize), base, shownKeys);
    ItemInfo keyResult;
    keyResult.result("Signing key signature", keyValid);
    ItemInfo headerResult;
    headerResult.result("Header signature", headerValid);
    const std::string headerSignature = pfrNumbers(keys.HeaderSignature.R, keys.HeaderSignature.S, signingSize);
    context.securityInfo += keyResult.toString();
    context.securityInfo += UString("Stored header signature:") + hexBytes(headerSignature, true) + UString("\n");
    context.securityInfo += headerResult.toString();
    ItemInfo result;
    result.result("Signature", keyValid && headerValid);
    model->addInfoLine(item, result.toString());
    if (!keyValid)
        context.msgError(PfrMessages::SigningKeySignatureInvalid,
                         UString("Signature of the signing key in the Intel PFR block is invalid"), item);
    if (!headerValid)
        context.msgError(PfrMessages::HeaderSignatureInvalid,
                         UString("Signature of the Intel PFR block header is invalid"), item);
}

// A controller that verifies the blocks has the SHA-256 hash of the root key built into its firmware, at no fixed
// location. So a hash that is there tells that the two belong together, and one that isn't tells nothing
static UString pfrRootKeyLocation(ParserContext & context, const PFR_KEY & key)
{
    const TreeModel* model = context.model;
    const std::string numbers = pfrNumbers(key.X, key.Y, sizeof(key.X));
    UINT8 hash[SHA256_HASH_SIZE];
    sha256(numbers.data(), numbers.size(), hash);
    const std::string hashBytes(reinterpret_cast<const char*>(hash), sizeof(hash));
    const std::vector<UModelIndex> & firmware = context.itemsToVerify[ItemLists::ControllerFirmware];
    for (size_t i = 0; i < firmware.size(); i++) {
        const UByteArray body = model->body(firmware[i]);
        if (!context.takeHashingBudget((UINT64)body.size()))
            break;
        if (std::string(body.constData(), (size_t)body.size()).find(hashBytes) != std::string::npos)
            return usprintf("Root key hash: found in the controller firmware at %Xh\n", model->base(firmware[i]));
    }
    return UString();
}

// Where the flash starts in the opened image, which the ranges count from
struct PfrFlashStart {
    bool known;
    INT64 offset; // Negative when the image lacks the first bytes of the flash
};

// The manifests in an update capsule aren't at the places that they have in the flash
static bool isInPfrCapsule(const TreeModel* model, const UModelIndex & block)
{
    return model->findParentOfType(block, Types::PfrBlock).isValid();
}

// The platform's manifest names the places of the volume manifests in the flash, so the ones in the image tell
// where the flash starts. Nothing is known when there are none, or when they don't agree
static PfrFlashStart findPfrFlashStart(const TreeModel* model, const std::vector<UModelIndex> & blocks)
{
    std::multimap<UINT16, UINT32> volumeManifests; // Their offsets in the image, by the type of the volume
    const size_t count = std::min(blocks.size(), (size_t)MAX_VERIFIED_PFR_BLOCKS);
    for (size_t i = 0; i < count; i++) {
        const UByteArray header = model->header(blocks[i]);
        PFR_MANIFEST_HEADER manifest;
        if (model->subtype(blocks[i]) == Subtypes::VolumeManifestPfrBlock
            && !isInPfrCapsule(model, blocks[i])
            && ByteReader(header).read(PFR_BLOCK_CONTENT_OFFSET, manifest))
            volumeManifests.insert(std::make_pair((UINT16)manifest.VolumeType, model->base(blocks[i])));
    }

    PfrFlashStart start = { };
    for (size_t i = 0; i < count; i++) {
        if (model->subtype(blocks[i]) != Subtypes::PlatformManifestPfrBlock || isInPfrCapsule(model, blocks[i]))
            continue;
        for (int j = 0; j < model->rowCount(blocks[i]); j++) {
            const UByteArray definition = model->header(model->index(j, 0, blocks[i]));
            PFR_VOLUME_ADDRESS place;
            if (!ByteReader(definition).read(0, place) || place.Type != PFR_DEFINITION_VOLUME_ADDRESS)
                continue;
            // The map takes a reference, and the field of a packed structure can lie at an odd address
            const UINT16 volumeType = place.VolumeType;
            const auto found = volumeManifests.equal_range(volumeType);
            for (auto manifest = found.first; manifest != found.second; ++manifest) {
                const INT64 offset = (INT64)manifest->second - (INT64)place.Address;
                if (start.known && offset != start.offset)
                    return PfrFlashStart();
                start.known = true;
                start.offset = offset;
            }
        }
    }
    return start;
}

// Results for the ranges of one or more manifests
struct PfrRangeResults {
    UINT32 hashes;
    UINT32 verified;
    UINT32 invalid;
    bool flashStartKnown;
    bool tooMuchToHash;
};

static const char* pfrUnverifiedReason(const PfrRangeResults & results)
{
    if (!results.flashStartKnown)
        return "the flash start isn't known";
    return results.tooMuchToHash ? "there is too much to hash" : "the image doesn't hold them";
}

// What the update capsule around a manifest writes to the flash
struct PfrUpdatedFlash {
    UModelIndex pages; // The item in the capsule, invalid for a manifest outside of one
    UByteArray pagesHeader;
    UByteArray bytes; // Empty if the pages aren't put together
};

static UModelIndex pfrUpdatePagesOf(const TreeModel* model, const UModelIndex & block)
{
    const UModelIndex capsule = model->findParentOfType(block, Types::PfrBlock);
    if (!capsule.isValid() || model->subtype(capsule) != Subtypes::UpdateCapsulePfrBlock)
        return UModelIndex();
    // They come last
    for (int i = model->rowCount(capsule) - 1; i >= 0; i--) {
        const UModelIndex child = model->index(i, 0, capsule);
        if (model->type(child) == Types::PfrBlockEntry
            && model->subtype(child) == Subtypes::UpdatePagesPfrBlockEntry)
            return child;
    }
    return UModelIndex();
}

// The ranges are places in the flash. A flash descriptor lies at the start of it, and without one the manifests
// have to tell where that is. The ranges of a manifest in an update capsule lie in the flash that it writes
static PfrRangeResults verifyPfrRanges(ParserContext & context, const UModelIndex & item, PfrFlashStart flashStart,
                                       const PfrUpdatedFlash & update)
{
    TreeModel* model = context.model;
    const bool isUpdate = update.pages.isValid();
    const UByteArray & flash = isUpdate ? update.bytes : context.openedImage;
    const UModelIndex image = model->findParentOfType(item, Types::Image);
    if (isUpdate) {
        flashStart.known = true;
        flashStart.offset = 0;
    }
    else if (image.isValid() && model->subtype(image) == Subtypes::IntelImage) {
        flashStart.known = true;
        flashStart.offset = model->base(image);
    }
    PfrRangeResults results = { };
    results.flashStartKnown = flashStart.known;
    for (int i = 0; i < model->rowCount(item); i++) {
        const UModelIndex child = model->index(i, 0, item);
        const UByteArray bytes = model->header(child);
        PfrRange range;
        if (readPfrRange(ByteReader(bytes), 0, range) == 0)
            continue;
        const PFR_RANGE_DEFINITION & definition = range.definition;
        context.securityInfo += usprintf("Flash range: %08Xh-%08Xh Protection: %02Xh\n", definition.Start,
                                         definition.End, definition.Protection);
        if (range.algorithm == 0)
            continue;
        results.hashes++;
        const std::string stored(range.hash.begin(), range.hash.end());
        context.securityInfo += UString("Hash: ") + hexBytes(stored) + UString("\n");

        const INT64 offset = flashStart.offset + definition.Start;
        const UINT64 size = (UINT64)definition.End - definition.Start;
        const char* reason = NULL; // Why the hash can't be verified
        if (!flashStart.known)
            reason = "the flash start isn't known";
        else if (definition.Start >= definition.End)
            reason = "the range is empty";
        else if (isUpdate && flash.isEmpty())
            reason = "the pages aren't put together";
        else if (isUpdate && !pfrUpdateHasRange(update.pagesHeader, definition.Start, definition.End))
            reason = "the update leaves out a part of it";
        else if (offset < 0 || (UINT64)offset + size > (UINT64)flash.size())
            reason = "the image doesn't hold the range";
        else if (!context.takeHashingBudget(size)) {
            reason = "there is too much to hash";
            results.tooMuchToHash = true;
        }
        if (reason != NULL) {
            ItemInfo line;
            line.notVerified("Hash", reason);
            model->addInfoLine(child, line.toString());
            context.securityInfo += line.toString();
            continue;
        }

        const char* data = flash.constData() + (size_t)offset;
        UINT8 hash[SHA384_HASH_SIZE];
        if (range.algorithm == TCG_HASH_ALGORITHM_ID_SHA256)
            sha256(data, (size_t)size, hash);
        else
            sha384(data, (size_t)size, hash);
        const bool valid = memcmp(hash, stored.data(), stored.size()) == 0;
        results.verified++;
        if (!valid)
            results.invalid++;

        // The flash that an update writes isn't a part of the opened image, so its ranges cover nothing there
        if (!isUpdate) {
            context.integrityGroups++;
            context.addIntegrity(item, IntegrityMechanisms::PfrRanges, range.algorithm, integrityResultOf(valid),
                                 context.integrityGroups, (UINT32)offset, (UINT32)size);
            // The signed content has the definition with its hash, but the block has bytes that nothing covers
            const UINT32 base = model->base(child);
            context.addSignatureBlock(item, base, base + (UINT32)bytes.size());
        }

        ItemInfo line;
        line.result("Hash", valid);
        model->addInfoLine(child, line.toString());
        context.securityInfo += line.toString();
        if (!valid)
            context.msgError(PfrMessages::RangeHashInvalid,
                             usprintf("Flash range %Xh-%Xh in the Intel PFR block has an invalid hash",
                                      definition.Start, definition.End),
                             child);
    }

    ItemInfo line;
    if (results.hashes == 0) {
        line.notVerified("Flash ranges", "none has a hash");
    }
    else if (results.verified == 0) {
        const char* reason = pfrUnverifiedReason(results);
        if (isUpdate && !results.tooMuchToHash)
            reason = flash.isEmpty() ? "the pages aren't put together" : "the update leaves them out";
        line.notVerified("Flash ranges", reason);
    }
    else {
        UString result = results.invalid != 0 ? "invalid" : "valid";
        if (results.verified != results.hashes)
            result += usprintf(", %u not verified", results.hashes - results.verified);
        line.text("Flash ranges", result);
    }
    model->addInfoLine(item, line.toString());
    return results;
}

void verifyPfrBlocks(ParserContext & context)
{
    const std::vector<UModelIndex> & blocks = context.itemsToVerify[ItemLists::IntelPfrBlocks];
    std::vector<std::pair<UString, UINT32>> shownKeys;
    std::map<std::string, UString> rootKeyLocations; // By the numbers of the key
    const PfrFlashStart flashStart = findPfrFlashStart(context.model, blocks);
    PfrUpdatedFlash update; // Its bytes are many, and the manifests of a capsule follow each other
    PfrRangeResults all = { };
    UModelIndex firstManifest;
    for (size_t i = 0; i < blocks.size() && i < MAX_VERIFIED_PFR_BLOCKS; i++) {
        const UModelIndex & item = blocks[i];
        const UINT8 subtype = context.model->subtype(item);
        ItemInfo content;
        content.text("Content", itemSubtypeToUString(Types::PfrBlock, subtype));
        context.securityInfo += usprintf("Intel PFR block found at base %Xh\n", context.model->base(item));
        context.securityInfo += content.toString();
        verifyPfrSignatures(context, item, shownKeys);
        const UByteArray header = context.model->header(item);
        PFR_BLOCK_KEYS keys;
        if (readPfrKeys(header, keys)) {
            const std::string numbers = pfrNumbers(keys.RootKey.X, keys.RootKey.Y, sizeof(keys.RootKey.X));
            if (rootKeyLocations.count(numbers) == 0)
                rootKeyLocations[numbers] = pfrRootKeyLocation(context, keys.RootKey);
            const UString & location = rootKeyLocations[numbers];
            if (!location.isEmpty())
                context.model->addInfoLine(item, location);
            context.securityInfo += location;
        }
        if (subtype == Subtypes::PlatformManifestPfrBlock || subtype == Subtypes::VolumeManifestPfrBlock) {
            const UModelIndex pages = pfrUpdatePagesOf(context.model, item);
            if (pages != update.pages) {
                update.pages = pages;
                update.pagesHeader = context.model->header(pages);
                update.bytes = context.model->uncompressedData(pages);
            }
            const PfrRangeResults results = verifyPfrRanges(context, item, flashStart, update);
            // What an update leaves out is no fault of the opened image
            if (!pages.isValid()) {
                all.hashes += results.hashes;
                all.verified += results.verified;
                all.flashStartKnown = all.flashStartKnown || results.flashStartKnown;
                all.tooMuchToHash = all.tooMuchToHash || results.tooMuchToHash;
                if (!firstManifest.isValid())
                    firstManifest = item;
            }
        }
        context.securityInfo += UString("\n");
    }
    context.leaveUnverified(blocks, MAX_VERIFIED_PFR_BLOCKS, "Signature", "Intel PFR blocks",
                            IntegrityMechanisms::PfrSignature, TCG_HASH_ALGORITHM_ID_SHA384);
    if (all.hashes != 0 && all.verified == 0)
        context.msgWarning(PfrMessages::RangesNotVerified,
                           UString("Flash ranges of the Intel PFR manifests are not verified, ")
                               + UString(pfrUnverifiedReason(all)),
                           firstManifest);
}

// Boot Guard's key manifest has a SHA-384 hash of a P-384 root key, made of its two numbers in little-endian order
static bool pfrRootKeyValid(const std::string & numbers, const UByteArray & stored)
{
    const std::string x = numbers.substr(0, ECDSA_P384_SIZE);
    const std::string y = numbers.substr(ECDSA_P384_SIZE);
    const std::string reversed = std::string(x.rbegin(), x.rend()) + std::string(y.rbegin(), y.rend());
    UINT8 hash[SHA384_HASH_SIZE];
    sha384(reversed.data(), reversed.size(), hash);
    return stored == UByteArray(reinterpret_cast<const char*>(hash), sizeof(hash));
}

void verifyPfrRootKeys(ParserContext & context, const UModelIndex &)
{
    if (context.pfrRootKeyHash.isEmpty())
        return;
    TreeModel* model = context.model;
    const std::vector<UModelIndex> & blocks = context.itemsToVerify[ItemLists::IntelPfrBlocks];
    const bool knownHash = context.pfrRootKeyHashAlgorithm == TCG_HASH_ALGORITHM_ID_SHA384
        && context.pfrRootKeyHash.size() == SHA384_HASH_SIZE;
    std::map<std::string, UString> results; // By the numbers of the key, which many blocks share
    for (size_t i = 0; i < blocks.size() && i < MAX_VERIFIED_PFR_BLOCKS; i++) {
        const UByteArray header = model->header(blocks[i]);
        PFR_BLOCK_KEYS keys;
        if (!readPfrKeys(header, keys))
            continue;
        const std::string numbers = pfrNumbers(keys.RootKey.X, keys.RootKey.Y, pfrNumberSize(keys.RootKey));
        if (results.count(numbers) == 0) {
            const bool known = knownHash && numbers.size() == 2 * ECDSA_P384_SIZE;
            const bool valid = known && pfrRootKeyValid(numbers, context.pfrRootKeyHash);
            ItemInfo line;
            if (known)
                line.result("Root key hash", valid);
            else
                line.notVerified("Root key hash", "how it is made isn't known");
            results[numbers] = line.toString();
            context.securityInfo +=
                usprintf("Intel PFR root key of the block at base %Xh\n", model->base(blocks[i]))
                + line.toString()
                + UString("\n");
            if (known && !valid)
                context.msgError(PfrMessages::RootKeyNotTrusted,
                                 UString("The root key of the Intel PFR block doesn't match its hash in the Boot "
                                         "Guard key manifest"),
                                 blocks[i]);
        }
        model->addInfoLine(blocks[i], results[numbers]);
    }
}
