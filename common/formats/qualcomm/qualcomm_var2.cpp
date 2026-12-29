/* qualcomm_var2.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of Qualcomm's VAR2 stores, called through the table of formats.
 */

#include "qualcomm_var2.h"

#include "../../bytereader.h"
#include "../../iteminfo.h"
#include "../../parsercontext.h"
#include "../../types.h"
#include "../../utility.h"
#include "../../third-party/zlib/zlib.h"
#include "../formats.h"
#include "../uefi/uefi_secure_boot_keys.h"
#include "../uefi/uefi_vss.h"

// What the parts of a time can be, where a date before UEFI is none
#define FIRST_YEAR 1900
#define LAST_YEAR  9999
#define MONTHS     12
#define MONTH_DAYS 31
#define HOURS      24
#define MINUTES    60
#define SECONDS    60

static UINT32 crc32Of(const UByteArray & data)
{
    return (UINT32)crc32(0, reinterpret_cast<const UINT8*>(data.constData()), (uInt)data.size());
}

// Reads the header of a store, which can be cut off
static bool readStoreHeader(const ByteReader & reader, const UINT64 offset, VAR2_STORE_HEADER & header)
{
    if (!reader.read(offset, header)
        || header.Signature != VAR2_STORE_SIGNATURE
        || header.VersionMajor != VAR2_STORE_VERSION_MAJOR
        || header.VersionMinor != VAR2_STORE_VERSION_MINOR)
        return false;
    return header.UsedSize >= sizeof(header)
        && header.UsedSize <= header.Size
        && header.Size % DSTR_PAGE_SIZE == 0;
}

static bool readStore(const ByteReader & reader, const UINT64 offset, VAR2_STORE_HEADER & header)
{
    return readStoreHeader(reader, offset, header) && reader.fits(offset, header.Size);
}

// Reads the header of a page that fits the store
static bool readPage(const ByteReader & reader, const UINT64 offset, const VAR2_STORE_HEADER & store,
                     DSTR_PAGE_HEADER & page)
{
    return reader.fits(offset, DSTR_PAGE_SIZE)
        && reader.read(offset, page)
        && page.Signature == DSTR_PAGE_SIGNATURE
        && page.StorePages == store.Size / DSTR_PAGE_SIZE;
}

static UINT32 headerCrcOf(const UByteArray & page)
{
    return crc32Of(page.left((UINT32)offsetof(DSTR_PAGE_HEADER, HeaderCrc32)));
}

// The size of a page whose store can't be read, with that store when the same page lies behind it, or 0 for none.
// Without a right checksum it can be other data, and in front of a store that is only cut off it stays a padding
static UINT32 pageWithoutStoreSize(const RawAreaSearch & search, const UINT32 offset)
{
    DSTR_PAGE_HEADER page;
    if (!search.reader.fits(offset, DSTR_PAGE_SIZE)
        || !search.reader.read(offset, page)
        || page.Signature != DSTR_PAGE_SIGNATURE)
        return 0;
    const UByteArray bytes = search.data.mid(offset, DSTR_PAGE_SIZE);
    if (page.HeaderCrc32 != headerCrcOf(bytes))
        return 0;

    const UINT64 storeOffset = (UINT64)offset + DSTR_PAGE_SIZE;
    VAR2_STORE_HEADER store;
    if (readStoreHeader(search.reader, storeOffset, store)) {
        const bool isCutOff = store.Size / DSTR_PAGE_SIZE == page.StorePages;
        return isCutOff ? 0 : DSTR_PAGE_SIZE;
    }
    const UINT64 end = storeOffset + (UINT64)page.StorePages * DSTR_PAGE_SIZE;
    if (page.StorePages == 0
        || !search.reader.fits(end, DSTR_PAGE_SIZE)
        || search.data.mid((UINT32)end, DSTR_PAGE_SIZE) != bytes)
        return DSTR_PAGE_SIZE;
    return (UINT32)(end + DSTR_PAGE_SIZE - offset);
}

UINT32 qualcommVar2Size(RawAreaSearch & search, const UINT32 offset)
{
    VAR2_STORE_HEADER store;
    DSTR_PAGE_HEADER page;
    UINT64 end = offset;
    if (!readStore(search.reader, end, store)) {
        end += DSTR_PAGE_SIZE;
        if (!readStore(search.reader, end, store) || !readPage(search.reader, offset, store, page))
            return pageWithoutStoreSize(search, offset);
    }
    end += store.Size;
    if (readPage(search.reader, end, store, page))
        end += DSTR_PAGE_SIZE;
    return (UINT32)(end - offset);
}

// The bytes of a store and what the pages around it are compared with, if they have one
struct Var2Store {
    bool isUsable;
    VAR2_STORE_HEADER header;
    UByteArray bytes;
    UINT32 crc;
};

