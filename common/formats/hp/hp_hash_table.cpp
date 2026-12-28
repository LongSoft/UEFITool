/* hp_hash_table.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of HP's tables of flash hashes, called through the table of formats.
 */

#include "hp_hash_table.h"

#include <cstring>
#include <string>
#include <vector>

#include "../../bytereader.h"
#include "../../iteminfo.h"
#include "../../messages.h"
#include "../../parsercontext.h"
#include "../../types.h"
#include "../../utility.h"
#include "../formats.h"

// {B73FE497-B92E-416E-8326-45AD0D270091}, big-endian
static const UByteArray firstRangeGuid("\xB7\x3F\xE4\x97\xB9\x2E\x41\x6E\x83\x26\x45\xAD\x0D\x27\x00\x91",
                                       sizeof(EFI_GUID));

// {A881D567-6CB0-4EEE-8435-2E72D33E45B5}, big-endian
static const UByteArray driversRangeGuid("\xA8\x81\xD5\x67\x6C\xB0\x4E\xEE\x84\x35\x2E\x72\xD3\x3E\x45\xB5",
                                         sizeof(EFI_GUID));

UINT32 hpHashTableSize(RawAreaSearch & search, const UINT32 offset)
{
    const ByteReader & reader = search.reader;
    HP_HASH_TABLE_HEADER header;
    HP_HASH_TABLE_ENTRY entry;
    if (!reader.read(offset, header) || !reader.read((UINT64)offset + sizeof(header), entry))
        return 0;
    const bool isHeader = header.Reserved == 0 && header.Version == HP_HASH_TABLE_VERSION && header.Reserved2 == 0;
    if (!isHeader || memcmp(entry.Guid, firstRangeGuid.constData(), sizeof(entry.Guid)) != 0)
        return 0;
    UINT32 size = sizeof(header);
    for (UINT32 i = 0; i < HP_HASH_TABLE_MAX_ENTRIES; i++) {
        if (!reader.read((UINT64)offset + size, entry) || entry.Used != HP_HASH_TABLE_ENTRY_USED)
            break;
        size += sizeof(entry);
    }
    return size == sizeof(header) ? 0 : size;
}

static bool isAddress(const HP_HASH_TABLE_ENTRY & entry)
{
    return entry.Address >= HP_HASH_TABLE_MIN_ADDRESS;
}

static UString rangeGuid(const HP_HASH_TABLE_ENTRY & entry)
{
    EFI_GUID guid;
    memcpy(&guid, entry.Guid, sizeof(guid));
    guid.Data1 = bigEndian32(entry.Guid);
    const UINT32 middle = bigEndian32(entry.Guid + offsetof(EFI_GUID, Data2));
    guid.Data2 = (UINT16)(middle >> 16);
    guid.Data3 = (UINT16)middle;
    return guidToUString(guid, false);
}

static ItemInfo entryInfo(const HP_HASH_TABLE_ENTRY & entry)
{
    const char* const label = isAddress(entry) ? "Range address" : "Range flash offset";
    ItemInfo info;
    info.hex(label, entry.Address, 8);
    info.size("Range size", entry.Size);
    info.text("Range GUID", rangeGuid(entry));
    return info;
}

USTATUS parseHpHashTable(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                         const UModelIndex & parent)
{
    TreeModel* model = context.model;
    const UINT32 headerSize = sizeof(HP_HASH_TABLE_HEADER);
    const UINT32 entrySize = sizeof(HP_HASH_TABLE_ENTRY);
    const UByteArray body = data.mid((int)headerSize);
    const ByteReader reader(body);
    const UINT32 count = (UINT32)body.size() / entrySize;
    ItemInfo info;
    info.number("Range count", count);
    const UModelIndex index =
        model->addItem(localOffset, Types::HpHashTable, 0, UString("HP flash hash table"), UString(),
                       info.toString(), data.left((int)headerSize), body, UByteArray(), parent);
    for (UINT32 i = 0; i < count; i++) {
        HP_HASH_TABLE_ENTRY entry;
        if (!reader.read((UINT64)i * entrySize, entry))
            return U_INVALID_PARAMETER;
        model->addItem(headerSize + i * entrySize, Types::HpHashTableEntry, 0, UString("Flash range"),
                       rangeGuid(entry), entryInfo(entry).toString(), UByteArray(),
                       body.mid((int)(i * entrySize), (int)entrySize), UByteArray(), index);
    }
    if (model->inImage(index))
        context.verifyLater(ItemLists::HpHashTables, index);
    return U_SUCCESS;
}

// What a range is as bytes of the opened image. One given by its offset in the flash is where it should be only if
// the image starts where the flash does, as that of an AMD machine has to
struct PlacedRange {
    UINT64 offset;
    bool certain;
};

static PlacedRange placeRange(const ParserContext & context, const UModelIndex & table,
                              const HP_HASH_TABLE_ENTRY & entry)
{
    if (!isAddress(entry)) {
        const PlacedRange range = { entry.Address,
                                    context.addressEncoding(table) == ReferenceEncodings::AmdPhysicalAddress };
        return range;
    }
    // An address in front of the image wraps around, and any address does when the place of the image isn't known,
    // so the range doesn't fit into the image
    const PlacedRange range = { (UINT64)entry.Address - context.imageState.addressDiff, true };
    return range;
}

