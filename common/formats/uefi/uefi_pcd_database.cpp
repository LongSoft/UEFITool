/* uefi_pcd_database.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of EDK2's databases of platform settings, called through the table of formats.
 */

#include "uefi_pcd_database.h"

#include <algorithm>
#include <map>
#include <set>
#include <utility>
#include <vector>

#include "../../bytereader.h"
#include "../../ffs.h"
#include "../../iteminfo.h"
#include "../../nvram.h"
#include "../../parsercontext.h"
#include "../../types.h"
#include "../../utility.h"
#include "../formats.h"

const UByteArray PCD_PEI_MODULE_GUID("\x4F\xDA\x3A\x9B\x56\xAE\x24\x4C\x8D\xEA\xF0\x3B\x75\x58\xAE\x50", 16);

// How much of a token's data its info shows
#define PCD_MAX_SHOWN_TEXT  40
#define PCD_MAX_SHOWN_BYTES 16

// The header of any version
struct PcdHeader {
    PCD_DATABASE_START start;
    PCD_DATABASE_TABLES tables;
    UINT32 size;       // Of the header
    UINT32 fullLength; // With the differences of all SKUs
    UINT32 skuIdSize;
};

static bool readHeader(const ByteReader & reader, const UINT64 offset, PcdHeader & header)
{
    if (!reader.read(offset, header.start)
        || header.start.Version < PCD_DATABASE_VERSION_4
        || header.start.Version > PCD_DATABASE_VERSION_7)
        return false;

    UINT64 tablesOffset = offset + sizeof(header.start);
    header.size = PCD_HEADER_SIZE_4;
    header.skuIdSize = sizeof(UINT8);
    if (header.start.Version >= PCD_DATABASE_VERSION_6) {
        header.size = PCD_HEADER_SIZE_6;
        header.skuIdSize = sizeof(UINT64);
        tablesOffset += sizeof(UINT64);
    }
    header.fullLength = header.start.Length;
    if (header.start.Version == PCD_DATABASE_VERSION_7) {
        header.size = PCD_HEADER_SIZE_7;
        if (!reader.read(tablesOffset, header.fullLength))
            return false;
        tablesOffset += sizeof(header.fullLength);
    }
    return reader.read(tablesOffset, header.tables);
}

UINT32 pcdDatabaseSize(RawAreaSearch & search, const UINT32 offset)
{
    PcdHeader header;
    if (search.data.mid((int)offset, PCD_DATABASE_GUID.size()) != PCD_DATABASE_GUID
        || !readHeader(search.reader, offset, header))
        return 0;
    // Every public number is the one of a token
    if (header.start.Length < header.size
        || header.fullLength < header.start.Length
        || header.tables.PublicTokenCount > header.tables.LocalTokenCount
        || !search.reader.fits(offset, header.fullLength))
        return 0;
    return header.fullLength;
}

// The name of the first table that doesn't fit in the database, or NULL if all do. The size of the string table
// isn't known, and the size table is checked with the tokens, as only they tell how long it is
static const char* tableOutside(const PcdHeader & header)
{
    const PCD_DATABASE_TABLES & tables = header.tables;
    const struct {
        const char* name;
        UINT32 offset;
        UINT64 size;
    } all[] = {
        { "Token table", tables.LocalTokenOffset, (UINT64)tables.LocalTokenCount * sizeof(UINT32) },
        { "Map of public tokens", tables.PublicTokenOffset,
          (UINT64)tables.PublicTokenCount * sizeof(PCD_PUBLIC_TOKEN) },
        { "GUID table", tables.GuidOffset, (UINT64)tables.GuidCount * sizeof(EFI_GUID) },
        { "String table", tables.StringOffset, 0 },
        { "Size table", tables.SizeOffset, 0 },
        { "SKU table", tables.SkuOffset, header.skuIdSize },
    };
    for (size_t i = 0; i < sizeof(all) / sizeof(all[0]); i++) {
        if (all[i].offset < header.size || all[i].offset + all[i].size > header.start.Length)
            return all[i].name;
    }
    return NULL;
}

// What the SKUs other than the default one change. Each place is an offset in the database and the SKU's position
struct PcdDifferences {
    UINT32 skus;
    UINT32 changedSkus;
    UINT32 end; // Of the last entry that is valid
    std::vector<std::pair<UINT32, UINT32>> places;
};

