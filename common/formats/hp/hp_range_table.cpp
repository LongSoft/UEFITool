/* hp_range_table.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of HP's tables of signed flash ranges, called through the table of formats.
 */

#include "hp_range_table.h"

#include <cstddef>
#include <string>
#include <vector>

#include "../../bytereader.h"
#include "../../iteminfo.h"
#include "../../messages.h"
#include "../../parsercontext.h"
#include "../../records.h"
#include "../../types.h"
#include "../../utility.h"
#include "../controllers/controller_firmware.h"
#include "../formats.h"
#include "../intel/intel_fit.h"
#include "../uefi/uefi_volume.h"

#define HP_STORE_COUNT        3
#define HP_BIOS_VERSION_PARTS 3
#define HP_HEADER_RANGE_COUNT 4
#define HP_SIGNATURE_COUNT    2
#define HP_VOLUME_ALIGNMENT   0x1000
#define ADDRESS_SPACE_SIZE    0x100000000ULL

// A signature of version 1 covers the first two ranges of the header, or the first three
#define HP_V1_SIGNED_HEADER_RANGES 3

// Where the versions differ. The offsets count from the start of the header, and an offset of 0 marks a range the
// version doesn't have. The ranges a signature covers besides its own stand in the order they are hashed in
struct HpRangeTableLayout {
    UINT32 version;
    UINT32 signatureSize;
    UINT32 headerSize;
    UINT32 biosVersionOffsets[HP_BIOS_VERSION_PARTS];
    UINT32 signedOffsets[HP_HEADER_RANGE_COUNT];
    UINT32 storesOffset;
};

// clang-format off
static const HpRangeTableLayout tableLayouts[] = {
    { 1, 0x100, 0x140, { 0x2E, 0x28, 0x2A }, { 0x38, 0x48,  0x50,  0     }, 0 },
    { 2, 0x100, 0x140, { 0x2E, 0x28, 0x2A }, { 0x49, 0x12E, 0x11E, 0x126 }, 0xC2 },
    { 3, 0x180, 0x336, { 0x34, 0x28, 0x2C }, { 0x79, 0x17E, 0x16E, 0x176 }, 0xF2 },
};
// clang-format on

// Behind the header follow the signatures of the table's start and of the header, and then their public key. Some
// tables have one more signature in place of the key, and what it covers isn't known
#define HP_RANGE_TABLE_LAST_SIGNATURES 3

static const char* const signatureLabels[HP_SIGNATURE_COUNT] = { "Signature 1", "Signature 2" };

// HP's public key for the tables of version 1, as the controller firmware holds it, for images without a key
static const UINT8 builtInKey[0x100] = {
    0x4B, 0xF9, 0x53, 0xF3, 0xF9, 0x81, 0x1C, 0x56, 0x0C, 0x23, 0x18, 0x01, 0xC6, 0xC9, 0x08, 0x2F, 0xC4, 0x26,
    0x7E, 0x9E, 0xF2, 0x6B, 0x84, 0x1B, 0x85, 0x41, 0x34, 0x95, 0xE6, 0xC8, 0xFE, 0x47, 0xEA, 0xC3, 0x13, 0xF2,
    0x90, 0xC5, 0x68, 0x82, 0x89, 0x11, 0x7F, 0x4C, 0xF1, 0x1A, 0x51, 0x42, 0xDB, 0xC7, 0xDD, 0x76, 0xDF, 0xBF,
    0xD1, 0x36, 0x22, 0xC4, 0xE3, 0x86, 0xC0, 0x72, 0x6F, 0x98, 0xD4, 0x66, 0x41, 0xDC, 0x95, 0x8F, 0xE0, 0xDE,
    0x03, 0x43, 0xF8, 0x4B, 0x92, 0x41, 0x65, 0xAE, 0x65, 0x6D, 0x0B, 0x62, 0x77, 0x9C, 0x12, 0x4E, 0x2D, 0xFC,
    0x84, 0x3F, 0x13, 0x1F, 0x92, 0xFB, 0xF2, 0xA1, 0x02, 0x7C, 0x1B, 0xC1, 0x02, 0x5C, 0x78, 0x09, 0x26, 0xFB,
    0x34, 0x4B, 0x43, 0x1F, 0xA4, 0xE2, 0xCE, 0x51, 0x1F, 0xB9, 0x10, 0x2A, 0xBF, 0x53, 0x95, 0x76, 0x19, 0xD7,
    0x8D, 0xE4, 0xE8, 0x09, 0x8A, 0x30, 0x6F, 0x78, 0xB1, 0x52, 0x3D, 0xAC, 0x36, 0x34, 0xBB, 0xB1, 0x8A, 0x3C,
    0x6F, 0x26, 0x0C, 0x7D, 0x2D, 0xA1, 0x71, 0x61, 0xAF, 0x49, 0xF2, 0x30, 0xD3, 0x85, 0xBB, 0x9A, 0x8B, 0x05,
    0x5C, 0xA5, 0x45, 0x77, 0xCF, 0xDA, 0xC2, 0x75, 0x7E, 0x51, 0x4D, 0xD9, 0xCF, 0x91, 0x25, 0x92, 0x6B, 0x7F,
    0x6B, 0x64, 0x68, 0x74, 0x0B, 0x75, 0x52, 0x96, 0x46, 0x5E, 0x03, 0x93, 0xF7, 0x19, 0xBF, 0xF2, 0xBE, 0x5C,
    0x67, 0xD8, 0x88, 0x81, 0xFD, 0x4C, 0x34, 0x11, 0x55, 0x5F, 0xD2, 0x27, 0x95, 0x4F, 0x56, 0x17, 0x35, 0x38,
    0xC4, 0x2F, 0x4C, 0x14, 0x40, 0xF2, 0x42, 0xCC, 0xC7, 0xD2, 0xDE, 0x10, 0x2C, 0x81, 0x8B, 0xA7, 0x2E, 0xF9,
    0x0D, 0xF4, 0x2E, 0xFD, 0xA6, 0x05, 0x72, 0xE0, 0x94, 0x47, 0x53, 0x87, 0x51, 0x10, 0xA1, 0xF5, 0x55, 0x63,
    0x4C, 0xAB, 0xD3, 0xB2,
};