static ItemInfo pageInfo(const DSTR_PAGE_HEADER & page, const UINT32 headerCrc, const Var2Store & store)
{
    ItemInfo info;
    info.text("Version", usprintf("%u.%u", page.VersionMajor, page.VersionMinor));
    info.hex("Generation", page.Generation);
    info.number("Generation modulo 4", page.GenerationModulo4);
    info.size("Store size", (UINT32)page.StorePages * DSTR_PAGE_SIZE);
    info.number("Used pages", page.UsedPages);
    if (store.isUsable)
        info.checksum("Store CRC32", page.StoreCrc32, store.crc, 8);
    else
        info.phrases("Store CRC32", usprintf("%08Xh, not verified, no usable store", (UINT32)page.StoreCrc32));
    info.checksum("Header CRC32", page.HeaderCrc32, headerCrc, 8);
    info.hex("Unknown", page.Unknown);
    const UByteArray unknownData(reinterpret_cast<const char*>(page.UnknownData), sizeof(page.UnknownData));
    const char* const contents = isUniformByte(unknownData, 0) ? "all zero" : "not zero";
    info.phrases(
        "Unknown data",
        usprintf("%Xh bytes at %Xh, ", DSTR_UNKNOWN_DATA_SIZE, (UINT32)offsetof(DSTR_PAGE_HEADER, UnknownData))
            + UString(contents));
    return info;
}

// The page behind a store is the one in front of it once more, so what is wrong with it is said only once
static void addPage(ParserContext & context, const UByteArray & bytes, const Var2Store & store,
                    const bool isRepeated, const UINT32 localOffset, const UModelIndex & parent)
{
    DSTR_PAGE_HEADER page = { };
    (void)ByteReader(bytes).read(0, page);
    const UINT32 headerCrc = headerCrcOf(bytes);
    const UModelIndex index = context.model->addItem(
        localOffset, Types::DstrPage, 0, UString("DStr page"), UString(), pageInfo(page, headerCrc, store).lines(),
        bytes.left(sizeof(page)), bytes.mid(sizeof(page)), UByteArray(), parent);
    context.addPin(index, PinReasons::WrittenAtRunTime);
    if (isRepeated)
        return;
    if (page.HeaderCrc32 != headerCrc)
        context.msgError(Var2Messages::PageChecksumInvalid, UString("DStr page header checksum is invalid"),
                         index);
    if (!store.isUsable)
        context.msgWarning(Var2Messages::StoreUnusable, UString("No usable VAR2 store belongs to the DStr page"),
                           index);
    else if (page.StoreCrc32 != store.crc)
        context.msgError(Var2Messages::StoreChecksumInvalid,
                         UString("VAR2 store doesn't match the checksum in its DStr page"), index);
}

static UINT32 dataOffsetOf(const VAR2_VARIABLE_HEADER & header)
{
    return ALIGN4((UINT32)sizeof(header) + header.NameSize);
}

// Reads the header of a variable whose name and data fit in it
static bool readVariable(const ByteReader & group, const UINT32 offset, VAR2_VARIABLE_HEADER & header)
{
    if (!group.read(offset, header) || !group.fits(offset, header.Size))
        return false;
    const bool hasName = header.NameSize >= sizeof(UINT16) && header.NameSize % sizeof(UINT16) == 0;
    return hasName && (UINT64)dataOffsetOf(header) + header.DataSize <= header.Size;
}

// Not every variable has a date where its time is
static UString timeText(const VAR2_TIME & time)
{
    const bool isYear = time.Year >= FIRST_YEAR && time.Year <= LAST_YEAR;
    const bool isDay = time.Month >= 1 && time.Month <= MONTHS && time.Day >= 1 && time.Day <= MONTH_DAYS;
    const bool isHour = time.Hour < HOURS && time.Minute < MINUTES && time.Second < SECONDS;
    if (time.Reserved != 0 || !isYear || !isDay || !isHour)
        return UString("no valid date");
    return dateText(time.Year, time.Month, time.Day)
        + usprintf("T%02u:%02u:%02u", time.Hour, time.Minute, time.Second);
}

struct Var2Group {
    UByteArray bytes;
    EFI_GUID guid;
    bool hasTimes;
    UModelIndex index;
};