static PcdDifferences readDifferences(const ByteReader & reader, const PcdHeader & header)
{
    PcdDifferences differences = { 0, 0, header.start.Length, std::vector<std::pair<UINT32, UINT32>>() };
    PCD_SKU_DIFFERENCES sku;
    while (differences.end < header.fullLength && reader.read(differences.end, sku)) {
        const UINT64 start = (UINT64)differences.end + sizeof(sku);
        std::vector<UINT32> changes;
        if (sku.Length < sizeof(sku)
            || !reader.readArray(start, (sku.Length - sizeof(sku)) / sizeof(UINT32), changes))
            break;
        for (size_t i = 0; i < changes.size(); i++)
            differences.places.push_back(
                std::make_pair(changes[i] & PCD_DIFFERENCE_OFFSET_MASK, differences.skus));
        differences.skus++;
        if (!changes.empty())
            differences.changedSkus++;
        differences.end = (UINT32)std::min(ALIGN8((UINT64)differences.end + sku.Length), reader.size());
    }
    std::sort(differences.places.begin(), differences.places.end());
    return differences;
}

static UINT64 readSkuCount(const ByteReader & reader, const PcdHeader & header)
{
    UINT64 count = 0;
    UINT8 shortCount = 0;
    if (header.skuIdSize == sizeof(count))
        (void)reader.read(header.tables.SkuOffset, count);
    else if (reader.read(header.tables.SkuOffset, shortCount))
        count = shortCount;
    return count;
}

USTATUS parsePcdDatabase(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                         const UModelIndex & parent)
{
    const ByteReader reader(data);
    PcdHeader header;
    if (!readHeader(reader, 0, header))
        return U_INVALID_STORE;

    const PCD_DATABASE_TABLES & tables = header.tables;
    const char* outside = tableOutside(header);
    ItemInfo info;
    info.number("Version", header.start.Version);
    PcdDifferences differences = { 0, 0, header.fullLength, std::vector<std::pair<UINT32, UINT32>>() };
    if (outside == NULL) {
        info.number("SKUs", readSkuCount(reader, header));
        differences = readDifferences(reader, header);
        if (differences.skus != 0)
            info.phrases("Other SKUs",
                         usprintf("%u, %u with differences", differences.skus, differences.changedSkus));
    }
    info.number("Tokens", tables.LocalTokenCount);
    info.number("Public tokens", tables.PublicTokenCount);
    info.size("Values not stored", tables.NotStoredSize);

    // The public tokens are the items, so their map is the body, and all around it the header and the tail
    UINT32 headerSize = header.size;
    UINT32 bodyEnd = (UINT32)data.size();
    if (outside == NULL && tables.PublicTokenCount != 0) {
        headerSize = tables.PublicTokenOffset;
        bodyEnd = headerSize + tables.PublicTokenCount * (UINT32)sizeof(PCD_PUBLIC_TOKEN);
    }
    const UModelIndex index =
        context.model->addItem(localOffset, Types::PcdDatabase, 0, UString("PCD database"), UString(),
                               info.toString(), data.left(headerSize), data.mid(headerSize, bodyEnd - headerSize),
                               data.mid(bodyEnd), fixedStateInRawArea(context.model, parent), parent);
    if (outside != NULL) {
        context.msgError(PcdMessages::TableOutside,
                         UString(outside) + UString(" of the PCD database doesn't fit in it"), index);
        return U_SUCCESS;
    }
    if (differences.end != header.fullLength)
        context.msgError(PcdMessages::DifferencesInvalid,
                         usprintf("SKU differences of the PCD database at %Xh are invalid", differences.end),
                         index);
    context.verifyLater(ItemLists::PcdDatabases, index);
    return U_SUCCESS;
}

// A database whose tokens get their items
struct PcdDatabase {
    PcdDatabase(const UByteArray & databaseData) : reader(databaseData), data(databaseData) { }

