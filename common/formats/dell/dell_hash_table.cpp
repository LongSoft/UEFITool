/* dell_hash_table.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of Dell's hash tables, called through the table of formats.
 */

#include "dell_hash_table.h"

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <string>
#include <vector>

#include "../../bytereader.h"
#include "../../crypto/sha2.h"
#include "../../iteminfo.h"
#include "../../messages.h"
#include "../../parsercontext.h"
#include "../../records.h"
#include "../../types.h"
#include "../../utility.h"
#include "../formats.h"
#include "../intel/intel_fit.h"

#define DELL_FLASH_SIZE_STEP 0x1000000 // Flashes with a table are a multiple of this

// The upper bits of LastPage count from this
#define LAST_PAGE_BASE  0x100000
#define LAST_PAGE_SHIFT 12

static bool readHeader(const ByteReader & reader, const UINT64 offset, DELL_HASH_TABLE_HEADER & header)
{
    return reader.read(offset, header)
        && header.Signature2 == DELL_HASH_TABLE_SIGNATURE2
        && header.HeaderSize == DELL_HASH_TABLE_HEADER_SIZE;
}

UINT32 dellHashTableSize(RawAreaSearch & search, const UINT32 offset)
{
    DELL_HASH_TABLE_HEADER header;
    const UINT64 headerOffset = (UINT64)offset + DELL_SIGNATURE_SIZE;
    if (!readHeader(search.reader, headerOffset, header))
        return 0;
    if (header.EccOffset < header.HeaderSize || header.EccOffset > DELL_PAGE_SIZE)
        return 0;
    if (header.Size < DELL_PAGE_SIZE
        || header.Size % DELL_PAGE_SIZE != 0
        || !search.reader.fits(headerOffset, header.Size))
        return 0;
    return DELL_SIGNATURE_SIZE + header.Size;
}

UINT32 dellEmptyHashTableSize(RawAreaSearch & search, const UINT32 offset)
{
    DELL_HASH_TABLE_HEADER header;
    if (!readHeader(search.reader, offset, header) || header.Size != sizeof(header))
        return 0;
    return header.Size;
}

static bool isBiosRange(const DELL_HASH_RECORD & record)
{
    const size_t count = sizeof(record.MeVersion) / sizeof(record.MeVersion[0]);
    for (size_t i = 0; i < count; i++) {
        if (record.MeVersion[i] != DELL_NO_ME_VERSION)
            return false;
    }
    return true;
}

static UString meVersion(const DELL_HASH_RECORD & record)
{
    return usprintf("%u.%u.%u.%u", record.MeVersion[0], record.MeVersion[1], record.MeVersion[2],
                    record.MeVersion[3]);
}

static std::string storedHash(const DELL_HASH_RECORD & record)
{
    return std::string(reinterpret_cast<const char*>(record.Hash), sizeof(record.Hash));
}

// How much of a range is hashed, from its start, or 0 when that isn't known. Only a range of one page is ever
// hashed in part, as the header and the partition table of the ME region are
static UINT32 hashedSize(const DELL_HASH_RECORD & record)
{
    const UINT32 lastPageSize = LAST_PAGE_BASE - (record.LastPage >> LAST_PAGE_SHIFT);
    const UINT32 otherBits = record.LastPage & ((1 << LAST_PAGE_SHIFT) - 1);
    if (otherBits != 0 || lastPageSize > DELL_PAGE_SIZE)
        return 0;
    if (lastPageSize == DELL_PAGE_SIZE)
        return record.PageCount * DELL_PAGE_SIZE;
    return record.PageCount == 1 ? lastPageSize : 0;
}

// The records of a table in the bytes of its item
static std::vector<DELL_HASH_RECORD> readRecords(const ByteReader & reader)
{
    std::vector<DELL_HASH_RECORD> records;
    DELL_HASH_TABLE_HEADER header;
    if (!reader.read(DELL_SIGNATURE_SIZE, header))
        return records;
    DELL_HASH_RECORD record;
    UINT64 offset = header.HeaderSize;
    while (offset + sizeof(record) <= header.EccOffset && reader.read(DELL_SIGNATURE_SIZE + offset, record)) {
        if (record.PageCount == 0 || record.PageCount > UINT32_MAX / DELL_PAGE_SIZE)
            break;
        records.push_back(record);
        offset += sizeof(record);
    }
    return records;
}

