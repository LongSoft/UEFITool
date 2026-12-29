/* phoenix_evsa.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of the EVSA stores of Phoenix firmware.
 */

#include "phoenix_evsa.h"

#include <map>
#include <vector>

#include "../../bytereader.h"
#include "../../iteminfo.h"
#include "../../parsercontext.h"
#include "../../types.h"
#include "../../utility.h"
#include "../formats.h"
#include "../uefi/uefi_secure_boot_keys.h"
#include "phoenix_flash_map.h"

extern const UByteArray PHOENIX_EVSA_FILE_GUID // DAB78572-E8D1-4C3F-9A1E-F27E9CAF686D
    ("\x72\x85\xB7\xDA\xD1\xE8\x3F\x4C\x9A\x1E\xF2\x7E\x9C\xAF\x68\x6D", 16);

struct EvsaEntry {
    UINT32 offset;
    UINT32 headerSize;
    UINT32 bodySize;
    UINT8 subtype;
    EVSA_ENTRY_HEADER header;
    UINT16 id;            // Of a GUID or a name
    EVSA_DATA_ENTRY data; // Of a variable
};

struct EvsaStore {
    EVSA_STORE_ENTRY header;
    std::vector<EvsaEntry> entries;
    UINT32 entriesEnd;
    // The first entry with an ID counts
    std::map<UINT16, EFI_GUID> guids;
    std::map<UINT16, UString> names;
};

// The subtype of an entry of this type, or 0 for a type that ends the entries
static UINT8 subtypeOf(const UINT8 type)
{
    switch (type) {
        case EVSA_ENTRY_TYPE_GUID1:
        case EVSA_ENTRY_TYPE_GUID2:        return Subtypes::GuidEvsaEntry;
        case EVSA_ENTRY_TYPE_NAME1:
        case EVSA_ENTRY_TYPE_NAME2:        return Subtypes::NameEvsaEntry;
        case EVSA_ENTRY_TYPE_DATA1:
        case EVSA_ENTRY_TYPE_DATA2:
        case EVSA_ENTRY_TYPE_DATA_INVALID: return Subtypes::DataEvsaEntry;
    }
    return 0;
}

// Reads the fields behind the entry's header, which tell the sizes of its own header and its body
static bool readFields(const ByteReader & reader, EvsaEntry & entry)
{
    entry.id = 0;
    if (entry.subtype != Subtypes::DataEvsaEntry) {
        entry.headerSize = sizeof(EVSA_NAME_ENTRY);
        entry.bodySize = (UINT32)entry.header.Size - entry.headerSize;
        const bool isSizeValid = entry.subtype == Subtypes::NameEvsaEntry || entry.bodySize == sizeof(EFI_GUID);
        return entry.header.Size >= entry.headerSize
            && isSizeValid
            && reader.read((UINT64)entry.offset + sizeof(entry.header), entry.id);
    }

    if (!reader.read(entry.offset, entry.data))
        return false;
    if ((entry.data.Attributes & EVSA_DATA_EXTENDED_HEADER) == 0) {
        entry.headerSize = sizeof(entry.data);
        entry.bodySize = (UINT32)entry.header.Size - entry.headerSize;
        return entry.header.Size >= entry.headerSize;
    }
    EVSA_DATA_ENTRY_EXTENDED extended;
    if (!reader.read(entry.offset, extended))
        return false;
    entry.headerSize = sizeof(extended);
    entry.bodySize = extended.DataSize;
    return true;
}

static void keepId(const UByteArray & data, const EvsaEntry & entry, EvsaStore & store)
{
    const UINT32 bodyOffset = entry.offset + entry.headerSize;
    EFI_GUID guid;
    if (entry.subtype == Subtypes::NameEvsaEntry)
        store.names.insert(std::make_pair(entry.id, uFromUcs2(data.constData() + bodyOffset, entry.bodySize)));
    else if (entry.subtype == Subtypes::GuidEvsaEntry && ByteReader(data).read(bodyOffset, guid))
        store.guids.insert(std::make_pair(entry.id, guid));
}