struct HpRangeTable {
    const HpRangeTableLayout* layout;
    HP_RANGE_TABLE_START start;
    HP_RANGE_TABLE_HEADER header;
    UINT32 headerOffset;
    UINT32 size;
};

static const HpRangeTableLayout* layoutOfVersion(const UINT32 version)
{
    for (size_t i = 0; i < sizeof(tableLayouts) / sizeof(tableLayouts[0]); i++) {
        if (tableLayouts[i].version == version)
            return &tableLayouts[i];
    }
    return NULL;
}

static bool readTable(const ByteReader & reader, const UINT32 offset, HpRangeTable & table)
{
    if (!reader.read(offset, table.start) || table.start.Reserved != 0 || table.start.Reserved2 != 0)
        return false;
    table.layout = layoutOfVersion(table.start.Version);
    if (!table.layout || table.start.SignatureSize != table.layout->signatureSize)
        return false;

    const HP_RANGE_TABLE_HEADER & header = table.header;
    table.headerOffset = sizeof(table.start) + HP_SIGNATURE_COUNT * table.start.SignatureSize;
    table.size = table.headerOffset
        + offsetof(HP_RANGE_TABLE_HEADER, Version)
        + table.layout->headerSize
        + HP_RANGE_TABLE_LAST_SIGNATURES * table.start.SignatureSize;
    return reader.read((UINT64)offset + table.headerOffset, table.header)
        && header.HeaderSize == table.layout->headerSize
        && header.HeaderOffset == table.headerOffset + offsetof(HP_RANGE_TABLE_HEADER, HeaderOffset)
        && reader.fits(offset, table.size);
}

UINT32 hpRangeTableSize(RawAreaSearch & search, const UINT32 offset)
{
    HpRangeTable table;
    return readTable(search.reader, offset, table) ? table.size : 0;
}

static bool isRangeUsed(const HP_RANGE & range)
{
    return range.Address != HP_RANGE_UNUSED_ADDRESS && range.Size != 0;
}

// A range the header holds at the given offset, which is unused when the version has none there
static HP_RANGE headerRange(const HpRangeTable & table, const ByteReader & reader, const UINT32 offset)
{
    HP_RANGE range = { HP_RANGE_UNUSED_ADDRESS, 0 };
    if (offset != 0)
        (void)reader.read((UINT64)table.headerOffset + offset, range);
    return range;
}

