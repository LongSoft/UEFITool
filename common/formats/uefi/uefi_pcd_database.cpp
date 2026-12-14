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
#include <cstring>
#include <map>
#include <set>
#include <utility>
#include <vector>

#include "../../bytereader.h"
#include "../../ffs.h"
#include "../../iteminfo.h"
#include "../../parsercontext.h"
#include "../../types.h"
#include "../../utility.h"
#include "../formats.h"
#include "uefi_vss.h"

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
    info.text("Variable name", uFromUcs2(name.constData(), (size_t)name.size()));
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

// The data type of a token as its entry has it: the size in bits 7:4, and whether it is a BOOLEAN in bit 0
#define PCD_TYPE_SHIFT 20
#define PCD_TYPE_MASK  0xFF
#define PCD_BYTES      0x00
#define PCD_UINT8      0x10
#define PCD_BOOLEAN    0x11
#define PCD_UINT16     0x20
#define PCD_UINT32     0x40
#define PCD_UINT64     0x80

// The public tokens of EDK2's own packages that can be in a database. A few numbers were given to different tokens
// over time. Those with the same type aren't here, and the type tells the others apart
struct PcdName {
    UINT32 number;
    UINT8 type;
    const char* name;
};

// clang-format off
static const PcdName intelFrameworkModulePkgNames[] = {
    { 0x00000004, PCD_BOOLEAN, "PcdLegacyBiosCacheLegacyRegion" },
    { 0x0001002F, PCD_BOOLEAN, "PcdBootState" },
    { 0x30000000, PCD_UINT16, "PcdFdcBaseAddress" },
    { 0x30000001, PCD_BOOLEAN, "PcdBiosVideoSetTextVgaModeEnable" },
    { 0x30000002, PCD_BOOLEAN, "PcdBiosVideoCheckVbeEnable" },
    { 0x30000003, PCD_BOOLEAN, "PcdBiosVideoCheckVgaEnable" },
    { 0x30000005, PCD_UINT32, "PcdEbdaReservedMemorySize" },
    { 0x30000006, PCD_UINT32, "PcdS3AcpiReservedMemorySize" },
    { 0x30000007, PCD_UINT32, "PcdS3BootScriptStackSize" },
    { 0x30000008, PCD_UINT32, "PcdEndOpromShadowAddress" },
    { 0x30000009, PCD_UINT32, "PcdLowPmmMemorySize" },
    { 0x3000000A, PCD_UINT32, "PcdHighPmmMemorySize" },
    { 0x3000000B, PCD_BOOLEAN, "PcdFastPS2Detection" },
    { 0x3000000C, PCD_UINT32, "PcdOpromReservedMemoryBase" },
    { 0x3000000D, PCD_UINT32, "PcdOpromReservedMemorySize" },
    { 0x40000001, PCD_UINT16, "PcdPlatformBootTimeOut" },
    { 0x40000002, PCD_UINT16, "PcdHardwareErrorRecordLevel" },
    { 0x50000001, PCD_UINT32, "PcdSetupVideoHorizontalResolution" },
    { 0x50000002, PCD_UINT32, "PcdSetupVideoVerticalResolution" },
    { 0x50000003, PCD_UINT32, "PcdSetupConOutColumn" },
    { 0x50000004, PCD_UINT32, "PcdSetupConOutRow" },
};