// Reads the store at the offset, where its entries have offsets in the data too. If it is damaged, the reason says
// why, and the entries end at the one that can't be read
static bool readStore(const UByteArray & data, const UINT32 start, EvsaStore & store, UString & reason)
{
    const ByteReader reader(data);
    store.entriesEnd = start;
    if (!reader.read(start, store.header))
        return false;
    if (store.header.StoreSize <= sizeof(store.header)) {
        reason = usprintf("its size %Xh is too small", store.header.StoreSize);
        return false;
    }
    if (!reader.fits(start, store.header.StoreSize)) {
        reason = usprintf("its size %Xh is larger than the rest of the volume", store.header.StoreSize);
        return false;
    }

    const UINT32 end = start + store.header.StoreSize;
    store.entriesEnd = start + sizeof(store.header);
    while (store.entriesEnd < end) {
        EvsaEntry entry;
        entry.offset = store.entriesEnd;
        entry.subtype = subtypeOf((UINT8)data.at(entry.offset));
        if (entry.subtype == 0)
            return true;
        if (!reader.read(entry.offset, entry.header)
            || !readFields(reader, entry)
            || (UINT64)entry.offset + entry.headerSize + entry.bodySize > end) {
            reason = usprintf("the size of its entry at %Xh is invalid", entry.offset - start);
            return false;
        }
        keepId(data, entry, store);
        store.entries.push_back(entry);
        store.entriesEnd += entry.headerSize + entry.bodySize;
    }
    return true;
}

UINT32 phoenixEvsaSize(RawAreaSearch & search, const UINT32 offset)
{
    EVSA_STORE_ENTRY header;
    if (search.isCovered(CoveringFormats::EvsaStore, offset)
        || !search.reader.read(offset, header)
        || header.Signature != EVSA_STORE_SIGNATURE)
        return 0;

    EvsaStore store;
    UString reason;
    if (readStore(search.data, offset, store, reason))
        return header.StoreSize;
    search.covered.ends[CoveringFormats::EvsaStore] = store.entriesEnd;
    search.context.msgError(
        EvsaMessages::Unreadable,
        usprintf("Phoenix EVSA store candidate at offset %Xh can't be parsed: ", search.dataOffset + offset)
            + reason,
        search.index);
    return 0;
}

static ItemInfo attributesInfo(const UINT32 attributes)
{
    static const std::vector<ItemInfo::BitName> names = {
        { 0x00000001, "NonVolatile" }, { 0x00000002, "BootService" },
        { 0x00000004, "Runtime" },     { 0x00000008, "HwErrorRecord" },
        { 0x00000010, "AuthWrite" },   { 0x00000020, "TimeBasedAuthWrite" },
        { 0x00000040, "AppendWrite" }, { EVSA_DATA_EXTENDED_HEADER, "ExtendedHeader" },
    };
    ItemInfo info;
    info.bitsByMask("Attributes", attributes, names, 8);
    return info;
}

static UINT8 checksumAt(const UByteArray & data, const UINT32 offset, const UINT16 size)
{
    const UINT32 skipped = offsetof(EVSA_ENTRY_HEADER, Size);
    return calculateChecksum8(reinterpret_cast<const UINT8*>(data.constData()) + offset + skipped, size - skipped);
}

// The checksum covers as many bytes as the entry's header says, which can be anything with an extended header.
// Returns whether nothing is wrong with it
static bool addTypeAndChecksum(const UByteArray & data, const EvsaEntry & entry, ItemInfo & info)
{
    const EVSA_ENTRY_HEADER & header = entry.header;
    info.hex("Type", header.Type, 2);
    if (header.Size >= sizeof(header) && ByteReader(data).fits(entry.offset, header.Size))
        return info.checksum("Checksum", header.Checksum, checksumAt(data, entry.offset, header.Size), 2);
    info.text("Checksum", usprintf("%02Xh, not verified, entry size is invalid", header.Checksum));
    return true;
}

static void reportEntryChecksum(ParserContext & context, const UModelIndex & index)
{
    context.msgError(EvsaMessages::EntryChecksumInvalid, UString("EVSA entry checksum is invalid"), index);
}

static UModelIndex addEntry(ParserContext & context, const UByteArray & data, const EvsaEntry & entry,
                            const UINT8 subtype, const UString & name, const UString & text, const ItemInfo & info,
                            const UModelIndex & parent)
{
    const UByteArray header = data.mid(entry.offset, entry.headerSize);
    const UByteArray body = data.mid(entry.offset + entry.headerSize, entry.bodySize);
    return context.model->addItem(entry.offset, Types::EvsaEntry, subtype, name, text, info.lines(), header, body,
                                  UByteArray(), parent);
}