    const ByteReader reader;
    const UByteArray & data;
    PcdHeader header;
    std::vector<UINT32> localTokens;
    std::vector<UINT32> sizeOffsets; // Of the sizes of each local token, for those that have some
    std::vector<PCD_PUBLIC_TOKEN> publicTokens;
    PcdDifferences differences;
    std::map<UINT32, UINT32> skusWithOtherOffset; // By the place of the offset, counted once for all its tokens
    UINT32 firstToken;                            // The number its tokens count from, or 0 if it isn't known
};

static UINT32 tokenSize(const UINT32 entry)
{
    return (entry >> PCD_TOKEN_SIZE_SHIFT) & PCD_TOKEN_SIZE_MASK;
}

static bool readDatabase(PcdDatabase & database)
{
    const PCD_DATABASE_TABLES & tables = database.header.tables;
    if (!readHeader(database.reader, 0, database.header)
        || !database.reader.readArray(tables.LocalTokenOffset, tables.LocalTokenCount, database.localTokens)
        || !database.reader.readArray(tables.PublicTokenOffset, tables.PublicTokenCount, database.publicTokens))
        return false;
    UINT32 sizeOffset = tables.SizeOffset;
    for (size_t i = 0; i < database.localTokens.size(); i++) {
        database.sizeOffsets.push_back(sizeOffset);
        if (tokenSize(database.localTokens[i]) == 0)
            sizeOffset += sizeof(PCD_DATA_SIZE);
    }
    database.differences = readDifferences(database.reader, database.header);
    return true;
}

static const char* dataTypeName(const UINT32 entry)
{
    switch (tokenSize(entry)) {
        case 0:              return "bytes";
        case sizeof(UINT8):  return (entry & PCD_TOKEN_BOOLEAN) != 0 ? "BOOLEAN" : "UINT8";
        case sizeof(UINT16): return "UINT16";
        case sizeof(UINT32): return "UINT32";
        case sizeof(UINT64): return "UINT64";
    }
    return NULL;
}

// The text that the data is, in ASCII or UTF-16 with a zero at its end, or an empty string for other data
static UString textOfData(const UByteArray & data)
{
    const bool isWide = data.size() > (int)sizeof(CHAR16) && data.at(1) == 0;
    const int charSize = isWide ? sizeof(CHAR16) : sizeof(CHAR8);
    const int end = (int)data.size() - charSize;
    if (end < charSize || end % charSize != 0 || data.mid(end) != UByteArray(charSize, '\0'))
        return UString();

    std::string text;
    for (int i = 0; i < end; i += charSize) {
        const char character = data.at(i);
        const bool isPrintable = character >= ' ' && character <= '~';
        if (!isPrintable || (isWide && data.at(i + 1) != 0))
            return UString();
        text += character;
    }
    if (text.size() > PCD_MAX_SHOWN_TEXT)
        text = text.substr(0, PCD_MAX_SHOWN_TEXT) + "...";
    return UString(text.c_str());
}

static void addData(ItemInfo & info, const UByteArray & data, const char* textLabel, const char* dataLabel)
{
    const UString text = textOfData(data);
    if (!text.isEmpty()) {
        info.text(textLabel, text);
        return;
    }
    if (data.isEmpty())
        return;
    UString bytes = hexBytes(byteString(data.left(PCD_MAX_SHOWN_BYTES)));
    if (data.size() > PCD_MAX_SHOWN_BYTES)
        bytes += UString("...");
    info.text(dataLabel, bytes);
}

// The tokens hold what the default SKU uses, so nothing of them is in the differences behind it
static bool isInDatabase(const PcdDatabase & database, const UINT64 offset, const UINT64 size)
{
    return offset + size <= database.header.start.Length;
}

static bool readNumber(const PcdDatabase & database, const UINT64 offset, const UINT32 size, UINT64 & number)
{
    std::vector<UINT8> bytes;
    if (!isInDatabase(database, offset, size) || !database.reader.readArray(offset, size, bytes))
        return false;
    number = 0;
    for (size_t i = bytes.size(); i > 0; i--)
        number = (number << 8) | bytes[i - 1];
    return true;
}