static void addVariable(ParserContext & context, const Var2Group & group, const UINT32 offset,
                        const VAR2_VARIABLE_HEADER & header)
{
    const UByteArray bytes = group.bytes.mid(offset, header.Size);
    const UINT32 dataOffset = dataOffsetOf(header);
    const UINT32 dataEnd = dataOffset + header.DataSize;
    const UString name = uFromUcs2(bytes.constData() + sizeof(header), header.NameSize);
    ItemInfo info;
    if (!name.isEmpty())
        info.text("Variable name", name);
    info.text("Variable GUID", guidToUString(group.guid, false));
    UINT32 knownSize =
        ALIGN4((UINT32)sizeof(header) + VAR2_COUNTED_TWICE + header.NameSize) + ALIGN4(header.DataSize);
    VAR2_TIME time = { };
    if (group.hasTimes && ByteReader(bytes).read(ALIGN4(dataEnd), time)) {
        info.text("Time", timeText(time));
        knownSize += (UINT32)sizeof(time);
    }
    if (header.Size > knownSize)
        info.text("Unknown data", usprintf("%Xh bytes at the end", header.Size - knownSize));
    const UModelIndex index = context.model->addItem(
        offset, Types::Var2Entry, Subtypes::VariableVar2Entry, guidToUString(group.guid), name, info.lines(),
        bytes.left(dataOffset), bytes.mid(dataOffset, header.DataSize), bytes.mid(dataEnd), group.index);
    parseSecureBootKeyVariable(context, name, index);
}

static void addGroup(ParserContext & context, const UByteArray & bytes, const VAR2_STORE_HEADER & store,
                     const UINT32 localOffset, const UModelIndex & parent)
{
    VAR2_GROUP_HEADER header = { };
    (void)ByteReader(bytes).read(0, header);
    ItemInfo info;
    info.text("Variable GUID", guidToUString(header.VendorGuid, false));
    Var2Group group = { bytes, header.VendorGuid, false, UModelIndex() };
    group.hasTimes = (store.Attributes & NVRAM_VSS_VARIABLE_TIME_BASED_AUTHENTICATED_WRITE_ACCESS) != 0;
    group.index = context.model->addItem(
        localOffset, Types::Var2Entry, Subtypes::GroupVar2Entry, guidToUString(header.VendorGuid), UString(),
        info.lines(), bytes.left(sizeof(header)), bytes.mid(sizeof(header)), UByteArray(), parent);

    const ByteReader reader(bytes);
    UINT32 offset = sizeof(header);
    while (offset < (UINT32)bytes.size()) {
        if (context.hasMaxItems(group.index)) {
            addPadding(context.model, offset, bytes.mid(offset), group.index);
            return;
        }
        VAR2_VARIABLE_HEADER variable;
        if (!readVariable(reader, offset, variable)) {
            context.msgError(Var2Messages::EntryInvalid,
                             usprintf("VAR2 variable at offset %Xh doesn't fit in its group", offset),
                             group.index);
            addPadding(context.model, offset, bytes.mid(offset), group.index);
            return;
        }
        addVariable(context, group, offset, variable);
        offset += variable.Size;
    }
}

static UModelIndex addStore(ParserContext & context, const Var2Store & store, const UINT32 localOffset,
                            const UModelIndex & parent)
{
    const VAR2_STORE_HEADER & header = store.header;
    ItemInfo info;
    info.text("Version", usprintf("%u.%u", (UINT32)header.VersionMajor, (UINT32)header.VersionMinor));
    info.size("Used size", header.UsedSize);
    info.add(vssAttributesInfo(header.Attributes));
    const UModelIndex index = context.model->addItem(localOffset, Types::Var2Store, 0, UString("VAR2 store"),
                                                     UString(), info.lines(), store.bytes.left(sizeof(header)),
                                                     store.bytes.mid(sizeof(header)), UByteArray(), parent);
    context.addPin(index, PinReasons::WrittenAtRunTime);

    const UByteArray used = store.bytes.left(header.UsedSize);
    const ByteReader reader(used);
    UINT32 offset = sizeof(header);
    while (offset < header.UsedSize) {
        if (context.hasMaxItems(index)) {
            addPadding(context.model, offset, used.mid(offset), index);
            break;
        }
        VAR2_GROUP_HEADER group;
        if (!reader.read(offset, group) || group.Size < sizeof(group) || !reader.fits(offset, group.Size)) {
            context.msgError(
                Var2Messages::GroupInvalid,
                usprintf("VAR2 group at offset %Xh doesn't fit in the used part of its store", offset), index);
            addPadding(context.model, offset, used.mid(offset), index);
            break;
        }
        addGroup(context, used.mid(offset, group.Size), header, offset, index);
        offset += group.Size;
    }
    addStoreRest(context.model, header.UsedSize, store.bytes.mid(header.UsedSize), index, 0);
    return index;
}

static VAR2_STORE_HEADER headerOf(const TreeModel* model, const UModelIndex & store)
{
    VAR2_STORE_HEADER header = { };
    const UByteArray bytes = model->header(store);
    (void)ByteReader(bytes).read(0, header);
    return header;
}