static const PcdName mdeModulePkgNames[] = {
    { 0x0000002E, PCD_BOOLEAN, "PcdCapsuleInRamSupport" },
    { 0x0000002F, PCD_BYTES, "PcdCodRelocationDevPath" },
    { 0x0000006B, PCD_UINT32, "PcdMaxFmpEsrtCacheNum" },
    { 0x0000006C, PCD_UINT32, "PcdMaxNonFmpEsrtCacheNum" },
    { 0x0000006D, PCD_UINT16, "PcdSystemRebootAfterCapsuleProcessFlag" },
    { 0x0000006E, PCD_BOOLEAN, "PcdPropertiesTableEnable" },
    { 0x0001001E, PCD_UINT32, "PcdMaxSizePopulateCapsule" },
    { 0x0001001F, PCD_UINT32, "PcdMaxSizeNonPopulateCapsule" },
    { 0x00010022, PCD_BOOLEAN, "PcdStatusCodeUseSerial" },
    { 0x00010023, PCD_BOOLEAN, "PcdStatusCodeUseMemory" },
    { 0x00010050, PCD_BYTES, "PcdFirmwareVendor" },
    { 0x00010051, PCD_UINT32, "PcdFirmwareRevision" },
    { 0x00010052, PCD_BYTES, "PcdFirmwareVersionString" },
    { 0x00010053, PCD_BYTES, "PcdFirmwareReleaseDateString" },
    { 0x00010054, PCD_UINT16, "PcdStatusCodeMemorySize" },
    { 0x00010055, PCD_UINT16, "PcdSmbiosVersion" },
    { 0x00010056, PCD_BOOLEAN, "PcdResetOnMemoryTypeInformationChange" },
    { 0x00010057, PCD_UINT8, "PcdBrowserSubtitleTextColor" },
    { 0x00010058, PCD_UINT8, "PcdBrowserFieldTextColor" },
    { 0x00010059, PCD_UINT8, "PcdBrowserFieldTextHighlightColor" },
    { 0x0001005A, PCD_UINT8, "PcdBrowserFieldBackgroundHighlightColor" },
    { 0x0001005B, PCD_UINT16, "PcdSataSpinUpDelayInSecForRecoveryPath" },
    { 0x0001005C, PCD_UINT16, "PcdS3BootScriptRuntimeTableReservePageNumber" },
    { 0x0001005D, PCD_UINT32, "PcdCapsulePeiLongModeStackSize" },
    { 0x0001005E, PCD_BOOLEAN, "PcdUse1GPageTable" },
    { 0x0001005F, PCD_UINT32, "PcdExtFpdtBootRecordPadSize" },
    { 0x00010065, PCD_BOOLEAN, "PcdAtaSmartEnable" },
    { 0x00010066, PCD_UINT32, "PcdSerialClockRate" },
    { 0x00010069, PCD_UINT32, "PcdSmbiosEntryPointProvideMethod" },
    { 0x0001006A, PCD_UINT8, "PcdSmbiosDocRev" },
    { 0x0001006E, PCD_BYTES, "PcdFrontPageFormSetGuid" },
    { 0x0001006F, PCD_BOOLEAN, "PcdSetNxForStack" },
    { 0x00010077, PCD_UINT32, "PcdTcgPfpMeasurementRevision" },
    { 0x00010078, PCD_BOOLEAN, "PcdPlatformRecoverySupport" },
    { 0x0001105F, PCD_BOOLEAN, "PcdUse5LevelPageTable" },
    { 0x00020002, PCD_UINT64, "PcdSerialRegisterBase" },
    { 0x00030000, PCD_UINT64, "PcdS3BootScriptTablePrivateDataPtr" },
    { 0x00030001, PCD_UINT64, "PcdS3BootScriptTablePrivateSmmDataPtr" },
    { 0x00030002, PCD_UINT64, "PcdIdentifyMappingPageTablePtr" },
    { 0x00030003, PCD_BOOLEAN, "PcdTestKeyUsed" },
    { 0x00030004, PCD_UINT16, "PcdSetNvStoreDefaultId" },
    { 0x00030005, PCD_BYTES, "PcdNvStoreDefaultValueBuffer" },
    { 0x00030006, PCD_UINT64, "PcdVpdBaseAddress64" },
    { 0x00030007, PCD_UINT64, "PcdGhcbBase" },
    { 0x00030008, PCD_UINT64, "PcdGhcbSize" },
    { 0x00030009, PCD_UINT64, "PcdFfaTxBuffer" },
    { 0x0003000A, PCD_UINT64, "PcdFfaRxBuffer" },
    { 0x0003000C, PCD_BOOLEAN, "PcdFfaExitBootEventRegistered" },
    { 0x01100000, PCD_BOOLEAN, "PcdAcpiS3Enable" },
    { 0x01100001, PCD_BOOLEAN, "PcdEmuVariableNvModeEnable" },
    { 0x02000000, PCD_UINT32, "PcdS3BootScriptStackSize" },
    { 0x10000024, PCD_BOOLEAN, "PcdPcieResizableBarSupport" },
    { 0x10000025, PCD_UINT64, "PcdTdxSharedBitMask" },
    { 0x10000026, PCD_BOOLEAN, "PcdEnableUsbNetworkRateLimiting" },
    { 0x10000027, PCD_UINT32, "PcdUsbNetworkRateLimitingCredit" },
    { 0x10000028, PCD_UINT32, "PcdUsbNetworkRateLimitingFactor" },
    { 0x10000029, PCD_BOOLEAN, "PcdFfaLibConduitSmc" },
    { 0x1000002A, PCD_UINT32, "PcdPciCrsRetryIntervalUs" },
    { 0x1000002B, PCD_UINT32, "PcdPciCrsTimeoutSeconds" },
    { 0x1000002C, PCD_BYTES, "PcdLogoFileGuid" },
    { 0x10000030, PCD_UINT8, "PcdPcieResizableBarMaxSize" },
    { 0x10000044, PCD_BOOLEAN, "PcdSrIovSupport" },
    { 0x10000045, PCD_BOOLEAN, "PcdAriSupport" },
    { 0x10000046, PCD_BOOLEAN, "PcdMrIovSupport" },
    { 0x10000047, PCD_UINT32, "PcdSrIovSystemPageSize" },
    { 0x10000048, PCD_BOOLEAN, "PcdPciDisableBusEnumeration" },
    { 0x10000060, PCD_BOOLEAN, "PcdConInConnectOnDemand" },
    { 0x10000061, PCD_UINT32, "PcdUfsPciHostControllerMmioBase" },
    { 0x30000001, PCD_UINT32, "PcdFlashNvStorageVariableBase" },
    { 0x30000002, PCD_UINT32, "PcdFlashNvStorageVariableSize" },
    { 0x30000010, PCD_UINT32, "PcdFlashNvStorageFtwWorkingBase" },
    { 0x30000011, PCD_UINT32, "PcdFlashNvStorageFtwWorkingSize" },
    { 0x30000013, PCD_UINT32, "PcdFlashNvStorageFtwSpareBase" },
    { 0x30000014, PCD_UINT32, "PcdFlashNvStorageFtwSpareSize" },
    { 0x30001034, PCD_BYTES, "PcdAcpiDefaultOemId" },
    { 0x30001035, PCD_UINT64, "PcdAcpiDefaultOemTableId" },
    { 0x30001036, PCD_UINT32, "PcdAcpiDefaultOemRevision" },
    { 0x30001037, PCD_UINT32, "PcdAcpiDefaultCreatorId" },
    { 0x30001038, PCD_UINT32, "PcdAcpiDefaultCreatorRevision" },
    { 0x30001039, PCD_UINT32, "PcdDiskIoDataBufferBlockNum" },
    { 0x30001043, PCD_UINT32, "PcdSdMmcPciHostControllerMmioBase" },
    { 0x30001044, PCD_BOOLEAN, "PcdFastPS2Detection" },
    { 0x30001045, PCD_BYTES, "PcdRecoveryFileName" },
    { 0x30001046, PCD_BYTES, "PcdSystemFmpCapsuleImageTypeIdGuid" },
    { 0x30001047, PCD_UINT64, "PcdPteMemoryEncryptionAddressOrMask" },
    { 0x30001048, PCD_BYTES, "PcdCoDRelocationFileName" },
    { 0x40000004, PCD_BYTES, "PcdHelloWorldPrintString" },
    { 0x40000005, PCD_UINT32, "PcdHelloWorldPrintTimes" },
    { 0x40000006, PCD_UINT32, "PcdConOutRow" },
    { 0x40000007, PCD_UINT32, "PcdConOutColumn" },
    { 0x40000008, PCD_UINT64, "PcdEmuVariableNvStoreReserved" },
    { 0x40000009, PCD_UINT32, "PcdVideoHorizontalResolution" },
    { 0x4000000A, PCD_UINT32, "PcdVideoVerticalResolution" },
    { 0x4000000B, PCD_UINT32, "PcdSetupVideoHorizontalResolution" },
    { 0x4000000C, PCD_UINT32, "PcdSetupVideoVerticalResolution" },
    { 0x4000000D, PCD_UINT32, "PcdSetupConOutColumn" },
    { 0x4000000E, PCD_UINT32, "PcdSetupConOutRow" },
    { 0x4000000F, PCD_UINT32, "PcdBootDiscoveryPolicy" },
    { 0x80000001, PCD_UINT64, "PcdFlashNvStorageVariableBase64" },
    { 0x80000010, PCD_UINT64, "PcdFlashNvStorageFtwWorkingBase64" },
    { 0x80000013, PCD_UINT64, "PcdFlashNvStorageFtwSpareBase64" },
};