static bool addValue(const PcdDatabase & database, const UINT32 entry, ItemInfo & info)
{
    const UINT32 offset = entry & PCD_TOKEN_OFFSET_MASK;
    const UINT32 size = tokenSize(entry);
    const UINT64 storedEnd = database.header.start.Length;
    if (offset >= storedEnd && (UINT64)offset + size <= storedEnd + database.header.tables.NotStoredSize) {
        info.text("Value", UString("0h (not stored)"));
        return true;
    }
    UINT64 value = 0;
    if (!readNumber(database, offset, size, value))
        return false;
    info.hex("Value", value);
    return true;
}

static bool addSizes(const PcdDatabase & database, const UINT32 sizeOffset, ItemInfo & info, PCD_DATA_SIZE & size)
{
    if (!isInDatabase(database, sizeOffset, sizeof(size)) || !database.reader.read(sizeOffset, size))
        return false;
    info.size("Max size", size.MaxSize);
    info.size("Data size", size.Size);
    return true;
}

// The data whose offset in the string table stands at the given one
static bool addStoredData(const PcdDatabase & database, const UINT64 offset, const UINT32 sizeOffset,
                          const char* textLabel, const char* dataLabel, ItemInfo & info)
{
    UINT64 stringOffset = 0;
    PCD_DATA_SIZE size;
    if (!readNumber(database, offset, sizeof(UINT32), stringOffset) || !addSizes(database, sizeOffset, info, size))
        return false;
    const UINT64 start = database.header.tables.StringOffset + stringOffset;
    if (!isInDatabase(database, start, size.Size))
        return false;
    addData(info, database.data.mid((int)start, size.Size), textLabel, dataLabel);
    return true;
}

// The number of SKUs that change one of the bytes of the offset that stands at this place. Many tokens of a
// damaged database can share a place, so its SKUs are counted once
static UINT32 skusWithOtherOffset(PcdDatabase & database, const UINT32 place)
{
    const std::map<UINT32, UINT32>::const_iterator known = database.skusWithOtherOffset.find(place);
    if (known != database.skusWithOtherOffset.end())
        return known->second;
    const std::vector<std::pair<UINT32, UINT32>> & places = database.differences.places;
    std::set<UINT32> skus;
    std::vector<std::pair<UINT32, UINT32>>::const_iterator change =
        std::lower_bound(places.begin(), places.end(), std::make_pair(place, (UINT32)0));
    for (; change != places.end() && change->first < place + sizeof(UINT32); ++change)
        skus.insert(change->second);
    database.skusWithOtherOffset[place] = (UINT32)skus.size();
    return (UINT32)skus.size();
}

static bool addVpdOffset(PcdDatabase & database, const UINT32 entry, const UINT32 sizeOffset, ItemInfo & info)
{
    const UINT32 place = entry & PCD_TOKEN_OFFSET_MASK;
    UINT64 vpdOffset = 0;
    PCD_DATA_SIZE size;
    if (!readNumber(database, place, sizeof(UINT32), vpdOffset))
        return false;
    if (tokenSize(entry) == 0 && !addSizes(database, sizeOffset, info, size))
        return false;
    info.hex("VPD offset", vpdOffset);
    const UINT32 otherSkus = skusWithOtherOffset(database, place);
    if (otherSkus != 0)
        info.number("SKUs with another offset", otherSkus);
    return true;
}

static bool readGuid(const PcdDatabase & database, const UINT16 index, EFI_GUID & guid)
{
    const UINT64 offset = database.header.tables.GuidOffset + (UINT64)index * sizeof(guid);
    return index < database.header.tables.GuidCount && database.reader.read(offset, guid);
}

static bool addVariable(const PcdDatabase & database, const UINT32 entry, const UINT32 sizeOffset, ItemInfo & info)
{
    const UINT32 offset = entry & PCD_TOKEN_OFFSET_MASK;
    PCD_VARIABLE variable;
    EFI_GUID guid;
    if (!database.reader.read(offset, variable) || !readGuid(database, variable.GuidIndex, guid))
        return false;
    const UINT64 nameOffset = (UINT64)database.header.tables.StringOffset + variable.NameOffset;
    if (!isInDatabase(database, nameOffset, sizeof(CHAR16)))
        return false;

    const UByteArray name = database.data.mid((int)nameOffset, PCD_MAX_SHOWN_TEXT * sizeof(CHAR16));
    info.text("Variable", uFromUcs2(name.constData(), (size_t)name.size()));
    info.text("Variable GUID", guidToUString(guid, false));
    info.hex("Variable offset", variable.Offset);
    PCD_VARIABLE_ATTRIBUTES attributes;
    if (database.header.start.Version > PCD_DATABASE_VERSION_4) {
        if (!database.reader.read((UINT64)offset + sizeof(variable), attributes))
            return false;
        info.add(vssAttributesInfo(attributes.Attributes));
    }

    if (tokenSize(entry) == 0)
        return addStoredData(database, variable.DefaultOffset, sizeOffset, "Default text", "Default data", info);
    UINT64 value = 0;
    if (!readNumber(database, variable.DefaultOffset, tokenSize(entry), value))
        return false;
    info.hex("Default value", value);
    return true;
}