static UString recordInfo(const DELL_HASH_RECORD & record)
{
    const UINT32 size = record.PageCount * DELL_PAGE_SIZE;
    const UINT32 partSize = hashedSize(record);
    ItemInfo info;
    info.hex("Range offset", record.FlashOffset);
    info.size("Range size", size);
    if (partSize != 0 && partSize != size)
        info.size("Hashed size", partSize);
    if (!isBiosRange(record))
        info.text("ME version", meVersion(record));
    info.text("SHA-256 hash", hexBytes(storedHash(record)));
    return info.toString();
}

USTATUS parseDellHashTable(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                           const UModelIndex & parent)
{
    TreeModel* model = context.model;
    const ByteReader reader(data);
    DELL_HASH_TABLE_HEADER header;
    if (!reader.read(DELL_SIGNATURE_SIZE, header))
        return U_INVALID_PARAMETER;
    const std::vector<DELL_HASH_RECORD> records = readRecords(reader);
    const UINT32 headerSize = DELL_SIGNATURE_SIZE + header.HeaderSize;
    ItemInfo info;
    info.number("Version", header.Version);
    info.number("Range count", records.size());
    const UModelIndex index =
        model->addItem(localOffset, Types::DellHashTable, 0, UString("Dell hash table"), UString(),
                       info.toString(), data.left(headerSize), data.mid(headerSize), UByteArray(), parent);
    if (!context.hasRoomForItems(records.size(), index))
        return U_SUCCESS;
    UINT32 offset = headerSize;
    UINT32 pageCount = 0;
    for (size_t i = 0; i < records.size(); i++) {
        model->addItem(offset, Types::DellHashTableEntry, 0, UString("Flash range"), UString(),
                       recordInfo(records[i]), data.mid(offset, sizeof(records[i])), UByteArray(), UByteArray(),
                       index);
        offset += sizeof(records[i]);
        pageCount += records[i].PageCount;
    }

    const UINT32 eccOffset = DELL_SIGNATURE_SIZE + header.EccOffset;
    if (header.EccOffset < header.Size) {
        if (offset < eccOffset)
            addPadding(model, offset, data.mid(offset, eccOffset - offset), index);
        ItemInfo eccInfo;
        eccInfo.number("Page count", pageCount);
        eccInfo.size("Entry size", sizeof(DELL_PAGE_ECC));
        model->addItem(eccOffset, Types::DellEccTable, 0, UString("Dell page ECC table"), UString(),
                       eccInfo.toString(), UByteArray(), data.mid(eccOffset), UByteArray(), index);
    }
    else if (offset < (UINT32)data.size()) {
        addPadding(model, offset, data.mid(offset), index);
    }
    if (model->inImage(index))
        context.verifyLater(ItemLists::DellHashTables, index);
    return U_SUCCESS;
}

USTATUS parseDellEmptyHashTable(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                                const UModelIndex & parent)
{
    DELL_HASH_TABLE_HEADER header;
    if (!ByteReader(data).read(0, header))
        return U_INVALID_PARAMETER;
    ItemInfo info;
    info.number("Version", header.Version);
    info.number("Range count", 0);
    context.model->addItem(localOffset, Types::DellHashTable, 0, UString("Dell hash table"), UString(),
                           info.toString(), data, UByteArray(), UByteArray(), parent);
    return U_SUCCESS;
}

// What comparing a range with its hash gave
enum RangeResults {
    RangeNotInImage,
    RangeNotHashed, // There is too much to hash
    RangeValid,
    RangeInvalid,
    RangeElsewhere, // The table names the same data at its place in a flash of another size
};

struct DellHashTable {
    UByteArray bytes; // Of the item, with the signature in front
    std::vector<DELL_HASH_RECORD> records;
    std::vector<UINT8> results; // RangeResults
    INT64 flashStart;           // As an offset in the opened image
    bool flashStartKnown;
    bool tooMuchToHash;
};