static const PcdName mdePkgNames[] = {
    { 0x0000000A, PCD_UINT64, "PcdPciExpressBaseAddress" },
    { 0x0000000C, PCD_UINT32, "PcdFSBClock" },
    { 0x0000001C, PCD_BYTES, "PcdUefiVariableDefaultLangCodes" },
    { 0x0000001D, PCD_BYTES, "PcdUefiVariableDefaultLang" },
    { 0x0000001E, PCD_BYTES, "PcdUefiVariableDefaultPlatformLangCodes" },
    { 0x0000001F, PCD_BYTES, "PcdUefiVariableDefaultPlatformLang" },
    { 0x00000020, PCD_UINT64, "PcdUartDefaultBaudRate" },
    { 0x00000021, PCD_UINT8, "PcdUartDefaultDataBits" },
    { 0x00000022, PCD_UINT8, "PcdUartDefaultParity" },
    { 0x00000023, PCD_UINT8, "PcdUartDefaultStopBits" },
    { 0x00000024, PCD_UINT8, "PcdDefaultTerminalType" },
    { 0x0000002B, PCD_UINT16, "PcdHardwareErrorRecordLevel" },
    { 0x0000002C, PCD_UINT16, "PcdPlatformBootTimeOut" },
    { 0x0000002E, PCD_UINT64, "PcdConfidentialComputingGuestAttr" },
    { 0x00000030, PCD_UINT16, "PcdUartDefaultReceiveFifoDepth" },
    { 0x00000040, PCD_UINT64, "PcdPciIoTranslation" },
    { 0x00000041, PCD_UINT64, "PcdPciMmio32Translation" },
    { 0x00000042, PCD_UINT64, "PcdPciMmio64Translation" },
};

