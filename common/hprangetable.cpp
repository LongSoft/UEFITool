/* hprangetable.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of HP's signed range tables and the checks of their signatures. The key is in the embedded controller
 firmware, so the checks wait until the whole image is parsed.
 */

#include "hprangetable.h"

#include <cstddef>
#include <string>
#include <vector>

#include "bytereader.h"
#include "controllerfirmware.h"
#include "ffsparser.h"
#include "intel_fit.h"
#include "messagenumbers.h"
#include "types.h"
#include "utility.h"

// Where the versions differ. The offsets count from the start of the header, and an offset of 0 marks a range the
// version doesn't have. The ranges a signature covers besides its own stand in the order they are hashed in
struct HpRangeTableLayout {
    UINT32 version;
    UINT32 signatureSize;
    UINT32 headerSize;
    UINT32 biosVersionOffsets[3];
    UINT32 signedOffsets[4];
    UINT32 storesOffset;
};

// clang-format off
static const HpRangeTableLayout hpRangeTableLayouts[] = {
    { 1, 0x100, 0x140, { 0x2E, 0x28, 0x2A }, { 0x38, 0x48,  0x50,  0     }, 0 },
    { 2, 0x100, 0x140, { 0x2E, 0x28, 0x2A }, { 0x49, 0x12E, 0x11E, 0x126 }, 0xC2 },
    { 3, 0x180, 0x336, { 0x34, 0x28, 0x2C }, { 0x79, 0x17E, 0x16E, 0x176 }, 0xF2 },
};
// clang-format on

// Behind the header follow the signatures of the table's start and of the header, and then their public key. Some
// tables have one more signature in place of the key, and what it covers isn't known
#define HP_RANGE_TABLE_LAST_SIGNATURES 3

// HP's public keys for the tables of version 1, as the controller firmware holds them, for images without a key
static const UINT8 hpRangeTableKeys[][0x100] = {
    {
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
    },
    {
        0x79, 0x9F, 0xEA, 0x74, 0xCF, 0x0B, 0xE3, 0xCC, 0xE2, 0xBB, 0x9F, 0x0F, 0xA6, 0x87, 0x6A, 0x2E, 0xCE, 0xF1,
        0x74, 0x86, 0xEE, 0x38, 0xBA, 0x79, 0x18, 0x6A, 0xB0, 0x17, 0x52, 0xB0, 0xB8, 0x46, 0x10, 0xF4, 0xFA, 0x2D,
        0xEF, 0x3E, 0x35, 0xD5, 0x51, 0x50, 0x45, 0xDC, 0x93, 0xCF, 0x09, 0x63, 0x32, 0x63, 0x8D, 0x7A, 0x73, 0xE9,
        0xB8, 0xE4, 0x04, 0x91, 0x25, 0x23, 0x23, 0xB9, 0x5C, 0x6F, 0x12, 0xA2, 0x24, 0xC7, 0x0B, 0xA3, 0x5F, 0x1D,
        0x6E, 0x03, 0x07, 0x8B, 0x3A, 0x2F, 0xA5, 0xEE, 0xFE, 0x01, 0xA0, 0x6E, 0x3F, 0xED, 0xF8, 0xA0, 0x70, 0x55,
        0x13, 0x94, 0xD7, 0xC8, 0x61, 0xD8, 0xB0, 0x7C, 0x6B, 0xE0, 0xF4, 0xCD, 0x42, 0x82, 0xA1, 0x28, 0x5E, 0x36,
        0xCD, 0x63, 0xE2, 0x14, 0x8D, 0x37, 0x2E, 0x07, 0x27, 0x8A, 0xD1, 0x63, 0x88, 0x7C, 0x3D, 0xBD, 0xC0, 0x0F,
        0x3A, 0xA6, 0xB6, 0x8E, 0xF6, 0x13, 0x4F, 0x48, 0x4D, 0xB9, 0x69, 0x8C, 0x2D, 0x5D, 0xDF, 0x91, 0xFB, 0x24,
        0xC7, 0xEE, 0x31, 0xA7, 0x03, 0xF9, 0x03, 0x75, 0xAE, 0x63, 0xF3, 0x8F, 0xEA, 0x4B, 0x54, 0x01, 0xA2, 0x0D,
        0xD5, 0x9D, 0x33, 0xF3, 0x7C, 0xAA, 0xAD, 0xBE, 0xFD, 0x88, 0x74, 0x73, 0x86, 0x41, 0x74, 0xF9, 0x24, 0xB6,
        0x9C, 0xF7, 0x87, 0x16, 0xBA, 0x02, 0x6C, 0x4B, 0x79, 0x6E, 0x15, 0x96, 0x00, 0x04, 0xD4, 0x0E, 0x60, 0x5B,
        0x59, 0xB4, 0x76, 0x1C, 0xA7, 0x0D, 0xDA, 0xAC, 0x0C, 0x7C, 0xFE, 0x10, 0x51, 0x39, 0x3A, 0xC6, 0x4D, 0x36,
        0xBB, 0x9E, 0xE8, 0x2F, 0x98, 0x7C, 0xFA, 0x81, 0x25, 0x5C, 0x78, 0x42, 0x7A, 0x4F, 0x17, 0x12, 0xDF, 0x0A,
        0xD0, 0x9D, 0x02, 0x7B, 0xBD, 0xDB, 0x81, 0x21, 0xF7, 0x51, 0x87, 0x43, 0x7C, 0x97, 0xA4, 0x89, 0x14, 0xCC,
        0x50, 0xDB, 0x74, 0xD5,
    },
};