static UINT32 signatureCount(const HpRangeTable & table, const ByteReader & reader)
{
    const UINT32 size = table.start.SignatureSize;
    const bool isBlank = isFilledWith(reader, (UINT64)sizeof(table.start) + size, size, ERASED_BYTE);
    const bool hasSecond = !isBlank && isRangeUsed(table.start.Ranges[HP_FIRST_SIGNED_RANGE + 1]);
    return hasSecond ? 2 : 1;
}

// The newest BIOS versions have three parts, the older ones leave the first out
static UString biosVersion(const HpRangeTable & table, const ByteReader & reader)
{
    UINT16 parts[HP_BIOS_VERSION_PARTS] = { };
    for (size_t i = 0; i < HP_BIOS_VERSION_PARTS; i++)
        (void)reader.read((UINT64)table.headerOffset + table.layout->biosVersionOffsets[i], parts[i]);
    const UString version = usprintf("%02u.%02u", parts[1], parts[2]);
    return parts[0] != 0 ? usprintf("%02u.", parts[0]) + version : version;
}

static const char* rangeName(const HP_RANGE & range, const bool isSigned)
{
    if (isSigned)
        return "Signed flash range";
    return isRangeUsed(range) ? "Flash range" : "Unused flash range";
}

// The ranges at the start of the table are items. The header behind the signatures holds more of them between
// fields that aren't known, so those are only listed with the signature that covers them
USTATUS parseHpRangeTable(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                          const UModelIndex & parent)
{
    TreeModel* model = context.model;
    const ByteReader reader(data);
    HpRangeTable table;
    if (!readTable(reader, 0, table))
        return U_INVALID_PARAMETER;

    const UString platform = fieldText(table.header.Platform, sizeof(table.header.Platform));
    const UString version = biosVersion(table, reader);
    ItemInfo info;
    info.number("Version", table.start.Version);
    info.text("Platform", platform);
    info.text("BIOS version", version);
    info.text("Date", usprintf("%02u.%02u.%04u", table.header.Day, table.header.Month, table.header.Year));
    const UINT32 rangesOffset = offsetof(HP_RANGE_TABLE_START, Ranges);
    const UModelIndex index =
        model->addItem(localOffset, Types::HpRangeTable, 0, UString("HP signed range table"),
                       platform + UString(" ") + version, info.toString(), data.left(rangesOffset),
                       data.mid(rangesOffset, sizeof(table.start.Ranges)), data.mid(sizeof(table.start)), parent);

    const UINT32 signedEnd = HP_FIRST_SIGNED_RANGE + signatureCount(table, reader);
    for (UINT32 i = 0; i < HP_RANGE_COUNT; i++) {
        const HP_RANGE & range = table.start.Ranges[i];
        const UINT32 offset = rangesOffset + i * (UINT32)sizeof(range);
        const bool isSigned = i >= HP_FIRST_SIGNED_RANGE && i < signedEnd;
        ItemInfo rangeInfo;
        rangeInfo.hex("Range address", range.Address, 8);
        rangeInfo.size("Range size", range.Size);
        model->addItem(offset, Types::HpRangeTableEntry, 0, UString(rangeName(range, isSigned)), UString(),
                       rangeInfo.toString(), data.mid(offset, sizeof(range)), UByteArray(), UByteArray(), index);
    }
    if (model->inImage(index))
        context.verifyLater(ItemLists::HpRangeTables, index);
    return U_SUCCESS;
}

// A table whose signatures are verified, with the key that opens them
struct VerifiedTable {
    UModelIndex index;
    UByteArray bytes;
    HpRangeTable table;
    std::string key;
};

static std::string signatureAt(const VerifiedTable & verified, const UINT32 offset)
{
    return std::string(verified.bytes.constData() + offset, verified.table.start.SignatureSize);
}