static void addGuidOrName(ParserContext & context, const UByteArray & data, const EvsaEntry & entry,
                          const UModelIndex & parent)
{
    const UINT32 bodyOffset = entry.offset + entry.headerSize;
    UString name = uFromUcs2(data.constData() + bodyOffset, entry.bodySize);
    bool isChecksumValid;
    ItemInfo info;
    EFI_GUID guid;
    if (entry.subtype == Subtypes::GuidEvsaEntry && ByteReader(data).read(bodyOffset, guid)) {
        name = guidToUString(guid);
        info.text("GUID", guidToUString(guid, false));
        isChecksumValid = addTypeAndChecksum(data, entry, info);
        info.hex("GUID ID", entry.id, 4);
    }
    else {
        info.text("Name", name);
        isChecksumValid = addTypeAndChecksum(data, entry, info);
        info.hex("Variable ID", entry.id, 4);
    }
    const UModelIndex index = addEntry(context, data, entry, entry.subtype, name, UString(), info, parent);
    if (!isChecksumValid)
        reportEntryChecksum(context, index);
}

// A variable whose GUID or name isn't in the store has neither in the tree
static void addVariable(ParserContext & context, const UByteArray & data, const EvsaEntry & entry,
                        const EvsaStore & store, const UModelIndex & parent)
{
    const UINT16 guidId = entry.data.GuidId;
    const UINT16 nameId = entry.data.VarId;
    const std::map<UINT16, EFI_GUID>::const_iterator guidOfId = store.guids.find(guidId);
    const std::map<UINT16, UString>::const_iterator nameOfId = store.names.find(nameId);
    const bool hasGuid = guidOfId != store.guids.end();
    const bool hasName = nameOfId != store.names.end() && !nameOfId->second.isEmpty();

    const bool isDeleted = entry.header.Type == EVSA_ENTRY_TYPE_DATA_INVALID;
    const bool isValid = hasGuid && hasName && !isDeleted;
    UINT8 subtype = Subtypes::InvalidEvsaEntry;
    UString name("Invalid");
    UString text;
    ItemInfo info;
    if (isValid) {
        subtype = Subtypes::DataEvsaEntry;
        name = guidToUString(guidOfId->second, false);
        text = nameOfId->second;
        info.text("GUID", name);
        info.text("Name", text);
    }
    const bool isChecksumValid = addTypeAndChecksum(data, entry, info);
    info.hex("Variable ID", nameId, 4);
    info.hex("GUID ID", guidId, 4);
    info.add(attributesInfo(entry.data.Attributes));
    const UModelIndex index = addEntry(context, data, entry, subtype, name, text, info, parent);
    if (isValid) {
        parsePhoenixFlashMapVariable(context, index);
        parseSecureBootKeyVariable(context, text, index);
    }

    if (!isChecksumValid && !isDeleted)
        reportEntryChecksum(context, index);
    if (!hasGuid && !hasName)
        context.msgError(EvsaMessages::GuidAndNameInvalid,
                         UString("Data variable with invalid GUID ID and invalid variable ID"), index);
    else if (!hasGuid)
        context.msgError(EvsaMessages::GuidInvalid, UString("Data variable with invalid GUID ID"), index);
    else if (!hasName)
        context.msgError(EvsaMessages::NameInvalid, UString("Data variable with invalid variable ID"), index);
}

USTATUS parsePhoenixEvsa(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                         const UModelIndex & parent)
{
    EvsaStore store;
    UString reason;
    if (!readStore(data, 0, store, reason))
        return U_INVALID_STORE;

    const EVSA_STORE_ENTRY & header = store.header;
    ItemInfo info;
    info.hex("Attributes", header.Attributes, 8);
    info.hex("Reserved", header.Reserved, 8);
    const bool isValid =
        info.checksum("Checksum", header.Header.Checksum, checksumAt(data, 0, header.Header.Size), 2);
    const UModelIndex index = context.model->addItem(
        localOffset, Types::EvsaStore, 0, UString("Phoenix EVSA store"), UString(), info.lines(),
        data.left(sizeof(header)), data.mid(sizeof(header)), UByteArray(), parent);
    if (!isValid)
        context.msgError(EvsaMessages::ChecksumInvalid, UString("Phoenix EVSA store checksum is invalid"), index);

    if (!context.hasRoomForItems(store.entries.size(), index))
        return U_SUCCESS;
    for (size_t i = 0; i < store.entries.size(); i++) {
        if (store.entries[i].subtype == Subtypes::DataEvsaEntry)
            addVariable(context, data, store.entries[i], store, index);
        else
            addGuidOrName(context, data, store.entries[i], index);
    }

    addStoreRest(context.model, store.entriesEnd, data.mid(store.entriesEnd), index);
    return U_SUCCESS;
}