static const PcdName networkPkgNames[] = {
    { 0x0000000F, PCD_UINT32, "PcdHttpIoTimeout" },
    { 0x00000010, PCD_UINT32, "PcdHttpDnsRetryInterval" },
    { 0x00000011, PCD_UINT32, "PcdHttpDnsRetryCount" },
    { 0x00000014, PCD_UINT32, "PcdHttpTransferBufferSize" },
    { 0x10000001, PCD_UINT8, "PcdDhcp6UidType" },
    { 0x10000007, PCD_UINT8, "PcdIScsiAIPNetworkBootPolicy" },
    { 0x10000009, PCD_UINT8, "PcdIPv4PXESupport" },
    { 0x1000000A, PCD_UINT8, "PcdIPv6PXESupport" },
    { 0x10000012, PCD_BOOLEAN, "PcdIPv4HttpSupport" },
    { 0x10000013, PCD_BOOLEAN, "PcdIPv6HttpSupport" },
    { 0x10000014, PCD_BYTES, "PcdPxeDhcp4DiscoverTimeout" },
    { 0x10000015, PCD_UINT32, "PcdPxeDhcp4DiscoverTryCount" },
    { 0x10000016, PCD_UINT32, "PcdPxeDhcp6SolicitInitialRetransmissionTime" },
    { 0x10000017, PCD_UINT32, "PcdPxeDhcp6SolicitMaximumRetransmissionCount" },
    { 0x10000018, PCD_UINT32, "PcdPxeDhcp6SolicitMaximumRetransmissionTime" },
    { 0x10000019, PCD_UINT32, "PcdPxeDhcp6SolicitMaximumRetransmissionDuration" },
    { 0x1000001A, PCD_UINT32, "PcdHttpConnectionTimeout" },
    { 0x1000001B, PCD_BYTES, "PcdHttpBootDhcp4DiscoverTimeout" },
    { 0x1000001C, PCD_UINT32, "PcdHttpBootDhcp4DiscoverTryCount" },
    { 0x1000001D, PCD_UINT32, "PcdHttpBootDhcp6SolicitInitialRetransmissionTime" },
    { 0x1000001E, PCD_UINT32, "PcdHttpBootDhcp6SolicitMaximumRetransmissionCount" },
    { 0x1000001F, PCD_UINT32, "PcdHttpBootDhcp6SolicitMaximumRetransmissionTime" },
    { 0x10000020, PCD_UINT32, "PcdHttpBootDhcp6SolicitMaximumRetransmissionDuration" },
};