// The ranges that a signature covers, in the order they are hashed in. No field tells whether a signature of
// version 1 covers the last range of the header too
static std::vector<HP_RANGE> signedRanges(const VerifiedTable & verified, const UINT32 signature,
                                          const bool lastRange)
{
    const ByteReader reader(verified.bytes);
    const HpRangeTable & table = verified.table;
    const HP_RANGE* own = table.start.Ranges;
    const HP_RANGE & first = own[HP_FIRST_SIGNED_RANGE];
    std::vector<HP_RANGE> ranges(1, own[HP_FIRST_SIGNED_RANGE + signature]);
    HP_RANGE others[HP_HEADER_RANGE_COUNT];
    for (size_t i = 0; i < HP_HEADER_RANGE_COUNT; i++)
        others[i] = headerRange(table, reader, table.layout->signedOffsets[i]);

    size_t count = 0;
    if (table.start.Version == 1) {
        // The table of the main area repeats its first two ranges, and covers nothing else
        const bool isMainArea = own[0].Address == first.Address && own[0].Size == first.Size;
        if (!isMainArea)
            count = lastRange ? HP_V1_SIGNED_HEADER_RANGES : HP_V1_SIGNED_HEADER_RANGES - 1;
    }
    else if (signatureCount(table, reader) > 1 || (UINT64)first.Address + first.Size == others[0].Address) {
        // The PSP and BIOS directories and the page with the pointers to them are covered when both are there
        const bool hasDirectories = isRangeUsed(others[2]) && isRangeUsed(others[3]);
        count = hasDirectories ? 4 : 1;
    }
    for (size_t i = 0; i < count; i++) {
        if (isRangeUsed(others[i]))
            ranges.push_back(others[i]);
    }
    return ranges;
}

// Turns addresses into offsets in the image, and returns whether the image holds all the ranges
static bool placeRanges(std::vector<HP_RANGE> & ranges, const UINT64 diff, const UINT64 imageSize)
{
    for (size_t i = 0; i < ranges.size(); i++) {
        if (ranges[i].Address < diff || ranges[i].Address - diff + ranges[i].Size > imageSize)
            return false;
        ranges[i].Address = (UINT32)(ranges[i].Address - diff);
    }
    return true;
}

// Another table can stand inside the range. The signature then covers the volume in front of that table and after
// it another volume, as large as the rest of the range. Only its size tells which one
static bool splitRange(const ParserContext & context, const std::vector<UModelIndex> & tables,
                       std::vector<HP_RANGE> & ranges)
{
    if (ranges.size() != 1)
        return false;
    const HP_RANGE range = ranges[0];
    UINT32 inner = range.Size;
    for (size_t i = 0; i < tables.size(); i++) {
        const UINT32 tableBase = context.model->base(tables[i]);
        if (tableBase > range.Address && tableBase - range.Address < inner)
            inner = tableBase - range.Address;
    }
    if (inner == range.Size)
        return false;

    const ByteReader reader(context.openedImage);
    ranges[0].Size = inner;
    EFI_FIRMWARE_VOLUME_HEADER volumeHeader;
    for (UINT64 offset = 0; reader.read(offset, volumeHeader); offset += HP_VOLUME_ALIGNMENT) {
        if (volumeHeader.Signature == EFI_FV_SIGNATURE && volumeHeader.FvLength == range.Size - inner) {
            const HP_RANGE other = { (UINT32)offset, range.Size - inner };
            ranges.push_back(other);
        }
    }
    if (ranges.size() != 2 || !reader.fits(ranges[1].Address, ranges[1].Size))
        ranges.resize(1);
    return true;
}

enum KeySearch {
    KeyMissing, // The image holds no key that could have made the signature
    KeyWrong,   // None of its keys did
    KeyFound
};

// Looks for the public key that the table's own signature opens with, and tells where it is from
static KeySearch findKey(const ParserContext & context, const std::vector<UModelIndex> & tables,
                         const std::string & signature, const UByteArray & data, VerifiedTable & verified,
                         UString & keyPlace)
{
    const TreeModel* model = context.model;
    KeySearch result = KeyMissing;
    for (size_t i = 0; i < context.controllerKeys.size(); i++) {
        const std::string & key = context.controllerKeys[i].first;
        if (key.size() != signature.size())
            continue;
        result = KeyWrong;
        if (controllerSignatureValid(key, signature, data)) {
            verified.key = key;
            keyPlace =
                usprintf("in the controller firmware at base %Xh", model->base(context.controllerKeys[i].second));
            return KeyFound;
        }
    }
    for (size_t i = 0; i < tables.size(); i++) {
        const UByteArray tail = model->tail(tables[i]);
        if ((size_t)tail.size() < signature.size())
            continue;
        const std::string key(tail.constData() + tail.size() - signature.size(), signature.size());
        if (controllerSignatureValid(key, signature, data)) {
            verified.key = key;
            keyPlace = usprintf("in the HP signed range table at base %Xh", model->base(tables[i]));
            return KeyFound;
        }
    }
    if (verified.table.start.Version != 1)
        return result;
    const std::string key(reinterpret_cast<const char*>(builtInKey), sizeof(builtInKey));
    if (!controllerSignatureValid(key, signature, data))
        return result;
    verified.key = key;
    keyPlace = UString("built into this program, the image doesn't hold it");
    return KeyFound;
}