struct HpRangeTable {
    const HpRangeTableLayout* layout;
    HP_RANGE_TABLE_START start;
    HP_RANGE_TABLE_HEADER header;
    UINT32 headerOffset;
    UINT32 size;
};

static bool readHpRangeTable(const ByteReader & reader, const UINT32 offset, HpRangeTable & table)
{
    // The search asks this at every zero, so the version rules out the most first
    UINT32 version = 0;
    if (!reader.read((UINT64)offset + offsetof(HP_RANGE_TABLE_START, Version), version))
        return false;
    table.layout = NULL;
    for (size_t i = 0; i < sizeof(hpRangeTableLayouts) / sizeof(hpRangeTableLayouts[0]); i++) {
        if (hpRangeTableLayouts[i].version == version)
            table.layout = &hpRangeTableLayouts[i];
    }
    if (!table.layout || !reader.read(offset, table.start))
        return false;

    const UINT32 signatureSize = table.layout->signatureSize;
    table.headerOffset = sizeof(table.start) + 2 * signatureSize;
    table.size = table.headerOffset
        + offsetof(HP_RANGE_TABLE_HEADER, Version)
        + table.layout->headerSize
        + HP_RANGE_TABLE_LAST_SIGNATURES * signatureSize;
    return table.start.Reserved == 0
        && table.start.Reserved2 == 0
        && table.start.SignatureSize == signatureSize
        && reader.read((UINT64)offset + table.headerOffset, table.header)
        && table.header.HeaderSize == table.layout->headerSize
        && table.header.HeaderOffset == table.headerOffset + offsetof(HP_RANGE_TABLE_HEADER, HeaderOffset)
        && reader.fits(offset, table.size);
}

UINT32 hpRangeTableSize(const UByteArray & data, const UINT32 offset)
{
    HpRangeTable table;
    return readHpRangeTable(ByteReader(data), offset, table) ? table.size : 0;
}

static bool isRangeUsed(const HP_RANGE & range)
{
    return range.Address != HP_RANGE_UNUSED_ADDRESS && range.Size != 0;
}

// A range the header holds at the given offset, which is unused when the version has none there
static HP_RANGE hpHeaderRange(const HpRangeTable & table, const ByteReader & reader, const UINT32 offset)
{
    HP_RANGE range = { HP_RANGE_UNUSED_ADDRESS, 0 };
    if (offset != 0)
        (void)reader.read((UINT64)table.headerOffset + offset, range);
    return range;
}