static UINT8 subtypeOfToken(const UINT32 entry)
{
    const bool isData = tokenSize(entry) == 0;
    if (dataTypeName(entry) == NULL)
        return Subtypes::UnknownPcdToken;
    const UINT32 kind = entry >> PCD_TOKEN_KIND_SHIFT;
    if (kind == PCD_KIND_VPD)
        return Subtypes::VpdPcdToken;
    if (kind == PCD_KIND_VALUE && !isData)
        return Subtypes::ValuePcdToken;
    if (kind == PCD_KIND_DATA && isData)
        return Subtypes::DataPcdToken;
    const UINT32 variableKind = isData ? PCD_KIND_VARIABLE_DATA : PCD_KIND_VARIABLE;
    if (kind == variableKind)
        return Subtypes::VariablePcdToken;
    return Subtypes::UnknownPcdToken;
}

// What a token leads to, or false if that isn't in the database
static bool addTarget(PcdDatabase & database, const UINT32 local, const UINT8 subtype, ItemInfo & info)
{
    const UINT32 entry = database.localTokens[local];
    const UINT32 offset = entry & PCD_TOKEN_OFFSET_MASK;
    const UINT32 sizeOffset = database.sizeOffsets[local];
    switch (subtype) {
        case Subtypes::ValuePcdToken:    return addValue(database, entry, info);
        case Subtypes::DataPcdToken:     return addStoredData(database, offset, sizeOffset, "Text", "Data", info);
        case Subtypes::VpdPcdToken:      return addVpdOffset(database, entry, sizeOffset, info);
        case Subtypes::VariablePcdToken: return addVariable(database, entry, sizeOffset, info);
    }
    return true;
}

// The tokens of a database that something is wrong with, for one message about all of them
struct PcdTokenList {
    UINT32 count;
    UINT32 first;

    PcdTokenList() : count(0), first(0) { }
    void add(const UINT32 number)
    {
        if (count == 0)
            first = number;
        count++;
    }
};

// Adds the item of a public token. Where its number in the database isn't known, neither is its value
static void addToken(ParserContext & context, PcdDatabase & database, const UINT32 position,
                     const UModelIndex & index, PcdTokenList & outside, PcdTokenList & unknown)
{
    const PCD_PUBLIC_TOKEN token = database.publicTokens[position];
    const UINT32 local = (UINT32)token.LocalToken - database.firstToken;
    const bool isLocalKnown = database.firstToken != 0;
    const bool isLocalValid = token.LocalToken >= database.firstToken && local < database.localTokens.size();

    ItemInfo info;
    EFI_GUID guid;
    UString name("PCD token");
    bool isInside = readGuid(database, token.GuidIndex, guid);
    if (isInside) {
        name = guidToUString(guid);
        info.text("Token space", guidToUString(guid, false));
    }
    info.hex("Token number", token.Number);
    info.number("Local token", token.LocalToken);

    UINT8 subtype = Subtypes::UnknownPcdToken;
    if (isLocalKnown && isLocalValid) {
        const UINT32 entry = database.localTokens[local];
        subtype = subtypeOfToken(entry);
        ItemInfo target;
        const bool isTargetInside = addTarget(database, local, subtype, target);
        if (subtype == Subtypes::UnknownPcdToken) {
            info.hex("Token entry", entry, 8);
            unknown.add(token.Number);
        }
        else {
            info.text("Data type", UString(dataTypeName(entry)));
        }
        if (isTargetInside)
            info.add(target);
        isInside = isInside && isTargetInside;
    }
    if (!isInside || (isLocalKnown && !isLocalValid))
        outside.add(token.Number);

    const UINT32 offset = position * (UINT32)sizeof(token);
    context.model->addItem(context.model->headerSize(index) + offset, Types::PcdToken, subtype, name,
                           usprintf("%Xh", token.Number), info.lines(),
                           context.model->body(index).mid((int)offset, sizeof(token)), UByteArray(), UByteArray(),
                           fixedStateInRawArea(context.model, context.model->parent(index)), index);
}

