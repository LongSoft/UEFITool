/* dell_dvar.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Dell's stores of variables (DVAR).
 */

#include "dell_dvar.h"

#include <map>
#include <vector>

#include "../../bytereader.h"
#include "../../iteminfo.h"
#include "../../parsercontext.h"
#include "../../types.h"
#include "../../utility.h"
#include "../formats.h"
#include "../uefi/uefi_vss.h"

struct DvarEntry {
    UINT8 state;
    UINT8 flags;
    UINT8 type;
    UINT8 attributes;
    UINT8 namespaceId;
    EFI_GUID guid; // Only with the flag for it
    UString name;  // Empty for a name ID
    UINT32 nameId;
    UINT32 headerSize; // Of the fields in front of the data
    UINT32 dataSize;
};

static bool hasGuid(const DvarEntry & entry)
{
    return (entry.flags & DVAR_ENTRY_FLAG_NAMESPACE_GUID) != 0;
}

// The flags that say which kind of name an entry has, and those that nobody knows
static UINT8 nameFlagsOf(const DvarEntry & entry)
{
    return entry.flags & (UINT8) ~(DVAR_ENTRY_FLAG_NAMESPACE_GUID | DVAR_ENTRY_FLAG_DATA_STALE);
}

// An entry has a string or an ID for a name, never both
static bool hasNameString(const DvarEntry & entry)
{
    return nameFlagsOf(entry) == DVAR_ENTRY_FLAG_NAME_STRING;
}

static bool hasNameId(const DvarEntry & entry)
{
    return nameFlagsOf(entry) == DVAR_ENTRY_FLAG_NAME_ID;
}

static bool hasNameId16(const DvarEntry & entry)
{
    return entry.type == DVAR_ENTRY_TYPE_NAME_ID_16_DATA_SIZE_8
        || entry.type == DVAR_ENTRY_TYPE_NAME_ID_16_DATA_SIZE_16;
}

static bool hasDataSize16(const DvarEntry & entry)
{
    return entry.type == DVAR_ENTRY_TYPE_DATA_SIZE_16 || entry.type == DVAR_ENTRY_TYPE_NAME_ID_16_DATA_SIZE_16;
}

static bool isStateKnown(const DvarEntry & entry)
{
    return entry.state == DVAR_ENTRY_STATE_STORING
        || entry.state == DVAR_ENTRY_STATE_STORED
        || entry.state == DVAR_ENTRY_STATE_DELETING
        || entry.state == DVAR_ENTRY_STATE_DELETED;
}

static bool isTypeKnown(const DvarEntry & entry)
{
    if (entry.type == DVAR_ENTRY_TYPE_NAME_ID_8_DATA_SIZE_8)
        return true;
    return hasNameString(entry) ? entry.type == DVAR_ENTRY_TYPE_DATA_SIZE_16 : hasNameId16(entry);
}

static bool isKnown(const DvarEntry & entry)
{
    return isStateKnown(entry) && (hasNameString(entry) || hasNameId(entry)) && isTypeKnown(entry);
}

// Reads a number of one or two inverted bytes and moves the offset behind it
static bool readInverted(const ByteReader & reader, UINT32 & offset, const bool is16Bit, UINT32 & value)
{
    if (is16Bit) {
        UINT16 inverted = 0;
        if (!reader.read(offset, inverted))
            return false;
        value = (UINT16)~inverted;
        offset += (UINT32)sizeof(inverted);
        return true;
    }
    UINT8 inverted = 0;
    if (!reader.read(offset, inverted))
        return false;
    value = (UINT8)~inverted;
    offset += (UINT32)sizeof(inverted);
    return true;
}