static bool hasSecondSignature(const HpRangeTable & table, const UByteArray & bytes)
{
    const UINT32 size = table.layout->signatureSize;
    return bytes.mid(sizeof(table.start) + size, size) != UByteArray((int)size, '\xFF')
        && isRangeUsed(table.start.Ranges[3]);
}

// The ranges at the start of the table are items. The header behind the signatures holds more of them between
// fields that aren't known, so those are only listed with the signature that covers them
USTATUS FfsParser::parseHpRangeTable(const UByteArray & bytes, const UINT32 localOffset,
                                     const UModelIndex & parent)
{
    const ByteReader reader(bytes);
    HpRangeTable table;
    if (!readHpRangeTable(reader, 0, table))
        return U_INVALID_PARAMETER;

    std::string platform;
    for (size_t i = 0; i < sizeof(table.header.Platform); i++) {
        const char c = table.header.Platform[i];
        if (c < ' ' || c > '~')
            break;
        platform += c;
    }
    // The newest BIOS versions have three parts, the older ones leave the first out
    UINT16 parts[3] = { };
    for (size_t i = 0; i < 3; i++)
        (void)reader.read((UINT64)table.headerOffset + table.layout->biosVersionOffsets[i], parts[i]);
    const UString version =
        (parts[0] != 0 ? usprintf("%02u.", parts[0]) : UString()) + usprintf("%02u.%02u", parts[1], parts[2]);

    const UString info = usprintf("Version: %u\n", table.start.Version)
        + UString("Platform: ")
        + UString(platform.c_str())
        + UString("\nBIOS version: ")
        + version
        + usprintf("\nDate: %02u.%02u.%04u", table.header.Day, table.header.Month, table.header.Year);
    const ItemFixedState fixed = fixedStateInRawArea(model, parent);
    const UINT32 rangesOffset = offsetof(HP_RANGE_TABLE_START, Ranges);
    const UModelIndex index = model->addItem(
        localOffset, Types::DirectoryTable, Subtypes::HpRangeTable, UString("HP signed range table"),
        UString(platform.c_str()) + UString(" ") + version, info, bytes.left(rangesOffset),
        bytes.mid(rangesOffset, sizeof(table.start.Ranges)), bytes.mid(sizeof(table.start)), fixed, parent);
    const UINT32 signatures = hasSecondSignature(table, bytes) ? 2 : 1;
    for (UINT32 i = 0; i < 4; i++) {
        const HP_RANGE & range = table.start.Ranges[i];
        const UINT32 offset = rangesOffset + i * (UINT32)sizeof(range);
        const bool isSigned = i >= 2 && i - 2 < signatures;
        model->addItem(
            offset, Types::DirectoryTableEntry, Subtypes::HpRangeTable,
            UString(isSigned                 ? "Signed flash range"
                        : isRangeUsed(range) ? "Flash range"
                                             : "Unused flash range"),
            UString(),
            usprintf("Range address: %08Xh\nRange size: %Xh (%u)", range.Address, range.Size, range.Size),
            bytes.mid(offset, sizeof(range)), UByteArray(), UByteArray(), fixed, index);
    }
    if (model->inImage(index) && hpRangeTables.size() < MAX_HP_RANGE_TABLES)
        hpRangeTables.push_back(index);
    return U_SUCCESS;
}

// The ranges that a signature covers, in the order they are hashed in. No field tells whether a signature of
// version 1 covers the last range of the header too
static std::vector<HP_RANGE> hpSignedRanges(const HpRangeTable & table, const UByteArray & bytes,
                                            const UINT32 signature, const bool lastRange)
{
    const ByteReader reader(bytes);
    std::vector<HP_RANGE> ranges(1, table.start.Ranges[2 + signature]);
    std::vector<HP_RANGE> others;
    for (size_t i = 0; i < 4; i++)
        others.push_back(hpHeaderRange(table, reader, table.layout->signedOffsets[i]));

    size_t count = 0;
    if (table.start.Version == 1) {
        // The table of the main area repeats its first two ranges, and covers nothing else
        const HP_RANGE* own = table.start.Ranges;
        if (own[0].Address != own[2].Address || own[0].Size != own[2].Size)
            count = lastRange ? 3 : 2;
    }
    else if (hasSecondSignature(table, bytes)
             || (UINT64)table.start.Ranges[2].Address + table.start.Ranges[2].Size == others[0].Address) {
        // The PSP and BIOS directories and the page with the pointers to them are covered when both are there
        count = isRangeUsed(others[2]) && isRangeUsed(others[3]) ? 4 : 1;
    }
    for (size_t i = 0; i < count; i++) {
        if (isRangeUsed(others[i]))
            ranges.push_back(others[i]);
    }
    return ranges;
}

