/* dell_volume_hash_table.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of Dell's tables of volume hashes, called through the table of formats.
 */

#include "dell_volume_hash_table.h"

#include <cstddef>
#include <map>
#include <string>
#include <vector>

#include "../../bytereader.h"
#include "../../iteminfo.h"
#include "../../parsercontext.h"
#include "../../types.h"
#include "../../utility.h"
#include "../formats.h"

static const UINT64 signatureSize = sizeof(DELL_VOLUME_HASH_TABLE_SIGNATURE);

#define EQUAL_BYTES_IN_NO_HASH 8 // So many in a row don't occur in one

// The programs that look for the table hold its signature too, with other data behind it. Where another signature
// starts, the hashes are over, so the search reads no data again for each of many signatures in a row
static bool holdsHashes(const ByteReader & reader, const UINT64 offset, const UINT32 size)
{
    UINT8 previous = 0;
    UINT32 equal = 0;
    for (UINT32 i = 0; i < size; i++) {
        UINT8 byte = 0;
        UINT64 signature = 0;
        if (!reader.read(offset + i, byte))
            return false;
        if (reader.read(offset + i, signature) && signature == DELL_VOLUME_HASH_TABLE_SIGNATURE)
            return false;
        if (byte != previous)
            equal = 0;
        equal += 1;
        if (equal == EQUAL_BYTES_IN_NO_HASH)
            return false;
        previous = byte;
    }
    return true;
}

UINT32 dellVolumeHashTableSize(RawAreaSearch & search, const UINT32 offset)
{
    const ByteReader & reader = search.reader;
    UINT64 signature = 0;
    if (!reader.read(offset, signature) || signature != DELL_VOLUME_HASH_TABLE_SIGNATURE)
        return 0;
    const UINT32 size = sizeof(DELL_VOLUME_HASHES);
    UINT64 end = offset + signatureSize;
    while (reader.fits(end, size) && !isFilledWith(reader, end, size, ERASED_BYTE)) {
        if (!holdsHashes(reader, end, size))
            return 0;
        end += size;
    }
    return end == offset + signatureSize ? 0 : (UINT32)(end - offset);
}

USTATUS parseDellVolumeHashTable(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                                 const UModelIndex & parent)
{
    TreeModel* model = context.model;
    const UINT32 entrySize = sizeof(DELL_VOLUME_HASHES);
    const UByteArray body = data.mid((int)signatureSize);
    const UINT32 count = (UINT32)body.size() / entrySize;
    ItemInfo info;
    info.number("Volume count", count);
    const UModelIndex index =
        model->addItem(localOffset, Types::DellVolumeHashTable, 0, UString("Dell volume hash table"), UString(),
                       info.toString(), data.left((int)signatureSize), body, UByteArray(), parent);
    for (UINT32 i = 0; i < count; i++)
        model->addItem((UINT32)signatureSize + i * entrySize, Types::DellVolumeHashTableEntry, 0,
                       UString("Volume hashes"), UString(), UString(), UByteArray(),
                       body.mid((int)(i * entrySize), (int)entrySize), UByteArray(), index);
    context.verifyLater(ItemLists::DellVolumeHashTables, index);
    return U_SUCCESS;
}

// A volume and its copies. Images hold two at most, crafted ones could hold thousands
#define MAX_VOLUME_COPIES 16

struct HashedVolume {
    std::string hashes; // All of them, once an entry needs them
    std::vector<UModelIndex> copies;
};

typedef std::map<std::string, HashedVolume> HashedVolumes; // By the SHA-256 hash

// The tables have no hashes of volumes in other volumes, so these aren't searched
static void findVolumes(const TreeModel* model, const UModelIndex & index, HashedVolumes & volumes)
{
    if (model->compressed(index))
        return;
    if (model->type(index) != Types::Volume) {
        for (int i = 0; i < model->rowCount(index); i++)
            findVolumes(model, model->index(i, 0, index), volumes);
        return;
    }
    HashedVolume & volume = volumes[byteString(hashOf(TCG_HASH_ALGORITHM_ID_SHA256, model->full(index)))];
    if (volume.copies.size() < MAX_VOLUME_COPIES)
        volume.copies.push_back(index);
}

static std::string allHashesOf(const UByteArray & data)
{
    const UINT16 algorithms[] = { TCG_HASH_ALGORITHM_ID_SHA1, TCG_HASH_ALGORITHM_ID_SHA256,
                                  TCG_HASH_ALGORITHM_ID_SHA384, TCG_HASH_ALGORITHM_ID_SHA512 };
    std::string hashes;
    for (size_t i = 0; i < sizeof(algorithms) / sizeof(algorithms[0]); i++)
        hashes += byteString(hashOf(algorithms[i], data));
    return hashes;
}