// The other copy of a store, when one with the same attributes lies in front of it with nothing but their pages
// between them
static UModelIndex copyInFrontOf(const TreeModel* model, const UModelIndex & store)
{
    const UModelIndex parent = model->parent(store);
    int row = store.row() - 1;
    while (row >= 0 && model->type(model->index(row, 0, parent)) == Types::DstrPage)
        row--;
    if (row < 0)
        return UModelIndex();
    const UModelIndex other = model->index(row, 0, parent);
    if (model->type(other) != Types::Var2Store
        || headerOf(model, other).Attributes != headerOf(model, store).Attributes)
        return UModelIndex();
    return other;
}

// The generation of a store, by the first of the pages around it whose checksums are both right
static bool generationOf(const TreeModel* model, const UModelIndex & store, UINT32 & generation)
{
    const UINT32 usedBody = headerOf(model, store).UsedSize - (UINT32)sizeof(VAR2_STORE_HEADER);
    const UINT32 storeCrc = crc32Of(model->header(store) + model->body(store).left(usedBody));
    const int rows[] = { store.row() - 1, store.row() + 1 };
    for (size_t i = 0; i < sizeof(rows) / sizeof(rows[0]); i++) {
        const UModelIndex index = model->index(rows[i], 0, model->parent(store));
        if (!index.isValid() || model->type(index) != Types::DstrPage)
            continue;
        const UByteArray bytes = model->header(index);
        DSTR_PAGE_HEADER page = { };
        (void)ByteReader(bytes).read(0, page);
        generation = page.Generation;
        if (page.StoreCrc32 == storeCrc && page.HeaderCrc32 == headerCrcOf(bytes))
            return true;
    }
    return false;
}

static void addNewerLine(TreeModel* model, const UModelIndex & store, const bool isNewer)
{
    ItemInfo info;
    info.yesNo("Newer copy", isNewer);
    model->addInfoLine(store, info.lines());
}

// Says which of two copies was written last. The firmware writes them in turn
static void tellNewerCopy(TreeModel* model, const UModelIndex & store)
{
    const UModelIndex other = copyInFrontOf(model, store);
    if (!other.isValid() || copyInFrontOf(model, other).isValid())
        return;
    UINT32 first = 0;
    UINT32 second = 0;
    if (!generationOf(model, other, first) || !generationOf(model, store, second) || first == second)
        return;
    addNewerLine(model, other, first > second);
    addNewerLine(model, store, second > first);
}

// Adds a page whose store can't be read, and the same page behind it if that is there
static void addPagesWithoutStore(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                                 const UModelIndex & parent)
{
    const Var2Store store = { };
    addPage(context, data.left(DSTR_PAGE_SIZE), store, false, localOffset, parent);
    const UINT32 lastPage = (UINT32)data.size() - DSTR_PAGE_SIZE;
    if (lastPage == 0)
        return;
    addPadding(context.model, localOffset + DSTR_PAGE_SIZE, data.mid(DSTR_PAGE_SIZE, lastPage - DSTR_PAGE_SIZE),
               parent);
    addPage(context, data.mid(lastPage), store, true, localOffset + lastPage, parent);
}

USTATUS parseQualcommVar2(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                          const UModelIndex & parent)
{
    Var2Store store = { };
    const ByteReader reader(data);
    const bool hasPageInFront = !readStore(reader, 0, store.header);
    UINT32 storeOffset = 0;
    if (hasPageInFront) {
        storeOffset = DSTR_PAGE_SIZE;
        if (!readStore(reader, storeOffset, store.header)) {
            addPagesWithoutStore(context, data, localOffset, parent);
            return U_SUCCESS;
        }
    }
    store.isUsable = true;
    store.bytes = data.mid(storeOffset, store.header.Size);
    store.crc = crc32Of(store.bytes.left(store.header.UsedSize));

    const UByteArray pageInFront = data.left(storeOffset);
    if (hasPageInFront)
        addPage(context, pageInFront, store, false, localOffset, parent);
    const UModelIndex index = addStore(context, store, localOffset + storeOffset, parent);
    const UINT32 storeEnd = storeOffset + store.header.Size;
    const UByteArray pageBehind = data.mid(storeEnd);
    const bool isRepeated = pageBehind == pageInFront;
    if (!pageBehind.isEmpty())
        addPage(context, pageBehind, store, isRepeated, localOffset + storeEnd, parent);
    if (hasPageInFront && !pageBehind.isEmpty() && !isRepeated)
        context.msgWarning(Var2Messages::PagesDiffer,
                           UString("DStr pages in front of a VAR2 store and behind it differ"), index);
    tellNewerCopy(context.model, index);
    return U_SUCCESS;
}
