/* ami_nvar.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 AMI's stores of UEFI variables (NVAR).
 */

#include "ami_nvar.h"

#include <algorithm>
#include <map>

#include "../../bytereader.h"
#include "../../iteminfo.h"
#include "../../nvramparser.h"
#include "../../parsercontext.h"
#include "../../records.h"
#include "../../types.h"
#include "../../utility.h"
#include "../uefi/uefi_file.h"
#include "../uefi/uefi_secure_boot_keys.h"

extern const UByteArray NVRAM_NVAR_STORE_FILE_GUID // CEF5B9A3-476D-497F-9FDC-E98143E0422C
    ("\xA3\xB9\xF5\xCE\x6D\x47\x7F\x49\x9F\xDC\xE9\x81\x43\xE0\x42\x2C", 16);
extern const UByteArray NVRAM_NVAR_EXTERNAL_DEFAULTS_FILE_GUID // 9221315B-30BB-46B5-813E-1B1BF4712BD3
    ("\x5B\x31\x21\x92\xBB\x30\xB5\x46\x81\x3E\x1B\x1B\xF4\x71\x2B\xD3", 16);
extern const UByteArray NVRAM_NVAR_PEI_EXTERNAL_DEFAULTS_FILE_GUID // 77D3DC50-D42B-4916-AC80-8F469035D150
    ("\x50\xDC\xD3\x77\x2B\xD4\x16\x49\xAC\x80\x8F\x46\x90\x35\xD1\x50", 16);
extern const UByteArray NVRAM_NVAR_BB_DEFAULTS_FILE_GUID // AF516361-B4C5-436E-A7E3-A149A31B1461
    ("\x61\x63\x51\xAF\xC5\xB4\x6E\x43\xA7\xE3\xA1\x49\xA3\x1B\x14\x61", 16);

#define NVAR_MAX_NESTING_LEVEL 16 // Of a store in the data of an entry

static ItemInfo nvarAttributesInfo(const UINT8 attributes)
{
    static const std::vector<ItemInfo::BitName> names = {
        { NVRAM_NVAR_ENTRY_RUNTIME, "Runtime" },
        { NVRAM_NVAR_ENTRY_ASCII_NAME, "AsciiName" },
        { NVRAM_NVAR_ENTRY_GUID, "Guid" },
        { NVRAM_NVAR_ENTRY_DATA_ONLY, "DataOnly" },
        { NVRAM_NVAR_ENTRY_EXT_HEADER, "ExtHeader" },
        { NVRAM_NVAR_ENTRY_HW_ERROR_RECORD, "HwErrorRecord" },
        { NVRAM_NVAR_ENTRY_AUTH_WRITE, "AuthWrite" },
        { NVRAM_NVAR_ENTRY_VALID, "Valid" },
    };
    ItemInfo info;
    // All bits are the same in free space and in an erased entry, which says nothing about a variable
    if (attributes == 0 || attributes == NVRAM_NVAR_ENTRY_ERASED) {
        info.hex("Attributes", attributes, 2);
        return info;
    }
    info.bitsByMask("Attributes", attributes, names, 2);
    return info;
}

static ItemInfo nvarExtendedAttributesInfo(const UINT8 attributes)
{
    static const std::vector<ItemInfo::BitName> names = {
        { NVRAM_NVAR_ENTRY_EXT_CHECKSUM, "Checksum" },
        { NVRAM_NVAR_ENTRY_EXT_AUTH_WRITE, "AuthWrite" },
        { NVRAM_NVAR_ENTRY_EXT_TIME_BASED, "TimeBasedAuthWrite" },
    };
    ItemInfo info;
    info.bitsByMask("Extended attributes", attributes, names, 2);
    return info;
}

struct NvarEntry {
    UINT32 signature;
    UINT32 offset;
    UINT32 size;
    UINT8 attributes;
    UINT32 next;
    bool hasGuid; // Its own one
    EFI_GUID guid;
    bool hasGuidIndex; // Of the GUID store at the end
    UINT8 guidIndex;
    UString name;
    UINT32 headerSize; // With the GUID and the name
    UINT32 extendedSize;
};

static bool isSigned(const NvarEntry & entry)
{
    return entry.signature == NVRAM_NVAR_ENTRY_SIGNATURE;
}

static bool isEntryValid(const NvarEntry & entry)
{
    return isSigned(entry) && (entry.attributes & NVRAM_NVAR_ENTRY_VALID) != 0;
}