// Reads the entry at the offset, which has to fit in the store. What follows the header of an unknown one isn't
// known either, so nothing else is read of it
static bool readEntry(const UByteArray & store, const UINT32 entryOffset, DvarEntry & entry)
{
    const ByteReader reader(store);
    DVAR_ENTRY_HEADER header;
    if (!reader.read(entryOffset, header))
        return false;
    entry.state = (UINT8)~header.StateC;
    entry.flags = (UINT8)~header.FlagsC;
    entry.type = (UINT8)~header.TypeC;
    entry.attributes = (UINT8)~header.AttributesC;
    entry.namespaceId = (UINT8)~header.NamespaceIdC;
    if (!isKnown(entry))
        return true;

    UINT32 offset = entryOffset + (UINT32)sizeof(header);
    if (hasGuid(entry)) {
        if (!reader.read(offset, entry.guid))
            return false;
        offset += (UINT32)sizeof(entry.guid);
    }
    entry.nameId = 0;
    if (hasNameString(entry)) {
        UINT32 nameSize = 0;
        if (!readInverted(reader, offset, false, nameSize) || !reader.fits(offset, nameSize))
            return false;
        entry.name = uFromLatin1(store.constData() + offset, nameSize);
        offset += nameSize;
    }
    else if (!readInverted(reader, offset, hasNameId16(entry), entry.nameId))
        return false;
    if (!readInverted(reader, offset, hasDataSize16(entry), entry.dataSize))
        return false;
    entry.headerSize = offset - entryOffset;
    return reader.fits(offset, entry.dataSize);
}

// The entries end with a blank byte, or with the store when it is full
static bool isEntryAt(const UByteArray & store, const UINT32 offset)
{
    UINT8 stateC = ERASED_BYTE;
    return ByteReader(store).read(offset, stateC) && stateC != ERASED_BYTE;
}

// The signature is a word that turns up in other data as well, so the first entry has to fit
UINT32 dellDvarSize(RawAreaSearch & search, const UINT32 offset)
{
    DVAR_STORE_HEADER header;
    if (!search.reader.read(offset, header))
        return 0;
    const UINT32 size = ~header.StoreSizeC;
    if (size < sizeof(header) || !search.reader.fits(offset, size))
        return 0;
    const UByteArray store = search.data.mid(offset, size);
    DvarEntry entry;
    if (isEntryAt(store, sizeof(header)) && !readEntry(store, sizeof(header), entry))
        return 0;
    return size;
}

static void reportUnknownFields(ParserContext & context, const DvarEntry & entry, const UModelIndex & storeIndex)
{
    if (!isStateKnown(entry)) {
        context.msgWarning(DvarMessages::EntryStateUnknown,
                           usprintf("DVAR entry with unknown state %02X", entry.state), storeIndex);
    }
    if (!hasNameString(entry) && !hasNameId(entry)) {
        context.msgWarning(DvarMessages::EntryFlagsUnknown,
                           usprintf("DVAR entry with unknown flags %02X", entry.flags), storeIndex);
    }
    if (!isTypeKnown(entry)) {
        context.msgWarning(DvarMessages::EntryTypeUnknown,
                           usprintf("DVAR entry with unknown type %02X", entry.type), storeIndex);
    }
}

static const char* nameOfStoreState(const UINT8 state)
{
    switch (state) {
        case DVAR_STORE_STATE_ERASED:       return "erased";
        case DVAR_STORE_STATE_ACTIVATING:   return "becoming active";
        case DVAR_STORE_STATE_ACTIVE:       return "active";
        case DVAR_STORE_STATE_DEACTIVATING: return "becoming inactive";
        case DVAR_STORE_STATE_INACTIVE:     return "inactive";
    }
    return "unknown";
}

// The state of an entry with a namespace GUID is the one of its variable, and the GUID stays in use
static bool isDeleted(const DvarEntry & entry)
{
    return !hasGuid(entry) && entry.state != DVAR_ENTRY_STATE_STORED;
}