// Turns addresses into offsets in the image, and returns whether the image holds all the ranges
static bool placeHpRanges(std::vector<HP_RANGE> & ranges, const UINT64 diff, const UINT64 imageSize)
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
bool FfsParser::splitHpRange(std::vector<HP_RANGE> & ranges) const
{
    if (ranges.size() != 1)
        return false;
    const HP_RANGE range = ranges[0];
    UINT32 inner = range.Size;
    for (size_t i = 0; i < hpRangeTables.size(); i++) {
        const UINT32 tableBase = model->base(hpRangeTables[i]);
        if (tableBase > range.Address && tableBase - range.Address < inner)
            inner = tableBase - range.Address;
    }
    if (inner == range.Size)
        return false;

    const ByteReader reader(openedImage);
    ranges[0].Size = inner;
    EFI_FIRMWARE_VOLUME_HEADER volumeHeader;
    for (UINT64 offset = 0; reader.read(offset, volumeHeader); offset += 0x1000) {
        if (volumeHeader.Signature == EFI_FV_SIGNATURE && volumeHeader.FvLength == range.Size - inner) {
            const HP_RANGE other = { (UINT32)offset, range.Size - inner };
            ranges.push_back(other);
        }
    }
    if (ranges.size() != 2 || !reader.fits(ranges[1].Address, ranges[1].Size))
        ranges.resize(1);
    return true;
}

// The public key that the table's own signature opens with, and where it is from
bool FfsParser::findHpRangeTableKey(const std::string & signature, const UByteArray & data, const UINT32 version,
                                    std::string & key, UString & place) const
{
    bool keyInImage = false;
    for (size_t i = 0; i < controllerKeys.size(); i++) {
        if (controllerKeys[i].first.size() != signature.size())
            continue;
        keyInImage = true;
        if (controllerSignatureValid(controllerKeys[i].first, signature, data)) {
            key = controllerKeys[i].first;
            place = usprintf("in the controller firmware at base %Xh", model->base(controllerKeys[i].second));
            return true;
        }
    }
    for (size_t i = 0; i < hpRangeTables.size(); i++) {
        const UByteArray tail = model->tail(hpRangeTables[i]);
        if ((size_t)tail.size() < signature.size())
            continue;
        const std::string last(tail.constData() + tail.size() - signature.size(), signature.size());
        if (controllerSignatureValid(last, signature, data)) {
            key = last;
            place = usprintf("in the HP signed range table at base %Xh", model->base(hpRangeTables[i]));
            return true;
        }
    }
    for (size_t i = 0; version == 1 && i < sizeof(hpRangeTableKeys) / sizeof(hpRangeTableKeys[0]); i++) {
        const std::string known(reinterpret_cast<const char*>(hpRangeTableKeys[i]), sizeof(hpRangeTableKeys[i]));
        if (controllerSignatureValid(known, signature, data)) {
            key = known;
            place = UString("built into this program, the image doesn't hold it");
            return true;
        }
    }
    return keyInImage;
}