static const PcdName securityPkgNames[] = {
    { 0x00000001, PCD_UINT32, "PcdOptionRomImageVerificationPolicy" },
    { 0x00000008, PCD_BYTES, "PcdTcgPhysicalPresenceInterfaceVer" },
    { 0x00010001, PCD_BOOLEAN, "PcdTpmPhysicalPresence" },
    { 0x00010003, PCD_BOOLEAN, "PcdPhysicalPresenceLifetimeLock" },
    { 0x00010004, PCD_BOOLEAN, "PcdPhysicalPresenceCmdEnable" },
    { 0x00010005, PCD_BOOLEAN, "PcdPhysicalPresenceHwEnable" },
    { 0x00010009, PCD_BOOLEAN, "PcdFirmwareDebuggerInitialized" },
    { 0x0001000A, PCD_UINT8, "PcdTpm2InitializationPolicy" },
    { 0x0001000B, PCD_UINT8, "PcdTpmInitializationPolicy" },
    { 0x0001000C, PCD_UINT8, "PcdTpm2SelfTestPolicy" },
    { 0x0001000D, PCD_UINT8, "PcdTpm2ScrtmPolicy" },
    { 0x0001000E, PCD_UINT8, "PcdTpmScrtmPolicy" },
    { 0x0001000F, PCD_BYTES, "PcdTpmInstanceGuid" },
    { 0x00010010, PCD_UINT32, "PcdTpm2HashMask" },
    { 0x00010011, PCD_BOOLEAN, "PcdTpmAutoDetection" },
    { 0x00010012, PCD_UINT64, "PcdTpmBaseAddress" },
    { 0x00010013, PCD_BYTES, "PcdRsa2048Sha256PublicKeyBuffer" },
    { 0x00010014, PCD_BYTES, "PcdPkcs7CertBuffer" },
    { 0x00010015, PCD_UINT32, "PcdTcg2NumberOfPCRBanks" },
    { 0x00010016, PCD_UINT32, "PcdTcg2HashAlgorithmBitmap" },
    { 0x00010017, PCD_UINT32, "PcdTcgLogAreaMinLen" },
    { 0x00010018, PCD_UINT32, "PcdTcg2FinalLogAreaLen" },
    { 0x00010019, PCD_BOOLEAN, "PcdUserPhysicalPresence" },
    { 0x0001001A, PCD_UINT8, "PcdTpm2AcpiTableRev" },
    { 0x0001001B, PCD_UINT32, "PcdTcg2PhysicalPresenceFlags" },
    { 0x0001001C, PCD_UINT32, "PcdTpm2CurrentIrqNum" },
    { 0x0001001D, PCD_BYTES, "PcdTpm2PossibleIrqNumBuf" },
    { 0x0001001E, PCD_UINT8, "PcdActiveTpmInterfaceType" },
    { 0x0001001F, PCD_UINT8, "PcdCRBIdleByPass" },
    { 0x00010020, PCD_BOOLEAN, "PcdSkipOpalPasswordPrompt" },
    { 0x00010021, PCD_BOOLEAN, "PcdSkipHddPasswordPrompt" },
    { 0x00010022, PCD_UINT32, "PcdTpm2AcpiTableLaml" },
    { 0x00010023, PCD_UINT64, "PcdTpm2AcpiTableLasa" },
    { 0x00010024, PCD_BOOLEAN, "PcdRandomizePlatformHierarchy" },
    { 0x00010025, PCD_UINT32, "PcdCcEventlogAcpiTableLaml" },
    { 0x00010026, PCD_UINT64, "PcdCcEventlogAcpiTableLasa" },
    { 0x00010029, PCD_UINT64, "PcdTpmMaxAddress" },
    { 0x0001002A, PCD_UINT64, "PcdTpmInternalBaseAddress" },
    { 0x0001002B, PCD_UINT16, "PcdTpmServiceFfaPartitionId" },
    { 0x0001002C, PCD_UINT32, "PcdTpmCrbRegionSize" },
    { 0x00020030, PCD_UINT8, "PcdSvsmVTpmPresence" },
    { 0x00020031, PCD_UINT64, "PcdSvsmVTpmBufferPtr" },
};

