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

#include "../../crypto/ecdsa.h"
#include "../../crypto/sha2.h"
#include "../../intel_fit.h"
#include "../../parsercontext.h"
#include "../../types.h"
#include "../../utility.h"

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

// The names of the bits that are set in a value, those without a name as a number
static UString pfrBitNames(const UINT32 value, const char* const* names, const UINT32 count)
{
    UString text;
    for (UINT32 i = 0; i < count; i++) {
        if (value & (1U << i))
            text += UString(text.isEmpty() ? "" : ", ") + UString(names[i]);
    }
    const UINT32 unknown = value & ~((1U << count) - 1);
    if (unknown != 0)
        text += usprintf("%sunknown %Xh", text.isEmpty() ? "" : ", ", unknown);
    return text.isEmpty() ? UString("none") : text;
}

static UString pfrRangeInfo(const PfrRange & range)
{
    static const char* const bits[] = { "read", "write", "recovery 1", "recovery 2", "recovery 3" };
    const UINT32 size = range.definition.End - range.definition.Start;
    UString info = usprintf("Range offset: %Xh\nRange size: %Xh (%u)\nProtection: %02Xh (", range.definition.Start,
                            size, size, range.definition.Protection)
        + pfrBitNames(range.definition.Protection, bits, sizeof(bits) / sizeof(bits[0]))
        + UString(")\n");
    if (range.algorithm != 0)
        info += UString(range.algorithm == TCG_HASH_ALGORITHM_ID_SHA256 ? "SHA-256 hash: " : "SHA-384 hash: ")
            + hexBytes(std::string(range.hash.begin(), range.hash.end()))
            + UString("\n");
    return info;
}

// What the item of a definition shows. Returns the size of the definition, or 0 when its type isn't known
static UINT32 describePfrDefinition(const ByteReader & reader, const UINT32 offset, UString & name, UString & info)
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
        const std::string commands(reinterpret_cast<const char*>(rule.Commands), sizeof(rule.Commands));
        name = UString("SMBus rule");
        info = usprintf("Bus: %u\nRule: %u\nDevice address: %Xh\nAllowed commands: ", rule.Bus, rule.Rule,
                        rule.DeviceAddress)
            + (commands == std::string(commands.size(), '\xFF') ? UString("all") : hexBytes(commands))
            + UString("\n");
        return sizeof(rule);
    }
    if (reader.read(offset, volume) && volume.Type == PFR_DEFINITION_VOLUME_ADDRESS) {
        name = UString("Firmware volume manifest address");
        info = usprintf("Volume type: %Xh\nManifest offset: %Xh\n", volume.VolumeType, volume.Address);
        return sizeof(volume);
    }
    if (reader.read(offset, capabilities)
        && capabilities.Type == PFR_DEFINITION_VOLUME_CAPABILITIES
        && capabilities.Size == sizeof(capabilities)) {
        static const char* const actions[] = { "reboot" };
        name = UString("Firmware volume capabilities");
        info = usprintf("Revision: %u\nPackage version: %Xh\nLayout ID: %Xh\nUpdate action: %Xh (",
                        capabilities.Revision, capabilities.PackageVersion, capabilities.LayoutId,
                        capabilities.UpdateAction)
            + pfrBitNames(capabilities.UpdateAction, actions, sizeof(actions) / sizeof(actions[0]))
            + UString(")\n");
        return sizeof(capabilities);
    }
    if (reader.read(offset, attestation) && attestation.Type == PFR_DEFINITION_ATTESTATION_ADDRESS) {
        name = UString("Attestation firmware manifest address");
        info = usprintf("Device address: %Xh\nManifest offset: %Xh\nManifest size: %Xh (%u)\n",
                        attestation.DeviceAddress, attestation.Address, attestation.Size, attestation.Size);
        return sizeof(attestation);
    }
    return 0;
}