// What a signature covers, in the order it is hashed in, as offsets in the image
struct CoveredRanges {
    CoveredRanges() : diff(0), valid(false), innerTable(false), tooLarge(false) { }

    std::vector<HP_RANGE> ranges; // Empty when the image doesn't hold all of them
    UINT64 diff;                  // What added to an offset gives the address
    bool valid;
    bool innerTable; // Another table lies inside the range
    bool tooLarge;   // Not hashed, as the tables of the image name too much
};

// The image can lack the end of the flash, and then only the table's own place tells the addresses: it stands
// 1000h in front of its first range. A signature that fits proves the ranges, whichever way they were found, but
// one that doesn't fit the ranges found like this proves nothing
static CoveredRanges findCoveredRanges(ParserContext & context, const std::vector<UModelIndex> & tables,
                                       const VerifiedTable & verified, const UINT32 signature)
{
    const UByteArray & image = context.openedImage;
    const HP_RANGE_TABLE_START & start = verified.table.start;
    const std::string stored =
        signatureAt(verified, (UINT32)sizeof(start) + signature * verified.table.start.SignatureSize);
    // Without a volume top file the flash image still ends at 4 GB
    UINT64 imageDiff = context.imageState.addressDiff;
    if (imageDiff >= ADDRESS_SPACE_SIZE)
        imageDiff = ADDRESS_SPACE_SIZE - image.size();
    const UINT64 ownDiff = (UINT64)start.Ranges[HP_FIRST_SIGNED_RANGE].Address
        - HP_RANGE_DISTANCE
        - context.model->base(verified.index);
    std::vector<UINT64> diffs(1, imageDiff);
    if (ownDiff != imageDiff)
        diffs.push_back(ownDiff);

    CoveredRanges covered;
    covered.diff = imageDiff;
    for (size_t i = 0; i < diffs.size(); i++) {
        for (UINT32 variant = 0; variant < 2; variant++) {
            std::vector<HP_RANGE> ranges = signedRanges(verified, signature, variant != 0);
            if (!placeRanges(ranges, diffs[i], image.size()))
                break;
            if (variant != 0 && start.Version != 1) {
                if (!splitRange(context, tables, ranges))
                    break;
                covered.innerTable = true;
            }
            UINT64 size = 0;
            for (size_t j = 0; j < ranges.size(); j++)
                size += ranges[j].Size;
            covered.tooLarge = !context.mayHashJoined(size);
            if (covered.tooLarge)
                return covered;
            UByteArray data;
            for (size_t j = 0; j < ranges.size(); j++)
                data += image.mid(ranges[j].Address, ranges[j].Size);
            covered.valid = controllerSignatureValid(verified.key, stored, data);
            if (covered.valid || (i == 0 && covered.ranges.empty())) {
                covered.ranges = ranges;
                covered.diff = diffs[i];
            }
            if (covered.valid)
                return covered;
        }
    }
    return covered;
}

// Whether another item holds the same table
static bool hasTwin(const TreeModel* model, const std::vector<UModelIndex> & tables, const UModelIndex & index)
{
    for (size_t i = 0; i < tables.size(); i++) {
        if (tables[i] != index
            && model->header(tables[i]) == model->header(index)
            && model->body(tables[i]) == model->body(index))
            return true;
    }
    return false;
}

static UModelIndex signedRangeItem(const TreeModel* model, const UModelIndex & index, const UINT32 signature)
{
    return model->index(HP_FIRST_SIGNED_RANGE + (int)signature, 0, index);
}

static UINT16 hashAlgorithmOf(const HpRangeTable & table)
{
    const bool isRsa2048 = table.start.SignatureSize == HP_RANGE_SIGNATURE_2048;
    return isRsa2048 ? TCG_HASH_ALGORITHM_ID_SHA256 : TCG_HASH_ALGORITHM_ID_SHA384;
}