// The places the start of the flash can have, as offsets in the opened image. An Intel image has it at its start.
// Other images are the end of a flash or of its BIOS region, so the flash or one of the ranges ends with them. A
// table can have ranges for flashes of two sizes. Returns whether the place is certain
static bool findFlashStarts(const ParserContext & context, const UModelIndex & item,
                            const std::vector<DELL_HASH_RECORD> & records, std::vector<INT64> & starts)
{
    const TreeModel* model = context.model;
    for (UModelIndex parent = model->parent(item); parent.isValid(); parent = model->parent(parent)) {
        if (model->type(parent) == Types::Image && model->subtype(parent) == Subtypes::IntelImage) {
            starts.push_back(model->base(parent));
            return true;
        }
    }
    std::vector<UINT64> ends;
    for (size_t i = 0; i < records.size(); i++) {
        if (isBiosRange(records[i]))
            ends.push_back(records[i].FlashOffset + (UINT64)records[i].PageCount * DELL_PAGE_SIZE);
    }
    if (ends.empty())
        return false;
    std::sort(ends.rbegin(), ends.rend());
    const UINT64 flashSize = (ends[0] + DELL_FLASH_SIZE_STEP - 1) / DELL_FLASH_SIZE_STEP * DELL_FLASH_SIZE_STEP;
    ends.push_back(flashSize);
    const INT64 imageEnd = (INT64)context.openedImage.size() / DELL_PAGE_SIZE * DELL_PAGE_SIZE;
    for (size_t i = 0; i < ends.size(); i++) {
        const INT64 start = imageEnd - (INT64)ends[i];
        if (std::find(starts.begin(), starts.end(), start) == starts.end())
            starts.push_back(start);
    }
    return false;
}

static UINT8 verifyRange(ParserContext & context, const INT64 flashStart, const DELL_HASH_RECORD & record)
{
    const UByteArray & image = context.openedImage;
    const INT64 offset = flashStart + record.FlashOffset;
    const UINT64 size = hashedSize(record);
    if (size == 0 || offset < 0 || (UINT64)offset + size > (UINT64)image.size())
        return RangeNotInImage;
    if (!context.takeHashingBudget(size))
        return RangeNotHashed;
    UINT8 hash[SHA256_HASH_SIZE];
    sha256(image.constData() + offset, (size_t)size, hash);
    return memcmp(hash, record.Hash, sizeof(hash)) == 0 ? RangeValid : RangeInvalid;
}

static std::vector<UINT8> verifyBiosRanges(ParserContext & context, const INT64 flashStart,
                                           const std::vector<DELL_HASH_RECORD> & records)
{
    std::vector<UINT8> results(records.size(), RangeNotInImage);
    for (size_t i = 0; i < records.size(); i++) {
        if (isBiosRange(records[i]))
            results[i] = verifyRange(context, flashStart, records[i]);
    }
    return results;
}

static bool hasValidHash(const DellHashTable & table, const std::string & hash)
{
    for (size_t i = 0; i < table.records.size(); i++) {
        if (table.results[i] == RangeValid && storedHash(table.records[i]) == hash)
            return true;
    }
    return false;
}

// The right start of the flash is the one where most hashes of BIOS ranges are valid. Without a valid one nothing
// tells if the image lies there
static void verifyRanges(ParserContext & context, const UModelIndex & item, DellHashTable & table)
{
    std::vector<INT64> starts;
    table.flashStart = 0;
    table.tooMuchToHash = false;
    table.flashStartKnown = findFlashStarts(context, item, table.records, starts);
    table.results.assign(table.records.size(), RangeNotInImage);
    std::ptrdiff_t mostValid = 0;
    for (size_t i = 0; i < starts.size(); i++) {
        const std::vector<UINT8> results = verifyBiosRanges(context, starts[i], table.records);
        const std::ptrdiff_t valid = std::count(results.begin(), results.end(), (UINT8)RangeValid);
        if (std::count(results.begin(), results.end(), (UINT8)RangeNotHashed) != 0)
            table.tooMuchToHash = true;
        if (i == 0 || valid > mostValid) {
            table.results = results;
            table.flashStart = starts[i];
            mostValid = valid;
        }
        if (valid != 0 && std::count(results.begin(), results.end(), (UINT8)RangeInvalid) == 0)
            break;
    }
    if (mostValid != 0)
        table.flashStartKnown = true;
    if (!table.flashStartKnown) {
        table.results.assign(table.records.size(), RangeNotInImage);
        return;
    }

    for (size_t i = 0; i < table.records.size(); i++) {
        if (!isBiosRange(table.records[i]))
            table.results[i] = verifyRange(context, table.flashStart, table.records[i]);
    }
    for (size_t i = 0; i < table.records.size(); i++) {
        if (table.results[i] == RangeInvalid && hasValidHash(table, storedHash(table.records[i])))
            table.results[i] = RangeElsewhere;
    }
}