static bool isDataOnly(const NvarEntry & entry)
{
    return (entry.attributes & NVRAM_NVAR_ENTRY_DATA_ONLY) != 0;
}

static bool isLink(const NvarEntry & entry)
{
    return entry.next != NVRAM_NVAR_NO_NEXT_ENTRY;
}

static bool isEntryAt(const ByteReader & reader, const UINT32 offset)
{
    UINT32 signature = 0;
    return reader.read(offset, signature) && signature == NVRAM_NVAR_ENTRY_SIGNATURE;
}

// Finds the next entry with a signature, at the offset or behind others without one. The firmware steps over an
// entry that was never finished, or whose signature is damaged, by its size. That there is one behind them tells
// such entries from free space and GUIDs
static bool findSignedEntry(const ByteReader & reader, const UINT32 offset, UINT32 & signedOffset)
{
    signedOffset = offset;
    while (!isEntryAt(reader, signedOffset)) {
        // A size that doesn't fit leads behind the end, where no header can be read
        NVAR_ENTRY_HEADER header;
        if (!reader.read(signedOffset, header)
            || header.Size <= sizeof(header)
            || header.Size == NVRAM_NVAR_ERASED_SIZE)
            return false;
        signedOffset += header.Size;
    }
    return true;
}

// Reads the GUID or its index and the name, which follow the header. The bytes end with the entry
static bool readName(const UByteArray & bytes, NvarEntry & entry)
{
    const ByteReader reader(bytes);
    UINT32 offset = entry.headerSize;
    entry.hasGuid = (entry.attributes & NVRAM_NVAR_ENTRY_GUID) != 0;
    entry.hasGuidIndex = !entry.hasGuid;
    if (entry.hasGuid) {
        if (!reader.read(offset, entry.guid))
            return false;
        offset += (UINT32)sizeof(entry.guid);
    }
    else {
        if (!reader.read(offset, entry.guidIndex))
            return false;
        offset += (UINT32)sizeof(entry.guidIndex);
    }

    if (entry.attributes & NVRAM_NVAR_ENTRY_ASCII_NAME) {
        const int end = bytes.indexOf(UByteArray(1, '\0'), (int)offset);
        if (end < 0)
            return false;
        entry.name = uFromLatin1(bytes.constData() + offset, (UINT32)end - offset);
        entry.headerSize = (UINT32)end + 1;
        return true;
    }
    UINT16 character = 1;
    UINT32 end = offset;
    while (character != 0) {
        if (!reader.read(end, character))
            return false;
        end += (UINT32)sizeof(character);
    }
    entry.name = uFromUcs2(bytes.constData() + offset, end - offset);
    entry.headerSize = end;
    return true;
}

// The size of the extended header, or 0 for an entry without one or with one that can't be as large as it says
static UINT32 extendedHeaderSize(const UByteArray & bytes, const NvarEntry & entry)
{
    UINT16 size = 0;
    const UINT32 dataSize = entry.size - entry.headerSize;
    if (!(entry.attributes & NVRAM_NVAR_ENTRY_EXT_HEADER)
        || entry.size <= sizeof(NVAR_ENTRY_HEADER) + sizeof(size))
        return 0;
    if (!ByteReader(bytes).read(entry.size - sizeof(size), size) || size < sizeof(UINT8) + sizeof(size))
        return 0;
    return size <= dataSize ? size : 0;
}

// Reads the entry at the offset, or says why it has none
static bool readEntry(const UByteArray & store, const UINT32 offset, NvarEntry & entry, UString & reason)
{
    const ByteReader reader(store);
    NVAR_ENTRY_HEADER header;
    if (!reader.read(offset, header)) {
        reason = UString("its header doesn't fit in the store");
        return false;
    }
    entry = NvarEntry();
    entry.signature = header.Signature;
    entry.offset = offset;
    entry.size = header.Size;
    entry.attributes = header.Attributes;
    entry.next = header.Next;
    entry.headerSize = (UINT32)sizeof(header);
    if (entry.size <= sizeof(header)) {
        reason = usprintf("its size %Xh is too small", entry.size);
        return false;
    }
    if (!reader.fits(offset, entry.size)) {
        reason = usprintf("its size %Xh is larger than the rest of the store", entry.size);
        return false;
    }
    // An invalid entry isn't read any further
    if (!isEntryValid(entry))
        return true;

    const UByteArray bytes = store.mid(offset, entry.size);
    if (!isDataOnly(entry) && !readName(bytes, entry)) {
        reason = UString("its name has no end");
        return false;
    }
    entry.extendedSize = extendedHeaderSize(bytes, entry);
    return true;
}