static bool isPeiDatabase(const TreeModel* model, const UModelIndex & index)
{
    const UModelIndex file = model->findParentOfType(index, Types::File);
    if (!file.isValid())
        return false;
    if (model->header(file).left((int)sizeof(EFI_GUID)) == PCD_PEI_MODULE_GUID)
        return true;
    const UINT8 fileType = model->subtype(file);
    return fileType == EFI_FV_FILETYPE_PEIM || fileType == EFI_FV_FILETYPE_COMBINED_PEIM_DRIVER;
}

// The number that the tokens of a DXE database count from, or 0 and the reason why it isn't known. They follow
// those of the PEI database, whose count has to leave all public tokens inside of this one. A database whose
// numbers fit for one count only needs no PEI database to tell it
static UINT32 findFirstToken(const PcdDatabase & database, const std::set<UINT32> & peiCounts, const char*& reason)
{
    const UINT32 count = (UINT32)database.localTokens.size();
    UINT32 lowest = UINT16_MAX;
    UINT32 highest = 0;
    for (size_t i = 0; i < database.publicTokens.size(); i++) {
        lowest = std::min(lowest, (UINT32)database.publicTokens[i].LocalToken);
        highest = std::max(highest, (UINT32)database.publicTokens[i].LocalToken);
    }
    const UINT32 least = highest > count ? highest - count : 0;
    reason = "no PEI database fits";
    if (lowest == least + 1)
        return lowest;
    std::set<UINT32>::const_iterator fitting = peiCounts.lower_bound(least);
    if (fitting == peiCounts.end() || *fitting >= lowest)
        return 0;
    const UINT32 firstToken = *fitting + 1;
    ++fitting;
    if (fitting != peiCounts.end() && *fitting < lowest) {
        reason = "several PEI databases fit";
        return 0;
    }
    return firstToken;
}

void addPcdTokens(ParserContext & context)
{
    const TreeModel* model = context.model;
    const std::vector<UModelIndex> & items = context.itemsToVerify[ItemLists::PcdDatabases];
    std::set<UINT32> peiCounts;
    for (size_t i = 0; i < items.size(); i++) {
        const UByteArray header = model->header(items[i]);
        PcdHeader fields;
        if (isPeiDatabase(model, items[i]) && readHeader(ByteReader(header), 0, fields))
            peiCounts.insert(fields.tables.LocalTokenCount);
    }

    for (size_t i = 0; i < items.size(); i++) {
        const UModelIndex index = items[i];
        const UByteArray data = model->header(index) + model->body(index) + model->tail(index);
        PcdDatabase database(data);
        if (!readDatabase(database) || database.publicTokens.empty())
            continue;
        const char* reason = NULL;
        database.firstToken = 1;
        if (!isPeiDatabase(model, index))
            database.firstToken = findFirstToken(database, peiCounts, reason);
        ItemInfo info;
        if (database.firstToken != 0)
            info.number("First token", database.firstToken);
        else
            info.phrases("First token", UString("not known, ") + UString(reason));
        context.model->addInfoLine(index, info.lines());

        PcdTokenList outside;
        PcdTokenList unknown;
        for (UINT32 token = 0; token < database.publicTokens.size(); token++)
            addToken(context, database, token, index, outside, unknown);
        if (outside.count != 0)
            context.msgError(PcdMessages::TokensOutside,
                             usprintf("Tokens that lead out of the PCD database: %u, the first is %Xh",
                                      outside.count, outside.first),
                             index);
        if (unknown.count != 0)
            context.msgWarning(PcdMessages::TokensUnknown,
                               usprintf("Tokens of an unknown kind in the PCD database: %u, the first is %Xh",
                                        unknown.count, unknown.first),
                               index);
    }
}