static UINT8 parityOf(UINT8 byte)
{
    byte ^= byte >> 4;
    byte ^= byte >> 2;
    byte ^= byte >> 1;
    return byte & 1;
}

static DELL_PAGE_ECC computePageEcc(const UByteArray & data)
{
    UINT8 page[DELL_PAGE_SIZE] = { };
    memcpy(page, data.constData(), std::min((size_t)data.size(), sizeof(page)));
    DELL_PAGE_ECC ecc = { };
    for (UINT32 i = 0; i < DELL_PAGE_SIZE; i++) {
        const UINT8 byte = page[i];
        const UINT32 block = i / DELL_ECC_BLOCK_SIZE;
        ecc.BlockXor[i % DELL_ECC_BLOCK_SIZE] ^= byte;
        ecc.Parity[block / 8] ^= parityOf(byte) << block % 8;
        ecc.Sum += (UINT32)byte << i % sizeof(UINT32) * 8;
    }
    return ecc;
}

// Which pages of a range with a wrong hash differ from the ones the table was made for. Says nothing when the
// range is a single page, or when the table doesn't hold the entries of all pages
static ItemInfo changedPages(const DellHashTable & table, const UByteArray & image,
                             const DELL_HASH_RECORD & record)
{
    ItemInfo info;
    const ByteReader reader(table.bytes);
    DELL_HASH_TABLE_HEADER header;
    if (record.PageCount == 1 || !reader.read(DELL_SIGNATURE_SIZE, header))
        return info;
    const UByteArray range = image.mid((UINT32)(table.flashStart + record.FlashOffset), hashedSize(record));
    const UINT64 entries = DELL_SIGNATURE_SIZE + (UINT64)header.EccOffset;
    UINT32 changed = 0;
    UINT32 first = 0;
    for (UINT32 i = 0; i < record.PageCount; i++) {
        DELL_PAGE_ECC stored;
        const UINT64 entry = (UINT64)record.FirstPage + i;
        if (!reader.read(entries + entry * sizeof(stored), stored))
            return info;
        const DELL_PAGE_ECC computed = computePageEcc(range.mid(i * DELL_PAGE_SIZE, DELL_PAGE_SIZE));
        if (memcmp(&computed, &stored, sizeof(stored)) == 0)
            continue;
        if (changed == 0)
            first = record.FlashOffset + i * DELL_PAGE_SIZE;
        changed++;
    }
    UString pages = usprintf("%u of %u", changed, record.PageCount);
    if (changed != 0)
        pages += usprintf(", first at %Xh", first);
    info.text("Pages that differ", pages);
    return info;
}

// Why no range of the table is valid or invalid
static const char* noRangeText(const DellHashTable & table)
{
    if (table.tooMuchToHash)
        return "not verified, there is too much to hash";
    return "not verified, no range fits the image";
}

static const char* resultText(const DellHashTable & table, const size_t number)
{
    const DELL_HASH_RECORD & record = table.records[number];
    if (!table.flashStartKnown)
        return noRangeText(table);
    if (hashedSize(record) == 0)
        return "not verified, the size of the hashed data isn't known";
    switch (table.results[number]) {
        case RangeValid:     return "valid";
        case RangeInvalid:   return isBiosRange(record) ? "invalid" : "invalid, the image has other ME data";
        case RangeElsewhere: return "not verified, the data belongs to another entry";
        case RangeNotHashed: return "not verified, there is too much to hash";
    }
    return "not verified, the image doesn't hold the range";
}