// The size of a number on the curve of a key, or 0 for a curve that isn't known
static UINT32 pfrNumberSize(const PFR_KEY & key)
{
    return key.Curve == PFR_CURVE_P256 ? ECDSA_P256_SIZE : key.Curve == PFR_CURVE_P384 ? ECDSA_P384_SIZE : 0;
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
    if (size == ECDSA_P256_SIZE)
        sha256(data.constData(), (size_t)data.size(), hash);
    else
        sha384(data.constData(), (size_t)data.size(), hash);
    return ecdsa_check_signature(size, reinterpret_cast<const UINT8*>(publicKey.data()),
                                 reinterpret_cast<const UINT8*>(numbers.data()), hash,
                                 size == ECDSA_P256_SIZE ? SHA256_HASH_SIZE : SHA384_HASH_SIZE)
        == ECDSA_SIGNATURE_VALID;
}

UINT32 pfrBlockSize(const ByteReader & reader, const UINT32 offset)
{
    PFR_BLOCK_HEADER blockHeader;
    UINT32 keysSignature = 0;
    if (!reader.read(offset, blockHeader)
        || !reader.read((UINT64)offset + PFR_BLOCK_KEYS_OFFSET, keysSignature)
        || blockHeader.Signature != PFR_BLOCK_SIGNATURE
        || keysSignature != PFR_BLOCK_KEYS_SIGNATURE
        || blockHeader.ContentSize == 0
        || !reader.fits(offset, (UINT64)PFR_BLOCK_CONTENT_OFFSET + blockHeader.ContentSize))
        return 0;
    return PFR_BLOCK_CONTENT_OFFSET + blockHeader.ContentSize;
}

// The definitions of a manifest, each an item
static const char pfrReportRequest[] = "This can be something new, please report it together with this image at "
                                       "https://github.com/LongSoft/UEFITool/issues";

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
        UString info;
        const UINT32 size = describePfrDefinition(reader, offset, name, info);
        if (size == 0)
            break;
        if (body.at(offset) == PFR_DEFINITION_RANGE)
            rangeCount++;
        model->addItem(headerSize + offset, Types::PfrBlockEntry, Subtypes::DefinitionPfrBlockEntry, name,
                       UString(), info, body.mid(offset, size), UByteArray(), UByteArray(), Fixed, index);
        offset += size;
    }
    const UByteArray rest = body.mid(offset);
    if (!rest.isEmpty()) {
        const UModelIndex padding = addPadding(model, headerSize + offset, rest, index);
        // Blank bytes end the list. A definition has to be known to find the next one behind it
        if (!isUniformByte(rest, 0xFF))
            context.msgError(
                PfrMessages::DefinitionUnreadable,
                usprintf("Definition of type %Xh in the Intel PFR manifest can't be read, the rest of "
                         "the manifest is left out. ",
                         (UINT8)rest.at(0))
                    + UString(pfrReportRequest),
                padding);
    }
    model->addInfoLine(index, usprintf("Range count: %u\n", rangeCount));
}

// Reads the tag and the size of an ASN.1 value, and moves the offset to its data
static bool readAsn1Value(const ByteReader & reader, UINT32 & offset, UINT8 & tag, UINT32 & size)
{
    UINT8 sizeByte = 0;
    if (!reader.read(offset, tag) || !reader.read((UINT64)offset + 1, sizeByte))
        return false;
    offset += 2;
    size = sizeByte;
    if (sizeByte & 0x80) {
        // The data of a certificate is far smaller than 64 KB, so one or two bytes hold any size
        const UINT32 count = sizeByte & 0x7F;
        if (count == 0 || count > 2)
            return false;
        size = 0;
        for (UINT32 i = 0; i < count; i++) {
            UINT8 byte = 0;
            if (!reader.read(offset++, byte))
                return false;
            size = size << 8 | byte;
        }
    }
    return reader.fits(offset, size);
}