static const PcdName shellPkgNames[] = {
    { 0x00000006, PCD_BOOLEAN, "PcdShellPageBreakDefault" },
    { 0x00000007, PCD_BOOLEAN, "PcdShellInsertModeDefault" },
    { 0x00000008, PCD_UINT8, "PcdShellScreenLogCount" },
    { 0x00000010, PCD_BYTES, "PcdShellSupplier" },
    { 0x00000011, PCD_BOOLEAN, "PcdUsbExtendedDecode" },
    { 0x00000012, PCD_BOOLEAN, "PcdShellDecodeIScsiMapNames" },
    { 0x00000013, PCD_UINT32, "PcdShellVendorExtendedDecode" },
    { 0x00000015, PCD_UINT32, "PcdShellDefaultDelay" },
};

static const PcdName mbeddedNames[] = {
    { 0x00000058, PCD_UINT64, "PcdDmaDeviceOffset" },
    { 0x00000059, PCD_BOOLEAN, "PcdDefaultDtPref" },
    { 0x0000005A, PCD_UINT64, "PcdDmaDeviceLimit" },
    { 0x0000005C, PCD_UINT32, "PcdAndroidKernelCommandLineOverflow" },
    { 0x00000060, PCD_BOOLEAN, "PcdMemoryAttributeEnabledDefault" },
};

static const PcdName fmpDevicePkgNames[] = {
    { 0x4000000E, PCD_BYTES, "PcdFmpDevicePkcs7CertBufferXdr" },
    { 0x4000000F, PCD_BYTES, "PcdFmpDeviceLockEventGuid" },
};

static const PcdName intelFsp2PkgNames[] = {
    { 0x46530000, PCD_UINT32, "PcdFspReservedMemoryLength" },
    { 0x46530100, PCD_UINT32, "PcdBootLoaderEntry" },
    { 0x46530101, PCD_UINT32, "PcdMultiPhaseNumberOfPhases" },
};

static const PcdName intelFsp2WrapperNames[] = {
    { 0x00001000, PCD_UINT32, "PcdFspmBaseAddress" },
    { 0x00001001, PCD_UINT32, "PcdFspsBaseAddress" },
    { 0x00001002, PCD_UINT32, "PcdFspiBaseAddress" },
    { 0x4000000A, PCD_UINT8, "PcdFspModeSelection" },
    { 0x50000000, PCD_UINT32, "PcdFspmUpdDataAddress" },
    { 0x50000001, PCD_UINT32, "PcdFspsUpdDataAddress" },
    { 0x50000002, PCD_UINT64, "PcdFspmUpdDataAddress64" },
    { 0x50000003, PCD_UINT64, "PcdFspsUpdDataAddress64" },
    { 0x50000004, PCD_UINT32, "PcdFspMeasurementConfig" },
    { 0x50000005, PCD_UINT64, "PcdFspiUpdDataAddress" },
};

static const PcdName pcAtChipsetPkgNames[] = {
    { 0x00000001, PCD_UINT16, "Pcd8259LegacyModeMask" },
    { 0x00000002, PCD_UINT16, "Pcd8259LegacyModeEdgeLevel" },
    { 0x00000003, PCD_BOOLEAN, "PcdIsaAcpiCom1Enable" },
    { 0x00000004, PCD_BOOLEAN, "PcdIsaAcpiCom2Enable" },
    { 0x00000005, PCD_BOOLEAN, "PcdIsaAcpiPs2KeyboardEnable" },
    { 0x00000006, PCD_BOOLEAN, "PcdIsaAcpiPs2MouseEnable" },
    { 0x00000007, PCD_BOOLEAN, "PcdIsaAcpiFloppyAEnable" },
    { 0x00000008, PCD_BOOLEAN, "PcdIsaAcpiFloppyBEnable" },
    { 0x00000009, PCD_UINT32, "PcdHpetBaseAddress" },
    { 0x0000000A, PCD_UINT8, "PcdHpetLocalApicVector" },
    { 0x0000000B, PCD_UINT64, "PcdHpetDefaultTimerPeriod" },
    { 0x0000000C, PCD_UINT32, "PcdIoApicBaseAddress" },
    { 0x0000000D, PCD_UINT16, "PcdMinimalValidYear" },
    { 0x0000000E, PCD_UINT16, "PcdMaximalValidYear" },
    { 0x0000000F, PCD_UINT16, "PcdRtcDefaultYear" },
    { 0x0000001E, PCD_UINT8, "PcdRtcIndexRegister" },
    { 0x0000001F, PCD_UINT8, "PcdRtcTargetRegister" },
    { 0x00000022, PCD_UINT64, "PcdRtcIndexRegister64" },
    { 0x00000023, PCD_UINT64, "PcdRtcTargetRegister64" },
};