// What the entries of a store have in common
struct NvarStore {
    ParserContext & context;
    const UByteArray bytes;
    const UModelIndex index;
    const UINT32 localOffset; // Of the bytes in the item
    const bool isPart;
    UINT32 guidCount;                      // Of the GUIDs at the end that the entries name
    std::map<UINT64, UModelIndex> targets; // The last entry that links to each offset
    std::vector<UINT32> unsignedOffsets;   // Of the entries without a signature, in ascending order
};

// The GUIDs stand at the end of the store in reverse order. A part of a store doesn't reach them
static bool readStoredGuid(const NvarStore & store, const UINT8 guidIndex, EFI_GUID & guid)
{
    const UINT64 distance = (UINT64)sizeof(guid) * (guidIndex + 1);
    const UINT64 size = (UINT64)store.bytes.size();
    return !store.isPart && distance <= size && ByteReader(store.bytes).read(size - distance, guid);
}

// Only the entries around an entry count, wherever their first store is in the image
static bool isNestedTooDeep(const TreeModel* model, const UModelIndex & entry)
{
    int level = 0;
    for (UModelIndex item = entry; item.isValid() && model->type(item) == Types::NvarEntry; item = item.parent())
        level++;
    return level > NVAR_MAX_NESTING_LEVEL;
}

static ItemInfo extendedHeaderInfo(const NvarEntry & entry, const UByteArray & bytes, bool & isChecksumValid)
{
    ItemInfo info;
    info.size("Extended header size", entry.extendedSize);
    const UINT32 offset = entry.size - entry.extendedSize;
    const UINT32 sizeFieldSize = (UINT32)sizeof(UINT16);
    const ByteReader reader(bytes);
    UINT8 attributes = 0;
    (void)reader.read(offset, attributes);
    info.add(nvarExtendedAttributesInfo(attributes));
    if ((attributes & NVRAM_NVAR_ENTRY_EXT_CHECKSUM)
        && entry.extendedSize >= sizeof(attributes) + sizeof(UINT8) + sizeFieldSize) {
        // Over the entry without its signature and link. The stored checksum makes the sum zero
        const UINT32 sizeOffset = (UINT32)offsetof(NVAR_ENTRY_HEADER, Size);
        UINT8 stored = 0;
        (void)reader.read(entry.size - sizeFieldSize - sizeof(stored), stored);
        const UINT8* start = reinterpret_cast<const UINT8*>(bytes.constData());
        UINT8 sum = entry.attributes;
        sum += calculateSum8(start + sizeOffset, sizeof(UINT16));
        sum += calculateSum8(start + entry.headerSize, entry.size - entry.headerSize);
        isChecksumValid = info.checksum("Checksum", stored, (UINT8)(stored - sum), 2);
    }
    if (!(attributes & NVRAM_NVAR_ENTRY_EXT_TIME_BASED))
        return info;

    NVAR_EXTENDED_HEADER header;
    if (entry.extendedSize >= offsetof(NVAR_EXTENDED_HEADER, Hash) + sizeFieldSize) {
        UINT64 timestamp = 0;
        (void)reader.read(offset + offsetof(NVAR_EXTENDED_HEADER, Timestamp), timestamp);
        info.hex("Timestamp", timestamp);
    }
    if (!isDataOnly(entry) && entry.extendedSize >= sizeof(header) + sizeFieldSize) {
        const UByteArray hash = bytes.mid(offset + offsetof(NVAR_EXTENDED_HEADER, Hash), sizeof(header.Hash));
        info.text("Hash", UString(hash.toHex().constData()));
    }
    return info;
}