// The ranges of the ME are the header of its region, its partition table and its boot partition, and the table was
// made for one version of them. An image can have another one, so a wrong hash is only a warning for these ranges
static void addRangeMessage(ParserContext & context, const DELL_HASH_RECORD & record, const UModelIndex & entry)
{
    if (isBiosRange(record)) {
        context.msgError(
            DellMessages::RangeHashInvalid,
            usprintf("Range at flash offset %Xh in the Dell hash table has an invalid hash", record.FlashOffset),
            entry);
        return;
    }
    context.msgWarning(
        DellMessages::MeRangeHashInvalid,
        usprintf("ME range at flash offset %Xh in the Dell hash table has an invalid hash", record.FlashOffset),
        entry);
}

// Records the range, unless it is one of the ME with other data
static void addHashedRange(ParserContext & context, const UModelIndex & item, const DellHashTable & table,
                           const size_t number)
{
    const DELL_HASH_RECORD & record = table.records[number];
    const bool valid = table.results[number] == RangeValid;
    if (!valid && !isBiosRange(record))
        return;
    const UINT32 offset = (UINT32)(table.flashStart + record.FlashOffset);
    const UINT8 result = integrityResultOf(valid);
    context.integrityGroups++;
    context.addIntegrity(item, IntegrityMechanisms::DellRanges, TCG_HASH_ALGORITHM_ID_SHA256, result,
                         context.integrityGroups, offset, hashedSize(record));
}

static void showRange(ParserContext & context, const UModelIndex & item, const DellHashTable & table,
                      const size_t number)
{
    const DELL_HASH_RECORD & record = table.records[number];
    const UINT8 result = table.results[number];
    const UModelIndex entry = context.model->index((int)number, 0, item);
    ItemInfo info;
    info.text("Hash", UString(resultText(table, number)));
    if (result == RangeInvalid)
        info.add(changedPages(table, context.openedImage, record));
    context.model->addInfoLine(entry, info.toString());

    const UINT32 size = record.PageCount * DELL_PAGE_SIZE;
    context.securityInfo += usprintf("Flash offset: %08Xh Size: %Xh", record.FlashOffset, size);
    if (!isBiosRange(record))
        context.securityInfo += UString(" ME version: ") + meVersion(record);
    ItemInfo hashInfo;
    hashInfo.text("SHA-256 hash", hexBytes(storedHash(record)));
    context.securityInfo += UString("\n") + hashInfo.toString() + info.toString();
    if (result == RangeInvalid)
        addRangeMessage(context, record, entry);
    if (result == RangeValid || result == RangeInvalid)
        addHashedRange(context, item, table, number);
}

static const char* biosRangesText(const DellHashTable & table)
{
    bool verified = false;
    for (size_t i = 0; i < table.records.size(); i++) {
        if (!isBiosRange(table.records[i]))
            continue;
        if (table.results[i] == RangeInvalid)
            return "invalid";
        verified = verified || table.results[i] == RangeValid;
    }
    return verified ? "valid" : noRangeText(table);
}

static void verifyHashTable(ParserContext & context, const UModelIndex & item)
{
    DellHashTable table;
    table.bytes = context.model->header(item) + context.model->body(item);
    table.records = readRecords(ByteReader(table.bytes));
    verifyRanges(context, item, table);
    verifyDellSignature(context, item);
    for (size_t i = 0; i < table.records.size(); i++)
        showRange(context, item, table, i);
    ItemInfo info;
    info.text("BIOS ranges", UString(biosRangesText(table)));
    context.model->addInfoLine(item, info.toString());
    context.securityInfo += info.toString() + UString("\n");
}

void verifyDellHashTables(ParserContext & context)
{
    const std::vector<UModelIndex> & tables = context.itemsToVerify[ItemLists::DellHashTables];
    for (size_t i = 0; i < tables.size() && i < MAX_VERIFIED_ITEMS; i++)
        verifyHashTable(context, tables[i]);
    context.leaveUnverified(tables, MAX_VERIFIED_ITEMS, "Hashes", "Dell hash tables",
                            IntegrityMechanisms::DellRanges, TCG_HASH_ALGORITHM_ID_SHA256);
}