static const PcdName uefiCpuPkgNames[] = {
    { 0x00000002, PCD_UINT32, "PcdCpuMaxLogicalProcessorNumber" },
    { 0x00000004, PCD_UINT32, "PcdCpuApInitTimeOutInMicroSeconds" },
    { 0x00000005, PCD_UINT64, "PcdCpuMicrocodePatchAddress" },
    { 0x00000006, PCD_UINT64, "PcdCpuMicrocodePatchRegionSize" },
    { 0x00000007, PCD_UINT8, "PcdCpuApTargetCstate" },
    { 0x00000008, PCD_UINT32, "PcdCpuBootLogicalProcessorNumber" },
    { 0x00000017, PCD_BYTES, "PcdCpuFeaturesUserConfiguration" },
    { 0x00000018, PCD_BYTES, "PcdCpuFeaturesCapability" },
    { 0x00000019, PCD_BYTES, "PcdCpuFeaturesSetting" },
    { 0x0000001A, PCD_UINT8, "PcdCpuClockModulationDutyCycle" },
    { 0x0000001B, PCD_BOOLEAN, "PcdIsPowerOnReset" },
    { 0x32132104, PCD_UINT64, "PcdCpuSmmApSyncTimeout" },
    { 0x3213210F, PCD_BOOLEAN, "PcdCpuSmmRestrictedMemoryAccess" },
    { 0x32132115, PCD_UINT64, "PcdCpuSmmApSyncTimeout2" },
    { 0x60000010, PCD_UINT64, "PcdCpuS3DataAddress" },
    { 0x60000011, PCD_UINT64, "PcdCpuHotPlugDataAddress" },
    { 0x60000012, PCD_UINT32, "PcdCpuProcTraceMemSize" },
    { 0x60000014, PCD_UINT8, "PcdCpuSmmSyncMode" },
    { 0x60000015, PCD_UINT8, "PcdCpuProcTraceOutputScheme" },
    { 0x60000016, PCD_BOOLEAN, "PcdSevEsIsEnabled" },
    { 0x60000018, PCD_UINT64, "PcdGhcbHypervisorFeatures" },
    { 0x60000019, PCD_BOOLEAN, "PcdCpuProcTraceBspOnly" },
    { 0x60000020, PCD_BOOLEAN, "PcdCpuProcTracePerformanceCollecting" },
    { 0x60000022, PCD_UINT64, "PcdLoongArchExceptionVectorBaseAddress" },
    { 0x60008006, PCD_UINT8, "PcdCpuApLoopMode" },
};