static UString entryInfo(const NvarStore & store, const NvarEntry & entry, const UString & name,
                         const EFI_GUID* guid, bool & isChecksumValid)
{
    const UByteArray bytes = store.bytes.mid(entry.offset, entry.size);
    ItemInfo info;
    if (entry.signature == NVRAM_NVAR_ERASED_SIGNATURE)
        info.text("Signature", usprintf("%08Xh, never finished", entry.signature));
    else if (!isSigned(entry))
        info.text("Signature",
                  usprintf("%08Xh, should be %08Xh", entry.signature, (UINT32)NVRAM_NVAR_ENTRY_SIGNATURE));
    if (!name.isEmpty())
        info.text("Variable name", name);
    if (guid)
        info.text("Variable GUID", guidToUString(*guid, false));
    if (entry.hasGuidIndex)
        info.number("GUID index", entry.guidIndex);
    info.add(nvarAttributesInfo(entry.attributes));
    if (isLink(entry)) {
        const UINT64 next = (UINT64)entry.offset + entry.next;
        info.hex("Next node at offset", store.localOffset + next);
        // The firmware takes the data of the last entry in the chain that it can use
        const std::vector<UINT32> & others = store.unsignedOffsets;
        if (isEntryValid(entry) && std::binary_search(others.begin(), others.end(), next))
            info.text("Next node", UString("can't be used, so this data is the newest"));
    }
    if (entry.extendedSize > 0)
        info.add(extendedHeaderInfo(entry, bytes, isChecksumValid));
    return info.lines();
}

// The entry that the last link to this offset is in, if it is a valid one
static UModelIndex linkingEntry(const NvarStore & store, const TreeModel* model, const UINT32 offset)
{
    const std::map<UINT64, UModelIndex>::const_iterator target = store.targets.find(offset);
    NVAR_ENTRY_RECORD entryRecord;
    if (target == store.targets.end() || !model->record(target->second, entryRecord) || !entryRecord.isValid)
        return UModelIndex();
    return target->second;
}

static void addEntry(NvarStore & store, const NvarEntry & entry)
{
    TreeModel* model = store.context.model;
    NVAR_ENTRY_RECORD entryRecord = { };
    entryRecord.emptyByte = NVRAM_ERASED_BYTE;
    entryRecord.next = NVRAM_NVAR_NO_NEXT_ENTRY;
    entryRecord.isValid = isEntryValid(entry);
    if (entryRecord.isValid)
        entryRecord.next = entry.next;

    UINT8 subtype = Subtypes::FullNvarEntry;
    UString name;
    UString text = entry.name;
    EFI_GUID guid = entry.guid;
    bool isGuidKnown = entry.hasGuid;
    if (!entryRecord.isValid) {
        subtype = Subtypes::InvalidNvarEntry;
        name = UString("Invalid");
    }
    else if (isDataOnly(entry)) {
        // The GUID and the name are the ones of the entry that links to this one
        const UModelIndex previous = linkingEntry(store, model, entry.offset);
        if (previous.isValid()) {
            subtype = isLink(entry) ? Subtypes::LinkNvarEntry : Subtypes::DataNvarEntry;
            name = model->name(previous);
            text = model->text(previous);
        }
        else {
            subtype = Subtypes::InvalidLinkNvarEntry;
            name = UString("InvalidLink");
            entryRecord.isValid = FALSE;
        }
    }
    else {
        if (isLink(entry))
            subtype = Subtypes::LinkNvarEntry;
        if (entry.hasGuidIndex) {
            store.guidCount = std::max<UINT32>(store.guidCount, entry.guidIndex + 1);
            isGuidKnown = readStoredGuid(store, entry.guidIndex, guid);
        }
        if (isGuidKnown)
            name = guidToUString(guid);
    }

    const EFI_GUID* knownGuid = isGuidKnown ? &guid : NULL;
    const UINT32 bodySize = entry.size - entry.headerSize - entry.extendedSize;
    const UByteArray body = store.bytes.mid(entry.offset + entry.headerSize, bodySize);
    bool isChecksumValid = true;
    const UString info = entryInfo(store, entry, text, knownGuid, isChecksumValid);
    const UModelIndex index = model->addItem(
        store.localOffset + entry.offset, Types::NvarEntry, subtype, name, text, info,
        store.bytes.mid(entry.offset, entry.headerSize), body,
        store.bytes.mid(entry.offset + entry.size - entry.extendedSize, entry.extendedSize), store.index);
    model->addRecord(index, entryRecord);
    if (!isChecksumValid)
        store.context.msgError(NvarMessages::EntryChecksumInvalid, UString("NVAR entry checksum is invalid"),
                               index);
    if (isLink(entry))
        store.targets[(UINT64)entry.offset + entry.next] = index;

    // The data can be a store itself
    if ((subtype == Subtypes::DataNvarEntry || subtype == Subtypes::FullNvarEntry)
        && isEntryAt(ByteReader(body), 0)
        && !isNestedTooDeep(store.context.model, index))
        (void)parseAmiNvar(store.context, index);
    parseSecureBootKeyVariable(store.context, text, index);
}