static void addEntry(ParserContext & context, const UByteArray & store, const UINT32 offset,
                     const DvarEntry & entry, const std::map<UINT8, EFI_GUID> & namespaces,
                     const UModelIndex & storeIndex)
{
    UINT8 subtype = hasNameString(entry) ? Subtypes::NameStringDvarEntry : Subtypes::NameIdDvarEntry;
    if (hasGuid(entry))
        subtype = Subtypes::NamespaceGuidDvarEntry;
    const std::map<UINT8, EFI_GUID>::const_iterator space = namespaces.find(entry.namespaceId);
    const bool isOrphan = !isDeleted(entry) && space == namespaces.end();
    if (isDeleted(entry))
        subtype = Subtypes::InvalidDvarEntry;

    UString name("Invalid");
    UString text;
    UString meaning;
    UString namespaceGuid;
    if (!isDeleted(entry) && !isOrphan) {
        const EFI_GUID guid = hasGuid(entry) ? entry.guid : space->second;
        name = guidToUString(guid);
        namespaceGuid = guidToUString(guid, false);
        text = entry.name;
        if (!hasNameString(entry)) {
            const UString known(dellDvarName(guid, entry.nameId));
            if (!known.isEmpty())
                meaning = UString(" (") + known + UString(")");
            text = usprintf("%X", entry.nameId) + meaning;
        }
    }

    ItemInfo info;
    info.hex("State", entry.state, 2);
    info.hex("Flags", entry.flags, 2);
    info.hex("Type", entry.type, 2);
    info.add(vssAttributesInfo(entry.attributes, 2));
    info.hex("Namespace ID", entry.namespaceId);
    if (hasNameString(entry))
        info.text("Name", entry.name);
    else
        info.text("Name ID", usprintf("%Xh", entry.nameId) + meaning);
    if (!namespaceGuid.isEmpty())
        info.text("Namespace GUID", namespaceGuid);

    const UModelIndex index = context.model->addItem(
        offset, Types::DellDvarEntry, subtype, name, text, info.lines(), store.mid(offset, entry.headerSize),
        store.mid(offset + entry.headerSize, entry.dataSize), UByteArray(), storeIndex);
    if (isOrphan) {
        context.msgError(DvarMessages::NamespaceGuidInvalid,
                         itemSubtypeToUString(Types::DellDvarEntry, subtype)
                             + UString(" variable with invalid namespace GUID"),
                         index);
    }
}

USTATUS parseDellDvar(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                      const UModelIndex & parent)
{
    DVAR_STORE_HEADER header;
    if (!ByteReader(data).read(0, header))
        return U_INVALID_STORE;
    ItemInfo info;
    const UINT8 state = (UINT8)~header.StateC;
    info.named("State", state, UString(nameOfStoreState(state)), 2);
    const UModelIndex index = context.model->addItem(
        localOffset, Types::DellDvarStore, 0, UString("Dell DVAR Store"), UString(), info.lines(),
        data.left(sizeof(header)), data.mid(sizeof(header)), UByteArray(), parent);

    // A variable can stand in front of the one with the GUID of its namespace
    std::vector<DvarEntry> entries;
    std::map<UINT8, EFI_GUID> namespaces;
    UINT32 entriesEnd = sizeof(header);
    while (isEntryAt(data, entriesEnd)) {
        DvarEntry entry;
        if (!readEntry(data, entriesEnd, entry)) {
            context.msgError(DvarMessages::EntryCutShort,
                             usprintf("DVAR entry at offset %Xh doesn't fit in its store", entriesEnd), index);
            break;
        }
        if (!isKnown(entry)) {
            reportUnknownFields(context, entry, index);
            break;
        }
        if (hasGuid(entry))
            namespaces.insert(std::make_pair(entry.namespaceId, entry.guid));
        entries.push_back(entry);
        entriesEnd += entry.headerSize + entry.dataSize;
    }

    if (!context.hasRoomForItems(entries.size(), index))
        return U_SUCCESS;
    UINT32 offset = sizeof(header);
    for (size_t i = 0; i < entries.size(); i++) {
        addEntry(context, data, offset, entries[i], namespaces, index);
        offset += entries[i].headerSize + entries[i].dataSize;
    }

    // Where an entry can't be read, the rest of the store can't either
    addStoreRest(context.model, entriesEnd, data.mid(entriesEnd), index);
    return U_SUCCESS;
}