// What TCG's DICE certificates say about a device: its vendor, model and version, and the hash of its firmware.
// Returns an empty text for data that is anything else
static UString deviceCertificateInfo(const UByteArray & data)
{
    static const char extensionId[] = "\x06\x06\x67\x81\x05\x05\x04\x01";
    static const char sha384Id[] = "\x06\x09\x60\x86\x48\x01\x65\x03\x04\x02\x02";
    const UINT32 extensionIdSize = sizeof(extensionId) - 1;
    const UINT32 sha384IdSize = sizeof(sha384Id) - 1;
    if (data.left(extensionIdSize) != UByteArray(extensionId, extensionIdSize))
        return UString();

    // The extension says whether it is critical, then come a string of bytes and two sequences around the fields
    const ByteReader reader(data);
    UINT32 offset = extensionIdSize;
    UINT8 tag = 0;
    UINT32 size = 0;
    if (!readAsn1Value(reader, offset, tag, size))
        return UString();
    if (tag == 0x01) {
        offset += size;
        if (!readAsn1Value(reader, offset, tag, size))
            return UString();
    }
    for (UINT32 i = 0; i < 2; i++) {
        if (tag != (i == 0 ? 0x04 : 0x30) || !readAsn1Value(reader, offset, tag, size))
            return UString();
    }
    if (tag != 0x30)
        return UString();

    UString info;
    const UINT32 end = offset + size;
    while (offset < end) {
        if (!readAsn1Value(reader, offset, tag, size))
            return UString();
        const UByteArray value = data.mid(offset, size);
        const std::string bytes(value.constData(), (size_t)value.size());
        const UString text = visibleAsciiOrHex(reinterpret_cast<const UINT8*>(bytes.data()), size);
        if (tag == 0x80)
            info += UString("Vendor: ") + text + UString("\n");
        else if (tag == 0x81)
            info += UString("Model: ") + text + UString("\n");
        else if (tag == 0x82)
            info += UString("Version: ") + text + UString("\n");
        else if (tag == 0x83 && size == 1)
            info += usprintf("Firmware SVN: %u\n", (UINT8)bytes[0]);
        else if (tag == 0xA6
                 && size == 2 + sha384IdSize + 2 + SHA384_HASH_SIZE
                 && bytes.compare(2, sha384IdSize, sha384Id, sha384IdSize) == 0)
            info += UString("Firmware SHA-384 hash: ")
                + hexBytes(bytes.substr(bytes.size() - SHA384_HASH_SIZE))
                + UString("\n");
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

static UString pfrAttestationInfo(const UByteArray & content, const UINT32 headerSize)
{
    static const char* const connections[] = { "SMBus", "PCIe", "USB", "KCS", "serial", "I3C" };
    const ByteReader reader(content);
    PFR_ATTESTATION_MANIFEST manifest = { };
    UINT8 count = 0;
    (void)reader.read(0, manifest);
    (void)reader.read(headerSize - (UINT32)sizeof(UINT32), count);
    const bool known =
        manifest.Connection != 0 && manifest.Connection <= sizeof(connections) / sizeof(connections[0]);
    return usprintf("Bus: %u\nDevice address: %Xh\nConnection: %Xh (%s)\nKey curve: P-384\n", manifest.Bus,
                    manifest.DeviceAddress, manifest.Connection,
                    known ? connections[manifest.Connection - 1] : "unknown")
        + deviceCertificateInfo(content.mid(sizeof(manifest), manifest.CertificateSize))
        + usprintf("Measurement count: %u", count);
}

// The measurements of an attestation manifest, each an item
static void parsePfrMeasurements(TreeModel* model, const UModelIndex & index, const UINT32 count)
{
    static const char* const kinds[] = { "Immutable ROM",          "Mutable firmware",
                                         "Hardware configuration", "Firmware configuration",
                                         "Measurement manifest",   "Device mode",
                                         "Firmware version",       "Firmware SVN" };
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
        const UINT32 valueSize = measurement.ValueSize;
        UString info =
            usprintf("Index: %Xh\nKind: %Xh (%s)\nValue size: %Xh (%u)\n", measurement.Index, measurement.Kind,
                     measurement.Kind & PFR_MEASUREMENT_RAW_DATA ? "raw data" : "hash", valueSize, valueSize);
        for (UINT32 j = 0; j < measurement.ValueCount; j++) {
            const UByteArray value = body.mid(offset + sizeof(measurement) + j * valueSize, valueSize);
            if (valueSize <= MAX_PFR_SHOWN_VALUE_SIZE)
                info += UString("Value: ")
                    + hexBytes(std::string(value.constData(), (size_t)value.size()))
                    + UString("\n");
            else
                info += deviceCertificateInfo(value);
        }
        model->addItem(headerSize + offset, Types::PfrBlockEntry, Subtypes::MeasurementPfrBlockEntry,
                       UString(kind < sizeof(kinds) / sizeof(kinds[0]) ? kinds[kind] : "Unknown measurement"),
                       UString(), info, body.mid(offset, sizeof(measurement)),
                       body.mid(offset + sizeof(measurement), size - sizeof(measurement)), UByteArray(), Fixed,
                       index);
        offset += size;
    }
    if (offset < (UINT32)body.size())
        addPadding(model, headerSize + offset, body.mid(offset), index);
}

// The result for a content hash, which is left zero when the block doesn't use it
static UString pfrContentHashResult(const UINT8* stored, const UINT8* calculated, const UINT32 size)
{
    if ((UINT32)std::count(stored, stored + size, 0) == size)
        return UString("not set");
    return UString(memcmp(stored, calculated, size) == 0 ? "valid" : "invalid");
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
    UINT8 subtype = Subtypes::UnknownPfrBlock;
    if (platformManifest)
        subtype = Subtypes::PlatformManifestPfrBlock;
    else if (volumeManifest)
        subtype = Subtypes::VolumeManifestPfrBlock;
    else if (blockHeader.ContentType == PFR_CONTENT_PCH_UPDATE_CAPSULE)
        subtype = Subtypes::UpdateCapsulePfrBlock;
    else if (blockHeader.ContentType == PFR_CONTENT_ATTESTATION_MANIFEST)
        subtype = Subtypes::AttestationManifestPfrBlock;

    UINT8 hash256[sizeof(blockHeader.Sha256)];
    UINT8 hash384[sizeof(blockHeader.Sha384)];
    sha256(content.constData(), content.size(), hash256);
    sha384(content.constData(), content.size(), hash384);
    const UString result256 = pfrContentHashResult(blockHeader.Sha256, hash256, sizeof(hash256));
    const UString result384 = pfrContentHashResult(blockHeader.Sha384, hash384, sizeof(hash384));

    // Get info
    UString info;
    if (subtype != Subtypes::UnknownPfrBlock)
        info += UString("Content: ") + itemSubtypeToUString(Types::PfrBlock, subtype) + UString("\n");
    info += usprintf("Content type: %Xh\nContent SHA-256 hash: ", blockHeader.ContentType)
        + result256
        + UString("\nContent SHA-384 hash: ")
        + result384;
    if (platformManifest || volumeManifest)
        info +=
            usprintf("\nSVN: %u\nRevision: %u.%u", manifest.Svn, manifest.MajorRevision, manifest.MinorRevision);
    if (volumeManifest)
        info += usprintf("\nVolume type: %Xh", manifest.VolumeType);
    const UINT32 attestationSize =
        subtype == Subtypes::AttestationManifestPfrBlock ? pfrAttestationHeaderSize(content) : 0;
    if (attestationSize != 0)
        info += UString("\n") + pfrAttestationInfo(content, attestationSize);

    // Add tree item
    const bool isManifest = platformManifest || volumeManifest;
    const UINT32 headerSize = PFR_BLOCK_CONTENT_OFFSET + (isManifest ? (UINT32)sizeof(manifest) : attestationSize);
    const UModelIndex index =
        model->addItem(localOffset, Types::PfrBlock, subtype, UString("Intel PFR block"), UString(), info,
                       block.left(headerSize), block.mid(headerSize), UByteArray(), Fixed, parent);
    if (result256 == UString("not set") && result384 == UString("not set"))
        context.msgError(PfrMessages::ContentHashMissing, UString("Intel PFR block has no content hash"), index);
    if (result256 == UString("invalid") || result384 == UString("invalid"))
        context.msgError(PfrMessages::ContentHashInvalid,
                         UString("Content hash of the Intel PFR block is invalid"), index);
    if (subtype == Subtypes::AttestationManifestPfrBlock && attestationSize == 0)
        context.msgError(PfrMessages::AttestationManifestUnreadable,
                         UString("Intel PFR attestation manifest can't be read. ") + UString(pfrReportRequest),
                         index);
    if (model->inImage(index))
        context.verifyLater(index);

    // A capsule leaves out the erased pages of the flash, so what looks like a volume in it isn't a whole one
    if (isManifest)
        parsePfrManifest(context, index);
    else if (attestationSize != 0)
        parsePfrMeasurements(model, index, (UINT8)content.at(attestationSize - sizeof(UINT32)));
    else if (blockHeader.ContentType != PFR_CONTENT_PCH_UPDATE_CAPSULE)
        (void)context.parseRawArea(index);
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
    return ByteReader(header).read(PFR_BLOCK_KEYS_OFFSET, keys)
        && keys.RootKey.Tag == PFR_ROOT_KEY_TAG
        && keys.SigningKey.Tag == PFR_SIGNING_KEY_TAG
        && keys.HeaderTag == PFR_HEADER_SIGNATURE_TAG
        && pfrNumberSize(keys.RootKey) != 0
        && pfrNumberSize(keys.SigningKey) != 0;
}

// The root key signs the signing key, which signs the header with the hash of the content
static void verifyPfrSignatures(ParserContext & context, const UModelIndex & item,
                                std::vector<std::pair<UString, UINT32>> & shownKeys)
{
    TreeModel* model = context.model;
    const UByteArray header = model->header(item);
    PFR_BLOCK_KEYS keys;
    if (!readPfrKeys(header, keys)) {
        const UString result("Signature: not verified, how the keys are stored isn't known\n");
        model->addInfoLine(item, result);
        context.securityInfo += result;
        return;
    }

    const UINT32 keyOffset = PFR_BLOCK_KEYS_OFFSET + offsetof(PFR_BLOCK_KEYS, SigningKey);
    const bool keyValid = pfrSignatureValid(
        keys.RootKey, keys.SigningKeySignature,
        header.mid(keyOffset + offsetof(PFR_KEY, Curve), sizeof(PFR_KEY) - offsetof(PFR_KEY, Curve)));
    const bool headerValid =
        pfrSignatureValid(keys.SigningKey, keys.HeaderSignature, header.left(sizeof(PFR_BLOCK_HEADER)));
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
    context.securityInfo +=
        usprintf("Signing key signature: %s\nStored header signature:", keyValid ? "valid" : "invalid")
        + hexBytes(pfrNumbers(keys.HeaderSignature.R, keys.HeaderSignature.S, signingSize), true)
        + usprintf("\nHeader signature: %s\n", headerValid ? "valid" : "invalid");
    model->addInfoLine(item, usprintf("Signature: %s\n", keyValid && headerValid ? "valid" : "invalid"));
    if (!keyValid)
        context.msgError(PfrMessages::SigningKeySignatureInvalid,
                         UString("Signature of the signing key in the Intel PFR block is invalid"), item);
    if (!headerValid)
        context.msgError(PfrMessages::HeaderSignatureInvalid,
                         UString("Signature of the Intel PFR block header is invalid"), item);
}

// A controller that verifies the blocks has the SHA-256 hash of the root key built into its firmware, at no fixed
// location. So a hash that is there tells that the two belong together, and one that isn't tells nothing
static UString pfrRootKeyLocation(ParserContext & context, const PFR_KEY & key, UINT64 & sizeLeft)
{
    const TreeModel* model = context.model;
    const std::string numbers = pfrNumbers(key.X, key.Y, sizeof(key.X));
    UINT8 hash[SHA256_HASH_SIZE];
    sha256(numbers.data(), numbers.size(), hash);
    const std::string hashBytes(reinterpret_cast<const char*>(hash), sizeof(hash));
    const std::vector<UModelIndex> & firmware = context.itemsToVerify[Types::ControllerFirmware];
    for (size_t i = 0; i < firmware.size(); i++) {
        const UByteArray body = model->body(firmware[i]);
        if ((UINT64)body.size() > sizeLeft)
            break;
        sizeLeft -= (UINT64)body.size();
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
            && ByteReader(header).read(PFR_BLOCK_CONTENT_OFFSET, manifest))
            volumeManifests.insert(std::make_pair((UINT16)manifest.VolumeType, model->base(blocks[i])));
    }

    PfrFlashStart start = { };
    for (size_t i = 0; i < count; i++) {
        if (model->subtype(blocks[i]) != Subtypes::PlatformManifestPfrBlock)
            continue;
        for (int j = 0; j < model->rowCount(blocks[i]); j++) {
            const UByteArray definition = model->header(model->index(j, 0, blocks[i]));
            PFR_VOLUME_ADDRESS place;
            if (!ByteReader(definition).read(0, place) || place.Type != PFR_DEFINITION_VOLUME_ADDRESS)
                continue;
            const auto found = volumeManifests.equal_range(place.VolumeType);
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
};

static UString pfrUnverifiedReason(const bool flashStartKnown)
{
    return UString(flashStartKnown ? "the image doesn't hold them" : "the flash start isn't known");
}

// The ranges are places in the flash. A flash descriptor lies at the start of it, and without one the manifests
// have to tell where that is
static PfrRangeResults verifyPfrRanges(ParserContext & context, const UModelIndex & root, const UModelIndex & item,
                                       PfrFlashStart flashStart, UINT64 & sizeLeft)
{
    TreeModel* model = context.model;
    const UByteArray & openedImage = context.openedImage;
    const UModelIndex image = model->findParentOfType(item, Types::Image);
    if (image.isValid() && model->subtype(image) == Subtypes::IntelImage) {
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
        const std::string stored(range.hash.begin(), range.hash.end());
        const INT64 offset = flashStart.offset + definition.Start;
        const UINT64 size = (UINT64)definition.End - definition.Start;
        const char* reason = NULL; // Why the hash can't be verified
        if (!flashStart.known)
            reason = "the flash start isn't known";
        else if (definition.Start >= definition.End)
            reason = "the range is empty";
        else if (offset < 0 || (UINT64)offset + size > (UINT64)openedImage.size())
            reason = "the image doesn't hold the range";
        else if (size > sizeLeft)
            reason = "there is too much to hash";
        bool valid = false;
        results.hashes++;
        if (reason == NULL) {
            sizeLeft -= size;
            const char* data = openedImage.constData() + (size_t)offset;
            UINT8 hash[SHA384_HASH_SIZE];
            if (range.algorithm == TCG_HASH_ALGORITHM_ID_SHA256)
                sha256(data, (size_t)size, hash);
            else
                sha384(data, (size_t)size, hash);
            valid = memcmp(hash, stored.data(), stored.size()) == 0;
            results.verified++;
            results.invalid += valid ? 0 : 1;
            PROTECTED_RANGE protectedRange = { };
            protectedRange.Offset = (UINT32)offset;
            protectedRange.Size = (UINT32)size;
            protectedRange.AlgorithmId = range.algorithm;
            protectedRange.Type = PROTECTED_RANGE_INTEL_PFR;
            protectedRange.Source = item;
            context.addIntegrity(item, IntegrityMechanisms::PfrRanges, range.algorithm,
                                 valid ? IntegrityResults::Valid : IntegrityResults::Invalid,
                                 ++context.integrityGroups, protectedRange.Offset, protectedRange.Size);
            context.markProtectedRange(root, protectedRange);
        }
        const UString result = reason == NULL ? UString(valid ? "Hash: valid\n" : "Hash: invalid\n")
                                              : usprintf("Hash: not verified, %s\n", reason);
        model->addInfoLine(child, result);
        context.securityInfo += UString("Hash: ") + hexBytes(stored) + UString("\n") + result;
        if (reason == NULL && !valid)
            context.msgError(PfrMessages::RangeHashInvalid,
                             usprintf("Flash range %Xh-%Xh in the Intel PFR block has an invalid hash",
                                      definition.Start, definition.End),
                             child);
    }

    UString result("Flash ranges: ");
    if (results.hashes == 0)
        result += UString("not verified, none has a hash");
    else if (results.verified == 0)
        result += UString("not verified, ") + pfrUnverifiedReason(results.flashStartKnown);
    else
        result += UString(results.invalid != 0 ? "invalid" : "valid");
    if (results.verified != 0 && results.verified != results.hashes)
        result += usprintf(", %u not verified", results.hashes - results.verified);
    model->addInfoLine(item, result + UString("\n"));
    return results;
}

void verifyPfrBlocks(ParserContext & context, const UModelIndex & root)
{
    const std::vector<UModelIndex> & blocks = context.itemsToVerify[Types::PfrBlock];
    UINT64 sizeLeft = (UINT64)context.openedImage.size() * MAX_PFR_HASHED_IMAGE_SIZES;
    UINT64 searchedSizeLeft = sizeLeft;
    std::vector<std::pair<UString, UINT32>> shownKeys;
    std::map<std::string, UString> rootKeyLocations; // By the numbers of the key
    const PfrFlashStart flashStart = findPfrFlashStart(context.model, blocks);
    PfrRangeResults all = { };
    UModelIndex firstManifest;
    for (size_t i = 0; i < blocks.size() && i < MAX_VERIFIED_PFR_BLOCKS; i++) {
        const UModelIndex & item = blocks[i];
        const UINT8 subtype = context.model->subtype(item);
        context.securityInfo += usprintf("Intel PFR block found at base %Xh\nContent: ", context.model->base(item))
            + itemSubtypeToUString(Types::PfrBlock, subtype)
            + UString("\n");
        verifyPfrSignatures(context, item, shownKeys);
        const UByteArray header = context.model->header(item);
        PFR_BLOCK_KEYS keys;
        if (readPfrKeys(header, keys)) {
            const std::string numbers = pfrNumbers(keys.RootKey.X, keys.RootKey.Y, sizeof(keys.RootKey.X));
            if (rootKeyLocations.count(numbers) == 0)
                rootKeyLocations[numbers] = pfrRootKeyLocation(context, keys.RootKey, searchedSizeLeft);
            const UString & location = rootKeyLocations[numbers];
            if (!location.isEmpty())
                context.model->addInfoLine(item, location);
            context.securityInfo += location;
        }
        if (subtype == Subtypes::PlatformManifestPfrBlock || subtype == Subtypes::VolumeManifestPfrBlock) {
            const PfrRangeResults results = verifyPfrRanges(context, root, item, flashStart, sizeLeft);
            all.hashes += results.hashes;
            all.verified += results.verified;
            all.flashStartKnown = all.flashStartKnown || results.flashStartKnown;
            if (!firstManifest.isValid())
                firstManifest = item;
        }
        context.securityInfo += UString("\n");
    }
    if (all.hashes != 0 && all.verified == 0)
        context.msgWarning(PfrMessages::RangesNotVerified,
                           UString("Flash ranges of the Intel PFR manifests are not verified, ")
                               + pfrUnverifiedReason(all.flashStartKnown),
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
    const std::vector<UModelIndex> & blocks = context.itemsToVerify[Types::PfrBlock];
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
            results[numbers] = !known ? UString("Root key hash: not verified, how it is made isn't known\n")
                : valid               ? UString("Root key hash: valid\n")
                                      : UString("Root key hash: invalid\n");
            context.securityInfo +=
                usprintf("Intel PFR root key of the block at base %Xh\n", model->base(blocks[i]))
                + results[numbers]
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