// Records what the two signatures behind the header cover: the start of the table with the signatures of the
// ranges, and the header. Neither covers the reserved field that the table starts with
static void recordTableSignatures(ParserContext & context, const VerifiedTable & verified, const UINT8 startResult,
                                  const UINT8 headerResult)
{
    const HpRangeTable & table = verified.table;
    const UINT16 algorithm = hashAlgorithmOf(table);
    const UINT32 start = offsetof(HP_RANGE_TABLE_START, Version);
    const UINT32 header = table.headerOffset + (UINT32)offsetof(HP_RANGE_TABLE_HEADER, Version);
    const UINT32 signatures = header + table.layout->headerSize;
    const UINT32 headerSignature = signatures + table.start.SignatureSize;
    const ItemProtection protections[] = {
        { IntegrityMechanisms::HpTableSignature,
          algorithm,
          startResult,
          { start, header - start },
          { signatures, table.start.SignatureSize } },
        { IntegrityMechanisms::HpTableSignature,
          algorithm,
          headerResult,
          { header, table.layout->headerSize },
          { headerSignature, table.size - headerSignature } },
    };
    for (size_t i = 0; i < sizeof(protections) / sizeof(protections[0]); i++)
        context.addOwnProtection(verified.index, protections[i]);
}

// Shows what a signature covers, as addresses like those in the table, and records it
static void addCoveredRanges(ParserContext & context, const VerifiedTable & verified, const UINT32 signature,
                             const CoveredRanges & covered)
{
    const UINT16 algorithm = hashAlgorithmOf(verified.table);
    const UINT8 result = integrityResultOf(covered.valid);
    ItemInfo info;
    context.integrityGroups++;
    context.securityInfo += usprintf("Signature %u covers:\n", signature + 1);
    for (size_t i = 0; i < covered.ranges.size(); i++) {
        const HP_RANGE & place = covered.ranges[i];
        const UINT32 address = (UINT32)(place.Address + covered.diff);
        context.securityInfo += usprintf("Address: %08Xh Size: %Xh\n", address, place.Size);
        info.phrases("Signature covers", usprintf("address %08Xh, size %Xh", address, place.Size));
        context.addIntegrity(verified.index, IntegrityMechanisms::HpRanges, algorithm, result,
                             context.integrityGroups, place.Address, place.Size);
    }
    context.model->addInfoLine(signedRangeItem(context.model, verified.index, signature), info.lines());
}

static ItemInfo verifySignature(ParserContext & context, const VerifiedTable & verified, const UINT32 signature)
{
    const std::vector<UModelIndex> & tables = context.itemsToVerify[ItemLists::HpRangeTables];
    const TreeModel* model = context.model;
    const char* label = signatureLabels[signature];
    const CoveredRanges covered = findCoveredRanges(context, tables, verified, signature);
    ItemInfo info;
    if (covered.tooLarge) {
        info.notVerified(label, "there is too much to hash");
        return info;
    }
    if (covered.ranges.empty()) {
        info.notVerified(label, "a range lies outside of the image");
        return info;
    }

    // Tables with two signatures come in two copies, one in front of each range. Some boards leave the second copy
    // out of this flash and use its place for other data
    const bool isForTwin = signatureCount(verified.table, ByteReader(verified.bytes)) > 1
        && covered.ranges[0].Address != model->base(verified.index) + HP_RANGE_DISTANCE;
    if (!covered.valid && isForTwin && !hasTwin(model, tables, verified.index)) {
        info.notVerified(label, "the image doesn't hold this copy");
        return info;
    }

    addCoveredRanges(context, verified, signature, covered);
    if (!covered.valid && covered.innerTable) {
        // Which other volume is covered is told by its size alone, so a mismatch there proves nothing
        info.phrases(label, UString("invalid, another table lies inside the signed range"));
        return info;
    }
    info.result(label, covered.valid);
    if (!covered.valid) {
        context.msgError(HpMessages::RangeSignatureInvalid,
                         usprintf("Signature %u of the HP signed range table is invalid, opened image may refuse "
                                  "to boot",
                                  signature + 1),
                         signedRangeItem(model, verified.index, signature));
    }
    return info;
}

// The places of the NVRAM stores, which no signature covers
static UString storeLines(const HpRangeTable & table, const ByteReader & reader)
{
    static const char* const storeNames[HP_STORE_COUNT] = { "Variable store", "FTW store", "Spare area" };
    UString lines;
    if (table.layout->storesOffset == 0)
        return lines;
    for (UINT32 i = 0; i < HP_STORE_COUNT; i++) {
        const UINT32 offset = table.layout->storesOffset + i * (UINT32)sizeof(HP_RANGE);
        const HP_RANGE store = headerRange(table, reader, offset);
        if (isRangeUsed(store))
            lines += usprintf("%s: address %08Xh, size %Xh\n", storeNames[i], store.Address, store.Size);
    }
    return lines;
}