// Other ranges, such as those with the parts of the PSP, can hold anything
static bool isVolumeRange(const HP_HASH_TABLE_ENTRY & entry)
{
    const UByteArray guid(reinterpret_cast<const char*>(entry.Guid), sizeof(entry.Guid));
    return guid == firstRangeGuid || guid == driversRangeGuid;
}

// A copy of the BIOS in another chip can have a volume at another place than the flash of the machine. The range
// is there when no volume begins at its own place and only one has its size. Its hash has no say in that, as a
// changed volume with an intact copy would look fine
static bool findMovedRange(const TreeModel* model, const HP_HASH_TABLE_ENTRY & entry,
                           const std::vector<UModelIndex> & volumes, UINT64 & offset)
{
    if (!isVolumeRange(entry))
        return false;
    size_t count = 0;
    UINT32 base = 0;
    for (size_t i = 0; i < volumes.size(); i++) {
        if (model->base(volumes[i]) == offset)
            return false;
        if (model->fullSize(volumes[i]) != entry.Size)
            continue;
        base = model->base(volumes[i]);
        count++;
    }
    if (count != 1)
        return false;
    offset = base;
    return true;
}

static ItemInfo verifyEntry(ParserContext & context, const UModelIndex & table, const UModelIndex & item,
                            const HP_HASH_TABLE_ENTRY & entry, const std::vector<UModelIndex> & volumes)
{
    const char* const label = "Hash";
    PlacedRange range = placeRange(context, table, entry);
    ItemInfo info;
    if (entry.Size == 0 || !ByteReader(context.openedImage).fits(range.offset, entry.Size)) {
        info.notVerified(label, "the image doesn't hold the range");
        return info;
    }
    const bool isMoved = findMovedRange(context.model, entry, volumes, range.offset);
    if (!context.takeHashingBudget(entry.Size)) {
        info.notVerified(label, "there is too much to hash");
        return info;
    }
    const UByteArray data = context.openedImage.mid((int)range.offset, (int)entry.Size);
    const UByteArray stored(reinterpret_cast<const char*>(entry.Hash), sizeof(entry.Hash));
    const bool valid = hashOf(TCG_HASH_ALGORITHM_ID_SHA512, data) == stored;
    if (!valid && !range.certain) {
        info.notVerified(label, "the image may not start where the flash does");
        return info;
    }
    info.result(label, valid);
    if (isMoved)
        info.hex("Range found at base", range.offset);
    if (!valid)
        context.msgError(
            HpMessages::HashTableHashInvalid,
            usprintf("HP flash hash table has an invalid hash of the range at %Xh", (UINT32)range.offset), item);
    context.integrityGroups++;
    context.addIntegrity(table, IntegrityMechanisms::HpHashTable, TCG_HASH_ALGORITHM_ID_SHA512,
                         integrityResultOf(valid), context.integrityGroups, (UINT32)range.offset, entry.Size);
    // The signature of the table covers its entries, but not the first bytes of its header
    context.addSignatureBlock(table, context.model->base(item), context.model->base(item) + (UINT32)sizeof(entry));
    return info;
}

static void verifyTable(ParserContext & context, const UModelIndex & table,
                        const std::vector<UModelIndex> & volumes)
{
    TreeModel* model = context.model;
    const UByteArray body = model->body(table);
    const ByteReader reader(body);
    context.securityInfo += usprintf("HP flash hash table found at base %Xh\n", model->base(table));
    for (int i = 0; i < model->rowCount(table); i++) {
        HP_HASH_TABLE_ENTRY entry;
        if (!reader.read((UINT64)i * sizeof(entry), entry))
            return;
        const UModelIndex item = model->index(i, 0, table);
        const ItemInfo result = verifyEntry(context, table, item, entry, volumes);
        model->addInfoLine(item, result.toString());
        const std::string hash(reinterpret_cast<const char*>(entry.Hash), sizeof(entry.Hash));
        ItemInfo info = entryInfo(entry);
        info.add(result);
        context.securityInfo += info.toString() + UString("SHA-512 hash:") + hexBytes(hash, true) + UString("\n");
    }
    context.securityInfo += UString("\n");
}

void verifyHpHashTables(ParserContext & context)
{
    const std::vector<UModelIndex> & tables = context.itemsToVerify[ItemLists::HpHashTables];
    if (tables.empty())
        return;
    const std::vector<UModelIndex> volumes = outermostVolumes(context.model);
    for (size_t i = 0; i < tables.size() && i < MAX_VERIFIED_ITEMS; i++)
        verifyTable(context, tables[i], volumes);
    context.leaveUnverified(tables, MAX_VERIFIED_ITEMS, "Hashes", "HP flash hash tables",
                            IntegrityMechanisms::HpHashTable, TCG_HASH_ALGORITHM_ID_SHA512);
}