static std::vector<UModelIndex> volumesWith(const TreeModel* model, HashedVolumes & volumes,
                                            const std::string & hashes)
{
    const HashedVolumes::iterator found =
        volumes.find(hashes.substr(offsetof(DELL_VOLUME_HASHES, Sha256), SHA256_HASH_SIZE));
    if (found == volumes.end())
        return std::vector<UModelIndex>();
    HashedVolume & volume = found->second;
    if (volume.hashes.empty())
        volume.hashes = allHashesOf(model->full(volume.copies[0]));
    return volume.hashes == hashes ? volume.copies : std::vector<UModelIndex>();
}

static void addStoredHashes(ParserContext & context, const UModelIndex & entry, const UINT32 group)
{
    context.addStoredHash(entry, group, TCG_HASH_ALGORITHM_ID_SHA1, offsetof(DELL_VOLUME_HASHES, Sha1));
    context.addStoredHash(entry, group, TCG_HASH_ALGORITHM_ID_SHA256, offsetof(DELL_VOLUME_HASHES, Sha256));
    context.addStoredHash(entry, group, TCG_HASH_ALGORITHM_ID_SHA384, offsetof(DELL_VOLUME_HASHES, Sha384));
    context.addStoredHash(entry, group, TCG_HASH_ALGORITHM_ID_SHA512, offsetof(DELL_VOLUME_HASHES, Sha512));
}

// Nothing tells which volume an entry is for, and a table can be for another version of the image, so hashes
// that no volume has aren't an error
static void verifyEntry(ParserContext & context, const UModelIndex & table, const UModelIndex & entry,
                        HashedVolumes & volumes)
{
    TreeModel* model = context.model;
    const std::string hashes = byteString(model->body(entry));
    const std::vector<UModelIndex> found = volumesWith(model, volumes, hashes);
    ItemInfo info;
    for (size_t i = 0; i < found.size(); i++) {
        const UINT32 base = model->base(found[i]);
        info.text("Volume", model->name(found[i]) + usprintf(" at %Xh", base));
        context.integrityGroups++;
        context.addIntegrity(table, IntegrityMechanisms::DellVolumeHash, TCG_HASH_ALGORITHM_ID_SHA256,
                             IntegrityResults::Valid, context.integrityGroups, base, model->fullSize(found[i]));
        addStoredHashes(context, entry, context.integrityGroups);
    }
    if (found.empty()) {
        info.notVerified("Hashes", "no volume has them");
        context.addUnplacedHash(table, IntegrityMechanisms::DellVolumeHash, TCG_HASH_ALGORITHM_ID_SHA256,
                                IntegrityResults::NotVerified);
        context.msgWarning(DellMessages::VolumeHashesMatchNothing,
                           UString("Dell volume hash table has the hashes of a volume that isn't there"), entry);
    }
    else {
        info.result("Hashes", true);
        model->setText(entry, model->name(found[0])); // Volumes with the same hashes have one name
    }
    model->addInfoLine(entry, info.toString());
    ItemInfo stored;
    stored.text("SHA-256 hash", hexBytes(hashes.substr(offsetof(DELL_VOLUME_HASHES, Sha256), SHA256_HASH_SIZE)));
    context.securityInfo += stored.toString() + info.toString();
}

static void verifyTable(ParserContext & context, const UModelIndex & table, HashedVolumes & volumes)
{
    const TreeModel* model = context.model;
    context.securityInfo += UString("Dell volume hash table found");
    if (model->inImage(table))
        context.securityInfo += usprintf(" at base %Xh", model->base(table));
    context.securityInfo += UString("\n");
    for (int i = 0; i < model->rowCount(table); i++)
        verifyEntry(context, table, model->index(i, 0, table), volumes);
    context.securityInfo += UString("\n");
}

void verifyDellVolumeHashTables(ParserContext & context)
{
    const std::vector<UModelIndex> & tables = context.itemsToVerify[ItemLists::DellVolumeHashTables];
    if (tables.empty())
        return;
    HashedVolumes volumes;
    findVolumes(context.model, context.model->index(0, 0), volumes);
    for (size_t i = 0; i < tables.size() && i < MAX_VERIFIED_ITEMS; i++)
        verifyTable(context, tables[i], volumes);
    context.leaveUnverified(tables, MAX_VERIFIED_ITEMS, "Hashes", "Dell volume hash tables",
                            IntegrityMechanisms::DellVolumeHash, TCG_HASH_ALGORITHM_ID_SHA256);
}