void FfsParser::checkHpRangeTables(const UModelIndex & index)
{
    // Without a volume top file the flash image still ends at 4 GB
    const UINT64 imageDiff =
        imageState.addressDiff < 0x100000000ULL ? imageState.addressDiff : 0x100000000ULL - openedImage.size();
    for (size_t i = 0; i < hpRangeTables.size(); i++) {
        const UModelIndex & item = hpRangeTables[i];
        const UByteArray bytes = model->header(item) + model->body(item) + model->tail(item);
        const ByteReader reader(bytes);
        HpRangeTable table;
        if (!readHpRangeTable(reader, 0, table))
            continue;
        securityInfo += usprintf("HP signed range table found at base %Xh\n", model->base(item))
            + model->text(item)
            + UString("\n");
        static const char* const storeNames[] = { "Variable store", "FTW store", "Spare area" };
        for (UINT32 j = 0; table.layout->storesOffset != 0 && j < 3; j++) {
            const HP_RANGE store =
                hpHeaderRange(table, reader, table.layout->storesOffset + j * (UINT32)sizeof(HP_RANGE));
            if (isRangeUsed(store))
                securityInfo +=
                    usprintf("%s: address %08Xh, size %Xh\n", storeNames[j], store.Address, store.Size);
        }

        // Two signatures behind the header cover the table itself, so they prove the key and the ranges
        const UINT32 signatureSize = table.layout->signatureSize;
        const UINT32 headerStart = table.headerOffset + offsetof(HP_RANGE_TABLE_HEADER, Version);
        const UINT32 headerEnd = headerStart + table.layout->headerSize;
        const std::string startSignature(bytes.constData() + headerEnd, signatureSize);
        const std::string headerSignature(bytes.constData() + headerEnd + signatureSize, signatureSize);
        const UINT32 signatures = hasSecondSignature(table, bytes) ? 2 : 1;
        std::string key;
        UString keyPlace;
        UString result;
        if (!findHpRangeTableKey(startSignature, bytes.mid(sizeof(UINT32), headerStart - sizeof(UINT32)),
                                 table.start.Version, key, keyPlace)) {
            result = UString("Signature: not verified, the image doesn't hold the key");
            model->addInfoLine(item, result);
            for (UINT32 j = 0; j < signatures; j++)
                model->addInfoLine(model->index(2 + (int)j, 0, item),
                                   usprintf("Signature %u: not verified, the image doesn't hold the key", j + 1));
            securityInfo += result + UString("\n\n");
            continue;
        }
        const bool tableValid = !key.empty()
            && controllerSignatureValid(key, headerSignature, bytes.mid(headerStart, headerEnd - headerStart));
        result = UString("Table signature: ") + UString(tableValid ? "valid" : "invalid");
        model->addInfoLine(item, result);
        if (!tableValid) {
            for (UINT32 j = 0; j < signatures; j++)
                model->addInfoLine(
                    model->index(2 + (int)j, 0, item),
                    usprintf("Signature %u: not verified, the table's signature is invalid", j + 1));
            securityInfo += result + UString("\n\n");
            msgError(HpMessages::RangeTableSignatureInvalid,
                     UString("HP signed range table has an invalid signature of its own"), item);
            continue;
        }
        securityInfo += UString("Public key: ") + keyPlace + UString("\n");

        UString results = result + UString("\n");
        for (UINT32 j = 0; j < signatures; j++) {
            result = checkHpRangeSignature(index, item, table, bytes, j, key, imageDiff);
            model->addInfoLine(item, result);
            model->addInfoLine(model->index(2 + (int)j, 0, item), result);
            results += result + UString("\n");
        }
        for (UINT32 j = 0; j < signatures; j++) {
            const std::string stored(bytes.constData() + sizeof(table.start) + j * signatureSize, signatureSize);
            securityInfo += usprintf("RSA signature %u:", j + 1) + hexBytes(stored, true) + UString("\n");
        }
        securityInfo += results + UString("\n");
    }
}