static const struct {
    UByteArray space; // The GUID
    const PcdName* names;
    size_t count;
} pcdNames[] = {
    // D3705011-BC19-4AF7-BE16-F68030378C15
    { UByteArray("\x11\x50\x70\xD3\x19\xBC\xF7\x4A\xBE\x16\xF6\x80\x30\x37\x8C\x15", 16),
      intelFrameworkModulePkgNames,
      sizeof(intelFrameworkModulePkgNames) / sizeof(intelFrameworkModulePkgNames[0]) },
    // A1AFF049-FDEB-442A-B320-13AB4CB72BBC
    { UByteArray("\x49\xF0\xAF\xA1\xEB\xFD\x2A\x44\xB3\x20\x13\xAB\x4C\xB7\x2B\xBC", 16),
      mdeModulePkgNames,
      sizeof(mdeModulePkgNames) / sizeof(mdeModulePkgNames[0]) },
    // 914AEBE7-4635-459B-AA1C-11E219B03A10
    { UByteArray("\xE7\xEB\x4A\x91\x35\x46\x9B\x45\xAA\x1C\x11\xE2\x19\xB0\x3A\x10", 16),
      mdePkgNames,
      sizeof(mdePkgNames) / sizeof(mdePkgNames[0]) },
    // 40E064B2-0AE0-48B1-A07D-F8CF1E1A2310
    { UByteArray("\xB2\x64\xE0\x40\xE0\x0A\xB1\x48\xA0\x7D\xF8\xCF\x1E\x1A\x23\x10", 16),
      networkPkgNames,
      sizeof(networkPkgNames) / sizeof(networkPkgNames[0]) },
    // 0D3FB176-9569-4D51-A3EF-7D61C64FEABA
    { UByteArray("\x76\xB1\x3F\x0D\x69\x95\x51\x4D\xA3\xEF\x7D\x61\xC6\x4F\xEA\xBA", 16),
      securityPkgNames,
      sizeof(securityPkgNames) / sizeof(securityPkgNames[0]) },
    // 171E9188-31D3-40F5-B10C-539B2DB940CD
    { UByteArray("\x88\x91\x1E\x17\xD3\x31\xF5\x40\xB1\x0C\x53\x9B\x2D\xB9\x40\xCD", 16),
      shellPkgNames,
      sizeof(shellPkgNames) / sizeof(shellPkgNames[0]) },
    // E0D8CA17-4276-4386-BB79-48CB813D3C4F
    { UByteArray("\x17\xCA\xD8\xE0\x76\x42\x86\x43\xBB\x79\x48\xCB\x81\x3D\x3C\x4F", 16),
      mbeddedNames,
      sizeof(mbeddedNames) / sizeof(mbeddedNames[0]) },
    // 40B2D964-FE11-40DC-8283-2EFBDA295356
    { UByteArray("\x64\xD9\xB2\x40\x11\xFE\xDC\x40\x82\x83\x2E\xFB\xDA\x29\x53\x56", 16),
      fmpDevicePkgNames,
      sizeof(fmpDevicePkgNames) / sizeof(fmpDevicePkgNames[0]) },
    // ED6E0531-F715-4A3D-9B12-C1CA5EF698A2
    { UByteArray("\x31\x05\x6E\xED\x15\xF7\x3D\x4A\x9B\x12\xC1\xCA\x5E\xF6\x98\xA2", 16),
      intelFsp2PkgNames,
      sizeof(intelFsp2PkgNames) / sizeof(intelFsp2PkgNames[0]) },
    // A34CF082-0F50-4F0D-898A-3D39302BC51E
    { UByteArray("\x82\xF0\x4C\xA3\x50\x0F\x0D\x4F\x89\x8A\x3D\x39\x30\x2B\xC5\x1E", 16),
      intelFsp2WrapperNames,
      sizeof(intelFsp2WrapperNames) / sizeof(intelFsp2WrapperNames[0]) },
    // 326AE723-AE32-4589-98B8-CAC23CDCC1B1
    { UByteArray("\x23\xE7\x6A\x32\x32\xAE\x89\x45\x98\xB8\xCA\xC2\x3C\xDC\xC1\xB1", 16),
      pcAtChipsetPkgNames,
      sizeof(pcAtChipsetPkgNames) / sizeof(pcAtChipsetPkgNames[0]) },
    // AC05BF33-995A-4ED4-AAB8-EF7AE80F5CB0
    { UByteArray("\x33\xBF\x05\xAC\x5A\x99\xD4\x4E\xAA\xB8\xEF\x7A\xE8\x0F\x5C\xB0", 16),
      uefiCpuPkgNames,
      sizeof(uefiCpuPkgNames) / sizeof(uefiCpuPkgNames[0]) },
};
// clang-format on

// The name of a token, or NULL if it isn't known
static const char* nameOfToken(const EFI_GUID & space, const UINT32 number, const UINT32 entry)
{
    const UINT8 type = (UINT8)((entry >> PCD_TYPE_SHIFT) & PCD_TYPE_MASK);
    for (size_t i = 0; i < sizeof(pcdNames) / sizeof(pcdNames[0]); i++) {
        if (memcmp(pcdNames[i].space.constData(), &space, sizeof(space)) != 0)
            continue;
        for (size_t j = 0; j < pcdNames[i].count; j++) {
            const PcdName & known = pcdNames[i].names[j];
            if (known.number == number && known.type == type)
                return known.name;
        }
    }
    return NULL;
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
    const char* knownName = NULL;
    if (isInside && isLocalKnown && isLocalValid)
        knownName = nameOfToken(guid, token.Number, database.localTokens[local]);
    if (knownName) {
        name = UString(knownName);
        info.text("Token name", name);
    }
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