// How many GUIDs that no entry names any more stand between the free space and the ones in use. Blank bytes fewer
// than the header of an entry has can be a damaged entry, and a GUID doesn't start with four of them
static UINT32 unusedGuidCount(const UByteArray & rest, const UINT32 usedCount)
{
    const UINT32 size = (UINT32)rest.size();
    UINT32 blankSize = 0;
    while (blankSize < size && (UINT8)rest.at(blankSize) == NVRAM_ERASED_BYTE)
        blankSize++;
    const UINT32 guidSize = (UINT32)sizeof(EFI_GUID);
    const UINT32 count = (size - blankSize + guidSize - 1) / guidSize;
    if (usedCount + count > NVRAM_NVAR_MAX_GUIDS || count * guidSize + sizeof(NVAR_ENTRY_HEADER) > size)
        return 0;
    const UINT32 start = size - count * guidSize;
    if (blankSize - start >= sizeof(UINT32))
        return 0;
    return count;
}

// Adds what is behind the last entry: free space or a padding, and the GUIDs at the very end. GUIDs that don't fit
// behind a damaged entry are no damage of their own
static void addStoreEnd(const NvarStore & store, const UINT32 offset, const bool isDamaged)
{
    const UINT32 restSize = (UINT32)store.bytes.size() - offset;
    if (restSize == 0)
        return;
    const UINT32 guidSize = (UINT32)sizeof(EFI_GUID);
    UINT32 guidCount = store.guidCount;
    if (guidCount * guidSize <= restSize) {
        guidCount += unusedGuidCount(store.bytes.mid(offset, restSize - guidCount * guidSize), guidCount);
    }
    else {
        guidCount = 0;
        if (!isDamaged)
            store.context.msgError(NvarMessages::GuidStoreTooBig,
                                   usprintf("GUID store with %u GUIDs doesn't fit into the rest of the NVAR "
                                            "store, ignored",
                                            store.guidCount),
                                   store.index);
    }
    TreeModel* model = store.context.model;
    const UINT32 guidsSize = guidCount * guidSize;
    const UINT32 size = restSize - guidsSize;
    addStoreRest(model, store.localOffset + offset, store.bytes.mid(offset, size), store.index);
    if (guidsSize == 0)
        return;
    ItemInfo info;
    info.number("GUIDs in store", guidCount);
    model->addItem(store.localOffset + offset + size, Types::NvarGuidStore, 0, UString("GUID store"), UString(),
                   info.lines(), UByteArray(), store.bytes.mid(offset + size, guidsSize), UByteArray(),
                   store.index);
}

USTATUS parseAmiNvar(ParserContext & context, const UModelIndex & index, const bool probe, const UINT32 partOffset,
                     const UINT32 partSize)
{
    if (!index.isValid())
        return U_INVALID_PARAMETER;

    TreeModel* model = context.model;
    const bool isPart = partSize != NVAR_WHOLE_BODY;
    const UByteArray body = model->wholeBody(index);
    const UByteArray bytes = isPart ? body.mid(partOffset, partSize) : body;
    if (isUniformByte(bytes, NVRAM_ERASED_BYTE) && probe)
        return U_STORES_NOT_FOUND;

    // The items are only added once it is clear that a probe found a store
    const ByteReader reader(bytes);
    std::vector<NvarEntry> entries;
    std::vector<UINT32> unsignedOffsets;
    UINT32 end = 0;
    UINT32 signedOffset = 0;
    UString reason;
    bool hasEntry = isEntryAt(reader, 0);
    while (hasEntry) {
        NvarEntry entry;
        if (!readEntry(bytes, end, entry, reason))
            break;
        entries.push_back(entry);
        if (!isSigned(entry))
            unsignedOffsets.push_back(end);
        end += entry.size;
        // One search for all entries in front of the next one with a signature
        if (end > signedOffset)
            hasEntry = findSignedEntry(reader, end, signedOffset);
    }
    if (!reason.isEmpty()) {
        if (!probe)
            context.msgError(NvarMessages::EntryUnreadable,
                             usprintf("NVAR entry at offset %Xh can't be parsed: ", end) + reason, index);
        if (probe || entries.empty())
            return U_INVALID_STORE;
    }
    else if (entries.empty() && !isUniformByte(bytes, NVRAM_ERASED_BYTE)) {
        if (!probe)
            context.msgError(NvarMessages::FileUnreadable, UString("File can't be parsed as NVAR variable store"),
                             index);
        return U_INVALID_FILE;
    }

    if (!context.hasRoomForItems(entries.size(), index))
        return U_SUCCESS;
    const UINT32 localOffset = (UINT32)model->headerSize(index) + partOffset;
    NvarStore store = { context,        bytes, index, localOffset, isPart, 0, std::map<UINT64, UModelIndex>(),
                        unsignedOffsets };
    for (size_t i = 0; i < entries.size(); i++)
        addEntry(store, entries[i]);
    const bool isDamaged = !reason.isEmpty();
    addStoreEnd(store, end, isDamaged);
    return isDamaged ? U_INVALID_STORE : U_SUCCESS;
}