UString FfsParser::checkHpRangeSignature(const UModelIndex & index, const UModelIndex & item,
                                         const HpRangeTable & table, const UByteArray & bytes,
                                         const UINT32 signature, const std::string & key, const UINT64 imageDiff)
{
    const UINT32 signatureSize = table.layout->signatureSize;
    const std::string stored(bytes.constData() + sizeof(table.start) + signature * signatureSize, signatureSize);
    const UString name = usprintf("Signature %u: ", signature + 1);

    // The image can lack the end of the flash, and then only the table's own place tells the addresses: it stands
    // 1000h in front of its first range. A signature that fits proves the ranges, whichever way they were found,
    // but one that doesn't fit the ranges found like this proves nothing
    const UINT64 ownDiff = (UINT64)table.start.Ranges[2].Address - HP_RANGE_DISTANCE - model->base(item);
    const UINT64 diffs[] = { imageDiff, ownDiff };
    std::vector<HP_RANGE> covered;
    UINT64 coveredDiff = imageDiff;
    bool valid = false;
    bool innerTable = false;
    for (size_t i = 0; !valid && i < (ownDiff != imageDiff ? 2U : 1U); i++) {
        for (int variant = 0; !valid && variant < 2; variant++) {
            std::vector<HP_RANGE> ranges = hpSignedRanges(table, bytes, signature, variant != 0);
            if (!placeHpRanges(ranges, diffs[i], openedImage.size()))
                break;
            const bool split = variant != 0 && table.start.Version != 1 && splitHpRange(ranges);
            if (variant != 0 && table.start.Version != 1 && !split)
                break;
            innerTable = innerTable || split;
            UByteArray data;
            for (size_t j = 0; j < ranges.size(); j++)
                data += openedImage.mid(ranges[j].Address, ranges[j].Size);
            valid = controllerSignatureValid(key, stored, data);
            if (valid || (i == 0 && covered.empty())) {
                covered = ranges;
                coveredDiff = diffs[i];
            }
        }
    }
    if (covered.empty())
        return name + UString("not verified, a range lies outside of the image");

    // Tables with two signatures come in two copies, one in front of each range. Some boards leave the second copy
    // out of this flash and use its place for other data
    if (!valid
        && hasSecondSignature(table, bytes)
        && covered[0].Address != model->base(item) + HP_RANGE_DISTANCE) {
        bool twin = false;
        for (size_t i = 0; i < hpRangeTables.size(); i++)
            twin = twin
                || (hpRangeTables[i] != item
                    && model->header(hpRangeTables[i]) == model->header(item)
                    && model->body(hpRangeTables[i]) == model->body(item));
        if (!twin)
            return name + UString("not verified, the image doesn't hold this copy");
    }

    // The addresses as the table gives them, in the order they are hashed in
    const UINT32 group = ++integrityGroups;
    const UINT16 algorithm = signatureSize == 0x100 ? TCG_HASH_ALGORITHM_ID_SHA256 : TCG_HASH_ALGORITHM_ID_SHA384;
    const UModelIndex rangeIndex = model->index(2 + (int)signature, 0, item);
    securityInfo += usprintf("Signature %u covers:\n", signature + 1);
    for (size_t i = 0; i < covered.size(); i++) {
        const UINT32 address = (UINT32)(covered[i].Address + coveredDiff);
        securityInfo += usprintf("Address: %08Xh Size: %Xh\n", address, covered[i].Size);
        model->addInfoLine(rangeIndex,
                           usprintf("Signature covers: address %08Xh, size %Xh", address, covered[i].Size));
        addIntegrity(item, IntegrityMechanisms::HpRanges, algorithm,
                     valid ? IntegrityResults::Valid : IntegrityResults::Invalid, group, covered[i].Address,
                     covered[i].Size);
        PROTECTED_RANGE range = { };
        range.Offset = covered[i].Address;
        range.Size = covered[i].Size;
        range.AlgorithmId = algorithm;
        range.Type = PROTECTED_RANGE_VENDOR_SIGNED_HP;
        range.Source = item;
        markProtectedRange(index, range);
    }
    if (valid)
        return name + UString("valid");
    // Which other volume is covered is told by its size alone, so a mismatch there proves nothing
    if (innerTable)
        return name + UString("invalid, another table lies inside the signed range");
    msgError(HpMessages::RangeSignatureInvalid,
             usprintf("Signature %u of the HP signed range table is invalid, opened image may refuse to boot",
                      signature + 1),
             rangeIndex);
    return name + UString("invalid");
}