static void verifyTable(ParserContext & context, const UModelIndex & index)
{
    TreeModel* model = context.model;
    VerifiedTable verified;
    verified.index = index;
    verified.bytes = model->header(index) + model->body(index) + model->tail(index);
    const ByteReader reader(verified.bytes);
    const HpRangeTable & table = verified.table;
    if (!readTable(reader, 0, verified.table))
        return;
    context.securityInfo += usprintf("HP signed range table found at base %Xh\n", model->base(index));
    context.securityInfo += model->text(index) + UString("\n") + storeLines(table, reader);

    // Two signatures behind the header cover the table itself, so they prove the key and the ranges
    const UINT32 headerStart = table.headerOffset + offsetof(HP_RANGE_TABLE_HEADER, Version);
    const UINT32 headerSize = table.layout->headerSize;
    const std::string startSignature = signatureAt(verified, headerStart + headerSize);
    const std::string headerSignature =
        signatureAt(verified, headerStart + headerSize + table.start.SignatureSize);
    const UINT32 signedStart = offsetof(HP_RANGE_TABLE_START, Version);
    const UByteArray signedData = verified.bytes.mid(signedStart, headerStart - signedStart);
    UString keyPlace;
    const KeySearch keySearch = findKey(context, context.itemsToVerify[ItemLists::HpRangeTables], startSignature,
                                        signedData, verified, keyPlace);
    const bool isValid = keySearch == KeyFound
        && controllerSignatureValid(verified.key, headerSignature, verified.bytes.mid(headerStart, headerSize));
    ItemInfo results;
    if (keySearch == KeyMissing) {
        results.notVerified("Signature", "the image doesn't hold the key");
        recordTableSignatures(context, verified, IntegrityResults::NotVerified, IntegrityResults::NotVerified);
    }
    else {
        results.result("Table signature", isValid);
        const UINT8 startResult = integrityResultOf(keySearch == KeyFound);
        const UINT8 headerResult = integrityResultOf(isValid);
        recordTableSignatures(context, verified, startResult, headerResult);
    }
    model->addInfoLine(index, results.lines());

    const UINT32 signatures = signatureCount(table, reader);
    if (!isValid) {
        const char* reason =
            keySearch == KeyMissing ? "the image doesn't hold the key" : "the table's signature is invalid";
        for (UINT32 i = 0; i < signatures; i++) {
            ItemInfo info;
            info.notVerified(signatureLabels[i], reason);
            model->addInfoLine(signedRangeItem(model, index, i), info.lines());
        }
        context.securityInfo += results.toString() + UString("\n");
        if (keySearch != KeyMissing) {
            context.msgError(HpMessages::RangeTableSignatureInvalid,
                             UString("HP signed range table has an invalid signature of its own"), index);
        }
        return;
    }

    context.securityInfo += UString("Public key: ") + keyPlace + UString("\n");
    for (UINT32 i = 0; i < signatures; i++) {
        const ItemInfo info = verifySignature(context, verified, i);
        model->addInfoLine(index, info.lines());
        model->addInfoLine(signedRangeItem(model, index, i), info.lines());
        results.add(info);
    }
    for (UINT32 i = 0; i < signatures; i++) {
        const UINT32 offset = (UINT32)sizeof(table.start) + i * table.start.SignatureSize;
        context.securityInfo += usprintf("RSA signature %u:", i + 1);
        context.securityInfo += hexBytes(signatureAt(verified, offset), true) + UString("\n");
    }
    context.securityInfo += results.toString() + UString("\n");
}

void verifyHpRangeTables(ParserContext & context)
{
    // Each signature covers megabytes, and the tables are compared with each other
    std::vector<UModelIndex> & tables = context.itemsToVerify[ItemLists::HpRangeTables];
    context.leaveUnverified(tables, MAX_VERIFIED_ITEMS, "Signature", "HP range tables",
                            IntegrityMechanisms::HpTableSignature, TCG_HASH_ALGORITHM_ID_SHA256);
    if (tables.size() > MAX_VERIFIED_ITEMS)
        tables.resize(MAX_VERIFIED_ITEMS);
    for (size_t i = 0; i < tables.size(); i++)
        verifyTable(context, tables[i]);
}