// The bits of a file state that no store in use has set
#define UNUSABLE_STORE_STATE_BITS (EFI_FILE_HEADER_INVALID | EFI_FILE_UNUSED_STATE_BITS)

// The state of the file around a store, in which the bits that were written are set
static UINT8 stateOfStore(const TreeModel* model, const UModelIndex & file)
{
    const UByteArray headerBytes = model->header(file);
    EFI_FFS_FILE_HEADER header;
    FILE_RECORD fileRecord = { };
    if (!ByteReader(headerBytes).read(0, header) || !model->record(file, fileRecord))
        return 0;
    return (UINT8)(header.State ^ fileRecord.emptyByte);
}

static bool isUsableStore(const UINT8 state)
{
    return (state & EFI_FILE_DATA_VALID) != 0 && (state & UNUSABLE_STORE_STATE_BITS) == 0;
}

// Whether the firmware uses the first of two stores, one of which is usable at least. It looks for a deleted one
// first, then for one that is marked for an update. The order of the two only counts when both are alike
static bool isFirstStoreInUse(const UINT8 first, const UINT8 second)
{
    if (!isUsableStore(first) || !isUsableStore(second))
        return isUsableStore(first);
    if (second & EFI_FILE_DELETED)
        return true;
    if (first & EFI_FILE_DELETED)
        return false;
    return !(first & EFI_FILE_MARKED_FOR_UPDATE) || (second & EFI_FILE_MARKED_FOR_UPDATE);
}

// The two copies of a store lie in volumes of the same size, which are next to each other or in the same item. An
// image with two whole firmware images has a store in each of them, and those have nothing to do with each other
static bool areStoreCopies(const TreeModel* model, const UModelIndex & first, const UModelIndex & second)
{
    const UModelIndex firstVolume = model->parent(first);
    const UModelIndex secondVolume = model->parent(second);
    const UINT32 size = model->fullSize(firstVolume);
    if (model->type(firstVolume) != Types::Volume || model->type(secondVolume) != Types::Volume)
        return false;
    if (firstVolume == secondVolume || model->fullSize(secondVolume) != size)
        return false;
    return model->parent(firstVolume) == model->parent(secondVolume)
        || (UINT64)model->base(firstVolume) + size == model->base(secondVolume);
}

void tellCurrentNvarStore(ParserContext & context)
{
    TreeModel* model = context.model;
    const std::vector<UModelIndex> & files = context.itemsToVerify[ItemLists::NvarStores];
    std::vector<UModelIndex> stores;
    for (size_t i = 0; i < files.size(); i++) {
        if (!model->compressed(files[i]))
            stores.push_back(files[i]);
    }
    if (stores.size() != 2 || !areStoreCopies(model, stores[0], stores[1]))
        return;
    const UINT8 firstState = stateOfStore(model, stores[0]);
    const UINT8 secondState = stateOfStore(model, stores[1]);
    if (!isUsableStore(firstState) && !isUsableStore(secondState))
        return;
    const bool isFirst = isFirstStoreInUse(firstState, secondState);
    for (size_t i = 0; i < stores.size(); i++) {
        const bool isCurrent = isFirst == (i == 0);
        ItemInfo info;
        info.yesNo("Current copy", isCurrent);
        model->addInfoLine(stores[i], info.lines());
    }
}
