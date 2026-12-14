/* vendordata.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of vendor data blocks, which FfsParser calls for what the raw area search finds.
 */

#include "vendordata.h"

#include <algorithm>
#include <set>
#include <string>

#include "bytereader.h"
#include "crypto/ecdsa.h"
#include "crypto/rsa.h"
#include "crypto/sha2.h"
#include "ffsparser.h"
#include "intel_fit.h"
#include "messagenumbers.h"
#include "peimage.h"
#include "types.h"
#include "utility.h"

// The text of a field up to the first byte that isn't printable
static UString fieldText(const char* field, const size_t size)
{
    std::string text;
    for (size_t i = 0; i < size && field[i] >= ' ' && field[i] <= '~'; i++)
        text += field[i];
    return UString(text.substr(0, text.find_last_not_of(' ') + 1).c_str());
}

static bool isBcd(const UINT8 value, const UINT8 first, const UINT8 last)
{
    return (value & 0x0F) <= 9 && value >= first && value <= last;
}

// The bytes of an Insyde version table and of what can belong to it, or an empty string if none is there
static std::string insydeVersionTableBytes(const ByteReader & reader, const UINT32 offset)
{
    INSYDE_VERSION_TABLE table;
    std::vector<char> bytes;
    if (!reader.read(offset, table)
        || memcmp(table.Signature, "$BVDT", sizeof(table.Signature)) != 0
        || table.Separator != '$'
        || table.Separator2 != '$'
        || table.Separator3 != '$'
        || table.Separator4 != '$'
        || !reader.readArray(offset, std::min(reader.size() - offset, (UINT64)INSYDE_VERSION_TABLE_MAX_SIZE),
                             bytes))
        return std::string();
    return std::string(bytes.begin(), bytes.end());
}

static UINT32 insydeVersionFieldsSize(const ByteReader & reader, const UINT32 offset)
{
    const std::string bytes = insydeVersionTableBytes(reader, offset);
    if (bytes.empty())
        return 0;
    const std::string ending = INSYDE_VERSION_TABLE_END;
    const size_t end = bytes.find(ending, sizeof(INSYDE_VERSION_TABLE) + sizeof(UINT32));
    UINT32 size = 0;
    if (end != std::string::npos
        && reader.read((UINT64)offset + end - sizeof(size), size)
        && size == end + ending.size())
        return size;

    // Without the last field the name of the compiler is the last one, or a name of the product behind it
    const std::string ranges = INSYDE_VERSION_TABLE_RANGES;
    const std::string compiler = INSYDE_VERSION_TABLE_COMPILER;
    if (bytes.size() >= INSYDE_VERSION_TABLE_COMPILER_END
        && bytes.compare(INSYDE_VERSION_TABLE_RANGES_OFFSET, ranges.size(), ranges) == 0
        && bytes.compare(INSYDE_VERSION_TABLE_COMPILER_END - sizeof(UINT16) - compiler.size(), compiler.size(),
                         compiler)
            == 0)
        return (UINT32)std::min(bytes.find('\xFF', INSYDE_VERSION_TABLE_COMPILER_END), bytes.size());
    return sizeof(INSYDE_VERSION_TABLE);
}

// The blank bytes that align what follows the fields belong to the table
static UINT32 insydeVersionTableSize(const ByteReader & reader, const UINT32 offset)
{
    const UINT32 size = insydeVersionFieldsSize(reader, offset);
    const UINT32 alignedSize = (size + 15) / 16 * 16;
    std::vector<char> filler;
    if (!reader.readArray((UINT64)offset + size, alignedSize - size, filler)
        || (size_t)std::count(filler.begin(), filler.end(), '\xFF') != filler.size())
        return size;
    return alignedSize;
}

static void describeInsydeVersionTable(const UByteArray & data, VENDOR_DATA_INFO & item)
{
    const ByteReader reader(data);
    INSYDE_VERSION_TABLE table;
    (void)reader.read(0, table);
    item.type = Types::VendorData;
    item.subtype = Subtypes::InsydeVendorData;
    item.name = UString("Insyde version table");
    item.text = fieldText(table.Version, sizeof(table.Version));
    item.info = UString("Version: ") + item.text + UString("\n");
    const bool withCoreVersion = table.Separator5 == '$';
    const UString product = fieldText(table.Product, sizeof(table.Product) + (withCoreVersion ? 0 : 1));
    if (!product.isEmpty())
        item.info += UString("Product: ") + product + UString("\n");
    const UString coreVersion = fieldText(table.CoreVersion, sizeof(table.CoreVersion));
    if (withCoreVersion && !coreVersion.isEmpty())
        item.info += UString("Core version: ") + coreVersion + UString("\n");
    if (isBcd(table.Date[0], 0x00, 0x99) && isBcd(table.Date[1], 0x01, 0x12) && isBcd(table.Date[2], 0x01, 0x31))
        item.info += usprintf("Build date: %02X.%02X.20%02X %02X:%02X:%02X\n", table.Date[2], table.Date[1],
                              table.Date[0], table.Time[0], table.Time[1], table.Time[2]);

    const std::string bytes(data.constData(), (size_t)data.size());
    const std::string esrt = INSYDE_VERSION_TABLE_ESRT;
    const size_t esrtOffset = bytes.find(esrt, sizeof(table));
    INSYDE_VERSION_TABLE_ESRT_FIELD field;
    if (esrtOffset != std::string::npos && reader.read((UINT64)esrtOffset + esrt.size(), field))
        item.info += UString("ESRT GUID: ")
            + guidToUString(field.Guid, false)
            + usprintf("\nESRT version: %Xh (%u)\n", field.Version, field.Version);
}

// The records of a DMI store, and where they end. Returns false if one isn't valid, or if the rest isn't blank
static bool insydeDmiRecords(const ByteReader & reader, const UINT32 offset,
                             std::vector<INSYDE_DMI_RECORD> & records, UINT32 & end)
{
    UINT32 signature = 0;
    if (!reader.read(offset, signature)
        || signature != INSYDE_DMI_STORE_SIGNATURE
        || !reader.fits(offset, INSYDE_DMI_STORE_SIZE))
        return false;
    end = sizeof(signature);
    INSYDE_DMI_RECORD record;
    while (end + sizeof(record) <= INSYDE_DMI_STORE_SIZE
           && reader.read((UINT64)offset + end, record)
           && record.StructureType != 0xFF) {
        if ((record.State != INSYDE_DMI_RECORD_VALID && record.State != INSYDE_DMI_RECORD_REPLACED)
            || record.Size < sizeof(record)
            || end + record.Size > INSYDE_DMI_STORE_SIZE)
            return false;
        records.push_back(record);
        end += record.Size;
    }
    std::vector<char> rest;
    return reader.readArray((UINT64)offset + end, INSYDE_DMI_STORE_SIZE - end, rest)
        && (size_t)std::count(rest.begin(), rest.end(), '\xFF') == rest.size();
}

static UINT32 insydeDmiStoreSize(const ByteReader & reader, const UINT32 offset)
{
    std::vector<INSYDE_DMI_RECORD> records;
    UINT32 end = 0;
    return insydeDmiRecords(reader, offset, records, end) ? INSYDE_DMI_STORE_SIZE : 0;
}

static void describeInsydeDmiStore(const UByteArray & data, VENDOR_DATA_INFO & item)
{
    std::vector<INSYDE_DMI_RECORD> records;
    UINT32 end = 0;
    (void)insydeDmiRecords(ByteReader(data), 0, records, end);
    UINT32 replaced = 0;
    for (size_t i = 0; i < records.size(); i++)
        replaced += records[i].State == INSYDE_DMI_RECORD_REPLACED;
    item.type = Types::DirectoryTable;
    item.subtype = Subtypes::InsydeDmiStore;
    item.name = UString("Insyde DMI store");
    item.headerSize = sizeof(UINT32);
    item.info = usprintf("Records: %u\nReplaced records: %u\n", (UINT32)records.size(), replaced);
    item.contents = InsydeDmiContents;
}

static const char* dmiFieldName(const UINT8 type, const UINT8 field)
{
    static const struct {
        UINT8 type;
        UINT8 field;
        const char* name;
    } fields[] = {
        { 0, 0x04, "BIOS vendor" },          { 0, 0x05, "BIOS version" },
        { 1, 0x04, "System manufacturer" },  { 1, 0x05, "System product name" },
        { 1, 0x06, "System version" },       { 1, 0x07, "System serial number" },
        { 1, 0x08, "System UUID" },          { 1, 0x19, "System SKU number" },
        { 1, 0x1A, "System family" },        { 2, 0x04, "Board manufacturer" },
        { 2, 0x05, "Board product name" },   { 2, 0x06, "Board version" },
        { 2, 0x07, "Board serial number" },  { 2, 0x08, "Board asset tag" },
        { 3, 0x04, "Chassis manufacturer" }, { 3, 0x05, "Chassis type" },
        { 3, 0x06, "Chassis version" },      { 3, 0x07, "Chassis serial number" },
        { 3, 0x08, "Chassis asset tag" },    { 3, 0x15, "Chassis SKU number" },
    };
    for (size_t i = 0; i < sizeof(fields) / sizeof(fields[0]); i++) {
        if (fields[i].type == type && fields[i].field == field)
            return fields[i].name;
    }
    return type == INSYDE_DMI_OEM_STRINGS ? "OEM string" : "DMI record";
}

// The value of a record as its field has it: a UUID, a text, or bytes if it is neither
static UString dmiValueText(const INSYDE_DMI_RECORD & record, const UByteArray & value)
{
    EFI_GUID uuid;
    if (record.StructureType == INSYDE_DMI_SYSTEM
        && record.FieldOffset == INSYDE_DMI_SYSTEM_UUID
        && (size_t)value.size() == sizeof(uuid)
        && ByteReader(value).read(0, uuid))
        return guidToUString(uuid, false);
    const std::string text(value.constData(), (size_t)value.size());
    for (size_t i = 0; i < text.size(); i++) {
        if (text[i] < ' ' || text[i] > '~')
            return UString(value.toHex().constData());
    }
    return UString(text.c_str());
}

void FfsParser::parseInsydeDmiStore(const UByteArray & data, const UModelIndex & index)
{
    std::vector<INSYDE_DMI_RECORD> records;
    UINT32 end = 0;
    (void)insydeDmiRecords(ByteReader(data), 0, records, end);
    UINT32 offset = sizeof(UINT32);
    for (size_t i = 0; i < records.size(); i++) {
        const INSYDE_DMI_RECORD & record = records[i];
        const UByteArray value = data.mid(offset + sizeof(record), record.Size - sizeof(record));
        const UString info = usprintf("SMBIOS structure type: %u\nField offset: %Xh\nState: %02Xh (%s)\nValue: ",
                                      record.StructureType, record.FieldOffset, record.State,
                                      record.State == INSYDE_DMI_RECORD_REPLACED ? "replaced" : "valid")
            + dmiValueText(record, value);
        model->addItem(offset, Types::DirectoryTableEntry, Subtypes::InsydeDmiStore,
                       UString(dmiFieldName(record.StructureType, record.FieldOffset)), UString(), info,
                       data.mid(offset, sizeof(record)), value, UByteArray(), fixedStateInRawArea(model, index),
                       index);
        offset += record.Size;
    }
    if (!records.empty() && end < (UINT32)data.size())
        addPadding(model, end, data.mid(end), index);
}

// Reads the headers of a software list and the texts between them. Returns false if they don't fit together
static bool insydeSoftwareListHeaders(const ByteReader & reader, const UINT32 offset,
                                      INSYDE_SOFTWARE_LIST_HEADER & header, UString (&texts)[3],
                                      USWID_HEADER & uswid)
{
    if (!reader.read(offset, header)
        || header.Signature2 != INSYDE_SOFTWARE_LIST_SIGNATURE2
        || header.Version != INSYDE_SOFTWARE_LIST_VERSION)
        return false;
    UINT64 at = (UINT64)offset + sizeof(header);
    for (size_t i = 0; i < 3; i++) {
        UINT8 size = 0;
        std::vector<char> text;
        if (!reader.read(at, size) || size == 0 || !reader.readArray(at + 1, size, text) || text.back() != 0)
            return false;
        texts[i] = fieldText(text.data(), text.size());
        at += 1 + size;
    }
    return reader.read(at, uswid)
        && memcmp(uswid.Signature, USWID_SIGNATURE, sizeof(uswid.Signature)) == 0
        && uswid.Version == USWID_VERSION
        && uswid.HeaderSize == sizeof(uswid)
        && at + sizeof(uswid) == (UINT64)offset + header.HeaderSize;
}

static UINT32 insydeSoftwareListSize(const ByteReader & reader, const UINT32 offset)
{
    INSYDE_SOFTWARE_LIST_HEADER header;
    UString texts[3];
    USWID_HEADER uswid;
    if (!insydeSoftwareListHeaders(reader, offset, header, texts, uswid)
        || !reader.fits((UINT64)offset + header.HeaderSize, uswid.DataSize))
        return 0;
    return header.HeaderSize + uswid.DataSize;
}

static void describeInsydeSoftwareList(const UByteArray & data, VENDOR_DATA_INFO & item)
{
    INSYDE_SOFTWARE_LIST_HEADER header;
    UString texts[3];
    USWID_HEADER uswid;
    (void)insydeSoftwareListHeaders(ByteReader(data), 0, header, texts, uswid);
    item.type = Types::VendorData;
    item.subtype = Subtypes::InsydeVendorData;
    item.name = UString("Insyde software list");
    item.text = texts[2];
    item.headerSize = header.HeaderSize;
    item.info = UString("Vendor: ")
        + texts[0]
        + UString("\nProduct: ")
        + texts[1]
        + UString("\nVersion: ")
        + texts[2]
        + UString("\nGUID: ")
        + guidToUString(header.Guid, false)
        + usprintf("\nuSWID version: %u\n", uswid.Version);
    if (!(uswid.Flags & USWID_FLAG_COMPRESSED) || uswid.Compression != USWID_COMPRESSION_LZMA)
        return;

    UINT8 algorithm = COMPRESSION_ALGORITHM_UNKNOWN;
    UINT32 dictionarySize = 0;
    UByteArray efiUnpacked;
    item.info += UString("Compression algorithm: LZMA\n");
    if (decompress(data.mid(header.HeaderSize), EFI_CUSTOMIZED_COMPRESSION, algorithm, dictionarySize,
                   item.unpacked, efiUnpacked)
            != U_SUCCESS
        || algorithm != COMPRESSION_ALGORITHM_LZMA) {
        item.unpacked = UByteArray();
        item.error = MessageText(InsydeMessages::SoftwareListUnpackFailed, UString("can't be unpacked"));
        return;
    }
    item.info += usprintf("LZMA dictionary size: %Xh\nUncompressed size: %Xh (%u)\n", dictionarySize,
                          (UINT32)item.unpacked.size(), (UINT32)item.unpacked.size());
}

// The block is blank behind its fields, so at the end of a volume it can be shorter
static UINT32 lenovoVpdSize(const ByteReader & reader, const UINT32 offset)
{
    LENOVO_VPD vpd;
    if (!reader.read(offset, vpd) || memcmp(vpd.Text, LENOVO_VPD_TEXT, sizeof(vpd.Text)) != 0)
        return 0;
    return (UINT32)std::min(reader.size() - offset, (UINT64)LENOVO_VPD_SIZE);
}

static void describeLenovoVpd(const UByteArray & data, VENDOR_DATA_INFO & item)
{
    LENOVO_VPD vpd;
    (void)ByteReader(data).read(0, vpd);
    item.type = Types::VendorData;
    item.subtype = Subtypes::LenovoVendorData;
    item.name = UString("Lenovo vital product data");
    item.text = fieldText(vpd.BiosId, sizeof(vpd.BiosId));
    if (!item.text.isEmpty())
        item.info = UString("BIOS ID: ") + item.text + UString("\n");
    const UString controllerId = fieldText(vpd.ControllerFirmwareId, sizeof(vpd.ControllerFirmwareId));
    if (!controllerId.isEmpty())
        item.info += UString("Controller firmware ID: ") + controllerId + UString("\n");
}

// Reads the ranges of a flash map. Returns false if there is none, or if the rest of the block isn't blank
static bool lenovoFlashRanges(const ByteReader & reader, const UINT32 offset,
                              std::vector<LENOVO_FLASH_RANGE> & ranges)
{
    const UINT32 headerSize = 2 * sizeof(UINT32);
    UINT32 signature = 0;
    if (!reader.read((UINT64)offset + sizeof(signature), signature)
        || signature != LENOVO_FLASH_MAP_SIGNATURE2
        || !reader.readArray((UINT64)offset + headerSize,
                             (LENOVO_FLASH_MAP_SIZE - headerSize) / sizeof(LENOVO_FLASH_RANGE), ranges))
        return false;
    size_t count = 0;
    while (count < ranges.size() && (ranges[count].Offset != UINT32_MAX || ranges[count].Size != UINT32_MAX))
        count++;
    if (count == 0 || count == ranges.size())
        return false;
    for (size_t i = count; i < ranges.size(); i++) {
        if (ranges[i].Offset != UINT32_MAX || ranges[i].Size != UINT32_MAX)
            return false;
    }
    ranges.resize(count);
    return true;
}

static UINT32 lenovoFlashMapSize(const ByteReader & reader, const UINT32 offset)
{
    std::vector<LENOVO_FLASH_RANGE> ranges;
    return lenovoFlashRanges(reader, offset, ranges) ? LENOVO_FLASH_MAP_SIZE : 0;
}

static void describeLenovoFlashMap(const UByteArray & data, VENDOR_DATA_INFO & item)
{
    std::vector<LENOVO_FLASH_RANGE> ranges;
    (void)lenovoFlashRanges(ByteReader(data), 0, ranges);
    item.type = Types::DirectoryTable;
    item.subtype = Subtypes::LenovoFlashMap;
    item.name = UString("Lenovo flash map");
    item.info = usprintf("Entry count: %u\n", (UINT32)ranges.size());
    item.headerSize = 2 * sizeof(UINT32);
    for (size_t i = 0; i < ranges.size(); i++) {
        const VENDOR_DATA_ENTRY entry = { item.headerSize + (UINT32)(i * sizeof(LENOVO_FLASH_RANGE)),
                                          (UINT32)sizeof(LENOVO_FLASH_RANGE), UString("Flash range"),
                                          usprintf("Range offset: %Xh\nRange size: %Xh (%u)\n", ranges[i].Offset,
                                                   ranges[i].Size, ranges[i].Size),
                                          0 };
        item.entries.push_back(entry);
    }
}

// Reads the areas of a table. Returns false if there is none, or if the data of an area isn't behind the one of
// the area before
static bool lenovoAreas(const ByteReader & reader, const UINT32 offset, std::vector<LENOVO_AREA> & areas)
{
    static const UINT8 blank[sizeof(LENOVO_AREA)] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
                                                      0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };
    UINT64 dataEnd = 0;
    LENOVO_AREA area;
    for (UINT32 i = 0; i <= LENOVO_AREA_MAX_COUNT; i++) {
        if (!reader.read((UINT64)offset + i * sizeof(area), area))
            return false;
        if (memcmp(&area, blank, sizeof(area)) == 0)
            break;
        if ((i == 0 && area.Name != LENOVO_AREA_TABLE_SIGNATURE)
            || (i == 1 && area.Name != LENOVO_AREA_TABLE_SIGNATURE2)
            || area.Offset % LENOVO_AREA_PAGE_SIZE != 0
            || area.DataOffset < dataEnd
            || !reader.fits((UINT64)offset + area.DataOffset, LENOVO_AREA_DATA_SIZE))
            return false;
        dataEnd = (UINT64)area.DataOffset + LENOVO_AREA_DATA_SIZE;
        areas.push_back(area);
    }
    return areas.size() >= 2
        && areas.size() <= LENOVO_AREA_MAX_COUNT
        && areas[0].DataOffset >= (areas.size() + 1) * sizeof(area);
}

static UINT32 lenovoAreaTableSize(const ByteReader & reader, const UINT32 offset)
{
    std::vector<LENOVO_AREA> areas;
    return lenovoAreas(reader, offset, areas) ? areas.back().DataOffset + LENOVO_AREA_DATA_SIZE : 0;
}

static void describeLenovoAreaTable(const UByteArray & data, VENDOR_DATA_INFO & item)
{
    std::vector<LENOVO_AREA> areas;
    (void)lenovoAreas(ByteReader(data), 0, areas);
    item.type = Types::DirectoryTable;
    item.subtype = Subtypes::LenovoAreaTable;
    item.name = UString("Lenovo area table");
    item.info = usprintf("Entry count: %u\n", (UINT32)areas.size());
    std::vector<VENDOR_DATA_ENTRY> blocks;
    for (size_t i = 0; i < areas.size(); i++) {
        const UINT32 size = areas[i].PageCount * LENOVO_AREA_PAGE_SIZE;
        const UString name = fieldText(reinterpret_cast<const char*>(&areas[i].Name), sizeof(areas[i].Name));
        const VENDOR_DATA_ENTRY entry = { (UINT32)(i * sizeof(LENOVO_AREA)), (UINT32)sizeof(LENOVO_AREA), name,
                                          usprintf("Area offset: %Xh\nArea size: %Xh (%u)\nData offset: %Xh\n"
                                                   "Unknown: %Xh\n",
                                                   areas[i].Offset, size, size, areas[i].DataOffset,
                                                   areas[i].Unknown),
                                          0 };
        item.entries.push_back(entry);
        const VENDOR_DATA_ENTRY block = { areas[i].DataOffset, LENOVO_AREA_DATA_SIZE, name + UString(" data"),
                                          UString(), Subtypes::LenovoVendorData };
        blocks.push_back(block);
    }
    item.entries.insert(item.entries.end(), blocks.begin(), blocks.end());
}

static UINT32 amiRomLayoutSize(const ByteReader & reader, const UINT32 offset)
{
    AMI_ROM_LAYOUT_HEADER header;
    if (!reader.read(offset, header)
        || header.Version != AMI_ROM_LAYOUT_VERSION
        || header.EntrySize != sizeof(AMI_ROM_LAYOUT_ENTRY))
        return 0;
    const UINT64 size = sizeof(header) + (UINT64)header.EntryCount * sizeof(AMI_ROM_LAYOUT_ENTRY);
    return reader.fits(offset, size) ? (UINT32)size : 0;
}

static void describeAmiRomLayout(const UByteArray & data, VENDOR_DATA_INFO & item)
{
    const ByteReader reader(data);
    AMI_ROM_LAYOUT_HEADER header;
    std::vector<AMI_ROM_LAYOUT_ENTRY> areas;
    (void)(reader.read(0, header) && reader.readArray(sizeof(header), header.EntryCount, areas));
    item.type = Types::DirectoryTable;
    item.subtype = Subtypes::AmiRomLayout;
    item.name = UString("AMI ROM layout");
    item.info = usprintf("Version: %u\nEntry size: %Xh (%u)\nEntry count: %u\n", header.Version, header.EntrySize,
                         header.EntrySize, header.EntryCount);
    item.headerSize = sizeof(header);
    const EFI_GUID unnamed = { };
    for (size_t i = 0; i < areas.size(); i++) {
        const AMI_ROM_LAYOUT_ENTRY & area = areas[i];
        const bool named = memcmp(&area.Guid, &unnamed, sizeof(unnamed)) != 0;
        const char* type = area.Type == 0 ? " (volume)" : area.Type == 1 ? " (data)" : "";
        VENDOR_DATA_ENTRY entry;
        entry.offset = item.headerSize + (UINT32)(i * sizeof(AMI_ROM_LAYOUT_ENTRY));
        entry.size = sizeof(AMI_ROM_LAYOUT_ENTRY);
        entry.name = named ? guidToUString(area.Guid) : UString("Unnamed area");
        entry.info = UString("GUID: ")
            + guidToUString(area.Guid, false)
            + usprintf("\nAddress: %" PRIX64 "h\nArea offset: %Xh\nArea size: %Xh (%u)\n", area.Address,
                       area.Offset, area.Size, area.Size)
            + usprintf("Type: %Xh%s\nAttributes: %08Xh\n", area.Type, type, area.Attributes);
        entry.dataSubtype = 0;
        item.entries.push_back(entry);
    }
}

static UINT32 asusBackupSize(const ByteReader & reader, const UINT32 offset)
{
    UINT32 signature = 0;
    return reader.read((UINT64)offset + sizeof(signature), signature) && signature == ASUS_BACKUP_SIGNATURE2
        ? ASUS_BACKUP_SIZE
        : 0;
}

static void describeAsusBackup(const UByteArray &, VENDOR_DATA_INFO & item)
{
    item.type = Types::VendorData;
    item.subtype = Subtypes::AsusVendorData;
    item.name = UString("ASUS backup store");
}

static bool isZero(const UINT8* bytes, const size_t size)
{
    for (size_t i = 0; i < size; i++) {
        if (bytes[i] != 0)
            return false;
    }
    return true;
}

// Whether size bytes of zeros stand at the offset
static bool hasZeros(const ByteReader & reader, const UINT64 offset, const UINT32 size)
{
    std::vector<UINT8> bytes;
    return reader.readArray(offset, size, bytes) && isZero(bytes.data(), bytes.size());
}

static UINT32 insydeHs2Size(const ByteReader & reader, const UINT32 offset)
{
    return hasZeros(reader, (UINT64)offset + sizeof(UINT32), 12) ? INSYDE_HS2_SIZE : 0;
}

static UINT32 insydeHcsSize(const ByteReader & reader, const UINT32 offset)
{
    return hasZeros(reader, (UINT64)offset + 2 * sizeof(UINT32), 8) ? INSYDE_HCS_SIZE : 0;
}

static UINT32 insydeHssSize(const ByteReader & reader, const UINT32 offset)
{
    return hasZeros(reader, (UINT64)offset + sizeof(UINT32), 28) ? INSYDE_HSS_SIZE : 0;
}

static void describeInsydeHs2(const UByteArray & data, VENDOR_DATA_INFO & item)
{
    INSYDE_HS2_HEADER header;
    (void)ByteReader(data).read(0, header);
    item.type = Types::VendorData;
    item.subtype = Subtypes::InsydeVendorData;
    item.name = UString("Insyde $HS2 block");
    item.info = UString("GUID: ") + guidToUString(header.Guid, false) + UString("\n");
}

static void describeInsydeHcs(const UByteArray & data, VENDOR_DATA_INFO & item)
{
    UINT32 number = 0;
    (void)ByteReader(data).read(sizeof(UINT32), number);
    item.type = Types::VendorData;
    item.subtype = Subtypes::InsydeVendorData;
    item.name = UString("Insyde $HCS block");
    item.info = usprintf("Number: %08Xh\n", number);
}

static void describeInsydeHss(const UByteArray &, VENDOR_DATA_INFO & item)
{
    item.type = Types::VendorData;
    item.subtype = Subtypes::InsydeVendorData;
    item.name = UString("Insyde $HSS block");
}

static UINT32 insydeFileSize(const ByteReader & reader, const UINT32 offset)
{
    INSYDE_FILE_HEADER header;
    std::vector<UINT16> name;
    if (!reader.read(offset, header)
        || header.DataSize == 0
        || header.NameSize < 2 * sizeof(UINT16)
        || header.NameSize > INSYDE_FILE_MAX_NAME_SIZE
        || header.NameSize % sizeof(UINT16) != 0
        || !reader.readArray((UINT64)offset + sizeof(header), header.NameSize / sizeof(UINT16), name)
        || name.back() != 0)
        return 0;
    for (size_t i = 0; i + 1 < name.size(); i++) {
        if (name[i] < ' ' || name[i] > '~')
            return 0;
    }
    const UINT64 size = sizeof(header) + (UINT64)header.NameSize + header.DataSize;
    return reader.fits(offset, size) ? (UINT32)size : 0;
}

static void describeInsydeFile(const UByteArray & data, VENDOR_DATA_INFO & item)
{
    INSYDE_FILE_HEADER header;
    (void)ByteReader(data).read(0, header);
    item.type = Types::VendorData;
    item.subtype = Subtypes::InsydeVendorData;
    item.name = UString("Insyde stored file");
    item.text = uFromUcs2(data.constData() + sizeof(header), header.NameSize);
    item.headerSize = sizeof(header) + header.NameSize;
    item.info = UString("File name: ") + item.text + usprintf("\nState: %08Xh\n", header.State);
    if (item.text == UString(INSYDE_BIOS_BACKUP_FILE))
        item.contents = RawAreaContents;
    if (item.text == UString(INSYDE_ME_HASH_FILE) && header.DataSize == SHA256_HASH_SIZE)
        item.check = InsydeFileHashCheck;
}

// Whether an LZMA stream whose header makes sense starts at the offset
static bool isHpBootBlockLzma(const ByteReader & reader, const UINT64 offset)
{
    UINT8 properties = 0;
    UINT32 dictionarySize = 0;
    UINT64 unpackedSize = 0;
    return reader.read(offset, properties)
        && reader.read(offset + sizeof(properties), dictionarySize)
        && reader.read(offset + sizeof(properties) + sizeof(dictionarySize), unpackedSize)
        && properties == HP_BOOT_BLOCK_LZMA
        && dictionarySize != 0
        && (dictionarySize & (dictionarySize - 1)) == 0
        && unpackedSize != 0
        && unpackedSize <= HP_BOOT_BLOCK_MAX_UNPACKED;
}

static bool hasMarker(const char* bytes, const char* marker)
{
    return memcmp(bytes, marker, strlen(marker)) == 0;
}

// Whether size bytes of FFh stand at the offset
static bool isBlank(const ByteReader & reader, const UINT64 offset, const UINT32 size)
{
    std::vector<UINT8> bytes;
    return reader.readArray(offset, size, bytes)
        && std::count(bytes.begin(), bytes.end(), (UINT8)0xFF) == (std::ptrdiff_t)bytes.size();
}

static UINT32 hpBootBlockSize(const ByteReader & reader, const UINT32 offset)
{
    HP_BOOT_BLOCK_HEADER header;
    EFI_FFS_FILE_HEADER fileHeader;
    const UINT64 contentOffset = (UINT64)offset + sizeof(header);
    if (!reader.read(offset, header)
        || (!hasMarker(header.Marker, HP_BOOT_BLOCK_MARKER) && !hasMarker(header.Marker, HP_BOOT_BLOCK_MARKER2))
        || header.Size < HP_BOOT_BLOCK_MIN_SIZE
        || !reader.fits(offset, header.Size))
        return 0;
    const bool hasFiles = readValidFileHeader(reader, contentOffset, fileHeader)
        && sizeof(header) + (UINT64)uint24ToUint32(fileHeader.Size) <= header.Size;
    const bool isEmpty = header.Size == HP_BOOT_BLOCK_MIN_SIZE
        && isBlank(reader, contentOffset, HP_BOOT_BLOCK_MIN_SIZE - sizeof(header));
    return hasFiles || isEmpty || isHpBootBlockLzma(reader, contentOffset) ? header.Size : 0;
}

static void describeHpBootBlock(const UByteArray & data, VENDOR_DATA_INFO & item)
{
    HP_BOOT_BLOCK_HEADER header;
    (void)ByteReader(data).read(0, header);
    item.type = Types::VendorData;
    item.subtype = Subtypes::HpVendorData;
    item.name = isBlank(ByteReader(data), sizeof(header), (UINT32)(data.size() - sizeof(header)))
        ? UString("HP boot block signature")
        : UString("HP boot block backup");
    item.headerSize = sizeof(header);
    item.info = hasMarker(header.Marker, HP_BOOT_BLOCK_MARKER)
        ? usprintf("Marker: %s\nUnknown: %Xh\n", HP_BOOT_BLOCK_MARKER, header.Unknown)
        : usprintf("Marker: %s\n", HP_BOOT_BLOCK_MARKER2);
    item.contents = HpBootBlockContents;
    item.check = HpBootBlockCheck;
}

static bool hasSecondHpSignature(const ByteReader & reader, const UINT64 offset)
{
    HP_SIGNATURE_PAGE_SECOND second;
    return reader.read(offset, second)
        && hasMarker(second.Marker, HP_SIGNATURE_PAGE_MARKER2)
        && second.Zero == 0
        && hasMarker(second.End, HP_SIGNATURE_PAGE_END);
}

static UINT32 hpSignaturePageSize(const ByteReader & reader, const UINT32 offset)
{
    HP_SIGNATURE_PAGE_HEADER header;
    if (!reader.read(offset, header) || !hasMarker(header.Marker, HP_SIGNATURE_PAGE_MARKER) || header.Zero != 0)
        return 0;
    const UINT32 size = sizeof(header)
        + (hasSecondHpSignature(reader, (UINT64)offset + sizeof(header)) ? sizeof(HP_SIGNATURE_PAGE_SECOND) : 0);
    return isBlank(reader, (UINT64)offset + size, HP_SIGNATURE_PAGE_SIZE - size) ? HP_SIGNATURE_PAGE_SIZE : 0;
}

static void describeHpSignaturePage(const UByteArray & data, VENDOR_DATA_INFO & item)
{
    item.type = Types::VendorData;
    item.subtype = Subtypes::HpVendorData;
    item.name = UString("HP $FVMNSIG page");
    item.info = usprintf("Signatures: %u\n",
                         hasSecondHpSignature(ByteReader(data), sizeof(HP_SIGNATURE_PAGE_HEADER)) ? 2 : 1);
    item.check = HpSignaturePageCheck;
}

// Reads the record of a flash log at the offset. Returns false if none is there
static bool hpFlashLogRecord(const ByteReader & reader, const UINT64 offset, HP_FLASH_LOG_RECORD & record,
                             std::vector<char> & data)
{
    UINT8 end = 0;
    return reader.read(offset, record)
        && record.Start == HP_FLASH_LOG_RECORD_START
        && record.Size > sizeof(record)
        && reader.readArray(offset + sizeof(record), record.Size - sizeof(record) - sizeof(end), data)
        && reader.read(offset + record.Size - sizeof(end), end)
        && end == HP_FLASH_LOG_RECORD_END;
}

static UINT32 hpFlashLogSize(const ByteReader & reader, const UINT32 offset)
{
    HP_FLASH_LOG_HEADER header;
    if (!reader.read(offset, header)
        || !hasMarker(header.Marker, HP_FLASH_LOG_MARKER)
        || header.Blank != UINT32_MAX)
        return 0;
    UINT32 size = sizeof(header);
    HP_FLASH_LOG_RECORD record;
    std::vector<char> data;
    while (size < HP_FLASH_LOG_MAX_SIZE && hpFlashLogRecord(reader, (UINT64)offset + size, record, data))
        size += record.Size;
    return size == sizeof(header) ? 0 : size;
}

static UString hpFlashLogTime(const std::vector<char> & data)
{
    HP_FLASH_LOG_TIME time;
    if (data.size() != sizeof(time))
        return UString("invalid date");
    memcpy(&time, data.data(), sizeof(time));
    if (!isBcd(time.Century, 0x00, 0x99)
        || !isBcd(time.Year, 0x00, 0x99)
        || !isBcd(time.Month, 0x01, 0x12)
        || !isBcd(time.Day, 0x01, 0x31)
        || !isBcd(time.Hour, 0x00, 0x23)
        || !isBcd(time.Minute, 0x00, 0x59)
        || !isBcd(time.Second, 0x00, 0x59))
        return UString("invalid date");
    return usprintf("%02X.%02X.%02X%02X %02X:%02X:%02X", time.Day, time.Month, time.Century, time.Year, time.Hour,
                    time.Minute, time.Second);
}

static void describeHpFlashLog(const UByteArray & data, VENDOR_DATA_INFO & item)
{
    item.type = Types::VendorData;
    item.subtype = Subtypes::HpVendorData;
    item.name = UString("HP flash log");
    item.headerSize = sizeof(HP_FLASH_LOG_HEADER);

    // The names and versions in front of the end of an update are those of the update. One that wasn't finished
    // has no end, and is logged again when it is tried again
    const ByteReader reader(data);
    UINT32 records = 0;
    UINT32 updates = 0;
    UString lines;
    UString file;
    UString versions;
    HP_FLASH_LOG_RECORD record;
    std::vector<char> value;
    for (UINT64 offset = sizeof(HP_FLASH_LOG_HEADER); hpFlashLogRecord(reader, offset, record, value);
         offset += record.Size) {
        records++;
        if (record.Type == HP_FLASH_LOG_FILE)
            file = UString(", ") + fieldText(value.data(), value.size());
        else if (record.Type == HP_FLASH_LOG_BIOS || record.Type == HP_FLASH_LOG_FIRMWARE)
            versions = UString(", ") + fieldText(value.data(), value.size());
        else if (record.Type == HP_FLASH_LOG_UPDATE_END) {
            updates++;
            lines += UString("Update: ") + hpFlashLogTime(value) + file + versions + UString("\n");
            file = UString();
            versions = UString();
        }
    }
    item.info = usprintf("Records: %u\nUpdates: %u\n", records, updates) + lines;
}

static UINT32 hpVersionBlockSize(const ByteReader & reader, const UINT32 offset)
{
    HP_VERSION_BLOCK block;
    if (!reader.read(offset, block)
        || block.Version[2] != '.'
        || fieldText(block.Version, sizeof(block.Version)).length() != sizeof(block.Version)
        || fieldText(block.BoardId, sizeof(block.BoardId)).isEmpty()
        || !isZero(block.Zeros, sizeof(block.Zeros)))
        return 0;
    return sizeof(block);
}

static void describeHpVersionBlock(const UByteArray & data, VENDOR_DATA_INFO & item)
{
    HP_VERSION_BLOCK block;
    (void)ByteReader(data).read(0, block);
    item.type = Types::VendorData;
    item.subtype = Subtypes::HpVendorData;
    item.name = UString("HP version block");
    item.text = fieldText(block.Version, sizeof(block.Version));
    item.info = UString("Version: ")
        + item.text
        + UString("\nBoard ID: ")
        + fieldText(block.BoardId, sizeof(block.BoardId))
        + UString("\n");
}

static UINT32 sonyPictureSize(const ByteReader & reader, const UINT32 offset)
{
    SONY_PICTURE_HEADER header;
    if (!reader.read(offset, header)
        || header.Size < sizeof(header)
        || header.Size - sizeof(header) != header.CompressedSize)
        return 0;
    return header.Size;
}

static void describeSonyPicture(const UByteArray & data, VENDOR_DATA_INFO & item)
{
    SONY_PICTURE_HEADER header;
    (void)ByteReader(data).read(0, header);
    item.type = Types::VendorData;
    item.subtype = Subtypes::SonyVendorData;
    item.name = UString("Sony picture data");
    item.info = usprintf("Uncompressed size: %Xh (%u)\nChecksum: %02Xh", header.UncompressedSize,
                         header.UncompressedSize, header.Checksum);
    UINT8 sum = 0;
    for (int i = 0; i < data.size(); i++)
        sum = (UINT8)(sum + (UINT8)data.at(i));
    if (sum == 0) {
        item.info += UString(", valid\n");
    }
    else {
        item.info += usprintf(", invalid, should be %02Xh\n", (UINT8)(header.Checksum - sum));
        item.error = MessageText(SonyMessages::PictureChecksumInvalid, UString("checksum is invalid"));
    }
}

// clang-format off
const UINT8 dellPublicKey[DELL_PUBLIC_KEY_SIZE] = {
    0xC0, 0xFA, 0x73, 0xD1, 0x34, 0xD9, 0x5C, 0xE2, 0x97, 0x37, 0x6E, 0x4E, 0x4A, 0x45, 0x85, 0x0F,
    0x9B, 0xE5, 0xAF, 0x8D, 0xE0, 0x7E, 0xB9, 0x4F, 0x92, 0x3E, 0xE4, 0xDE, 0x0B, 0x0E, 0xED, 0x72,
    0xB4, 0x14, 0x2D, 0x4F, 0x59, 0xF2, 0x52, 0x6B, 0x2D, 0xBD, 0x4C, 0x2C, 0xA2, 0xFF, 0xB7, 0x95,
    0xD0, 0x39, 0x6A, 0xAB, 0x04, 0xD6, 0x31, 0x5E, 0x22, 0x1C, 0xF4, 0xD2, 0x96, 0x7A, 0x65, 0xF1,
};
// clang-format on

bool isDellSignatureValid(const UByteArray & data, const UINT8* key)
{
    if (data.size() <= DELL_SIGNATURE_SIZE)
        return false;
    UINT8 hash[SHA256_HASH_SIZE];
    sha256(data.constData() + DELL_SIGNATURE_SIZE, (size_t)data.size() - DELL_SIGNATURE_SIZE, hash);
    return ecdsa_check_signature(ECDSA_P256_SIZE, key, reinterpret_cast<const UINT8*>(data.constData()), hash,
                                 sizeof(hash))
        == ECDSA_SIGNATURE_VALID;
}

static UINT32 dellHashTableSize(const ByteReader & reader, const UINT32 offset)
{
    DELL_HASH_TABLE_HEADER header;
    if (!reader.read((UINT64)offset + DELL_SIGNATURE_SIZE, header)
        || header.Signature2 != DELL_HASH_TABLE_SIGNATURE2
        || header.HeaderSize != DELL_HASH_TABLE_HEADER_SIZE
        || header.EccOffset < header.HeaderSize
        || header.EccOffset > DELL_PAGE_SIZE
        || header.Size < DELL_PAGE_SIZE
        || header.Size % DELL_PAGE_SIZE != 0
        || !reader.fits((UINT64)offset + DELL_SIGNATURE_SIZE, header.Size))
        return 0;
    return DELL_SIGNATURE_SIZE + header.Size;
}

static UINT32 dellEmptyHashTableSize(const ByteReader & reader, const UINT32 offset)
{
    DELL_HASH_TABLE_HEADER header;
    return reader.read(offset, header)
            && header.Signature2 == DELL_HASH_TABLE_SIGNATURE2
            && header.HeaderSize == DELL_HASH_TABLE_HEADER_SIZE
            && header.Size == sizeof(header)
        ? header.Size
        : 0;
}

static bool isDellBiosRange(const DELL_HASH_RECORD & record)
{
    for (size_t i = 0; i < 4; i++) {
        if (record.MeVersion[i] != 0xFFFF)
            return false;
    }
    return true;
}

// How much of a range is hashed, from its start, or 0 when that isn't known. Only a range of one page is ever
// hashed in part, as the header and the partition table of the ME region are
static UINT32 dellHashedSize(const DELL_HASH_RECORD & record)
{
    const UINT32 lastPageSize = 0x100000 - (record.LastPage >> 12);
    if ((record.LastPage & 0xFFF) != 0 || lastPageSize > DELL_PAGE_SIZE)
        return 0;
    if (lastPageSize == DELL_PAGE_SIZE)
        return record.PageCount * DELL_PAGE_SIZE;
    return record.PageCount == 1 ? lastPageSize : 0;
}

// The records of a table in the bytes of its item
static std::vector<DELL_HASH_RECORD> dellHashRecords(const ByteReader & reader)
{
    std::vector<DELL_HASH_RECORD> records;
    DELL_HASH_TABLE_HEADER header;
    if (!reader.read(DELL_SIGNATURE_SIZE, header))
        return records;
    DELL_HASH_RECORD record;
    for (UINT64 offset = header.HeaderSize; offset + sizeof(record) <= header.EccOffset;
         offset += sizeof(record)) {
        if (!reader.read(DELL_SIGNATURE_SIZE + offset, record)
            || record.PageCount == 0
            || record.PageCount > 0xFFFFFFFFUL / DELL_PAGE_SIZE)
            break;
        records.push_back(record);
    }
    return records;
}

static void describeDellHashTable(const UByteArray & data, VENDOR_DATA_INFO & item)
{
    const ByteReader reader(data);
    DELL_HASH_TABLE_HEADER header;
    (void)reader.read(DELL_SIGNATURE_SIZE, header);
    item.type = Types::DirectoryTable;
    item.subtype = Subtypes::DellHashTable;
    item.name = UString("Dell hash table");
    item.headerSize = DELL_SIGNATURE_SIZE + header.HeaderSize;
    item.check = DellHashCheck;
    const std::vector<DELL_HASH_RECORD> records = dellHashRecords(reader);
    item.info = usprintf("Version: %u\nRange count: %u\n", header.Version, (UINT32)records.size());
    UINT32 pageCount = 0;
    for (size_t i = 0; i < records.size(); i++) {
        const DELL_HASH_RECORD & record = records[i];
        const UINT32 size = record.PageCount * DELL_PAGE_SIZE;
        pageCount += record.PageCount;
        VENDOR_DATA_ENTRY entry;
        entry.offset = item.headerSize + (UINT32)(i * sizeof(record));
        entry.size = sizeof(record);
        entry.name = UString("Flash range");
        entry.info = usprintf("Range offset: %Xh\nRange size: %Xh (%u)\n", record.FlashOffset, size, size);
        const UINT32 hashedSize = dellHashedSize(record);
        if (hashedSize != 0 && hashedSize != size)
            entry.info += usprintf("Hashed size: %Xh (%u)\n", hashedSize, hashedSize);
        if (!isDellBiosRange(record))
            entry.info += usprintf("ME version: %u.%u.%u.%u\n", record.MeVersion[0], record.MeVersion[1],
                                   record.MeVersion[2], record.MeVersion[3]);
        entry.info += UString("SHA-256 hash: ")
            + hexBytes(std::string(reinterpret_cast<const char*>(record.Hash), sizeof(record.Hash)))
            + UString("\n");
        entry.dataSubtype = 0;
        item.entries.push_back(entry);
    }
    if (header.EccOffset < header.Size) {
        const UString info = usprintf("Page count: %u\nEntry size: %Xh (%u)\n", pageCount,
                                      (UINT32)sizeof(DELL_PAGE_ECC), (UINT32)sizeof(DELL_PAGE_ECC));
        const VENDOR_DATA_ENTRY ecc = { DELL_SIGNATURE_SIZE + header.EccOffset, header.Size - header.EccOffset,
                                        UString("Dell page ECC table"), info, Subtypes::DellVendorData };
        item.entries.push_back(ecc);
    }
}

static void describeDellEmptyHashTable(const UByteArray & data, VENDOR_DATA_INFO & item)
{
    DELL_HASH_TABLE_HEADER header;
    (void)ByteReader(data).read(0, header);
    item.type = Types::DirectoryTable;
    item.subtype = Subtypes::DellHashTable;
    item.name = UString("Dell hash table");
    item.headerSize = sizeof(header);
    item.info = usprintf("Version: %u\nRange count: 0\n", header.Version);
}

static UINT32 dellSistSize(const ByteReader & reader, const UINT32 offset)
{
    DELL_SIST_HEADER header;
    const UINT64 start = (UINT64)offset + DELL_SIGNATURE_SIZE;
    if (!reader.read(start, header) || header.Size < sizeof(header))
        return 0;
    const UINT64 size = ((UINT64)header.Size + DELL_PAGE_SIZE - 1) / DELL_PAGE_SIZE * DELL_PAGE_SIZE;
    if (!reader.fits(start, size) || !hasZeros(reader, start + header.Size, (UINT32)(size - header.Size)))
        return 0;
    return DELL_SIGNATURE_SIZE + (UINT32)size;
}

static void describeDellSist(const UByteArray & data, VENDOR_DATA_INFO & item)
{
    DELL_SIST_HEADER header;
    (void)ByteReader(data).read(DELL_SIGNATURE_SIZE, header);
    item.type = Types::VendorData;
    item.subtype = Subtypes::DellVendorData;
    item.name = UString("Dell SIST block");
    item.headerSize = DELL_SIGNATURE_SIZE + sizeof(header);
    item.info = usprintf("Version: %u\nData size: %Xh (%u)\n", header.Version, header.Size, header.Size);
    if (header.Version == DELL_SIST_VERSION_1)
        item.check = DellSistCheck;
    else
        item.info += UString("Signature: not verified, how version 2 is signed isn't known\n");
}

static UINT32 dellRecordTableSize(const ByteReader & reader, const UINT32 offset)
{
    DELL_RECORD_TABLE_HEADER header;
    if (!reader.read(offset, header)
        || memcmp(&header.VolumeGuid, DELL_HASH_TABLE_VOLUME_GUID.constData(), sizeof(EFI_GUID)) != 0
        || header.RecordCount == 0
        || header.RecordsSize != header.RecordCount * (UINT32)DELL_RECORD_SIZE)
        return 0;
    return sizeof(header) + header.RecordsSize;
}

static void describeDellRecordTable(const UByteArray & data, VENDOR_DATA_INFO & item)
{
    DELL_RECORD_TABLE_HEADER header;
    (void)ByteReader(data).read(0, header);
    item.type = Types::VendorData;
    item.subtype = Subtypes::DellVendorData;
    item.name = UString("Dell record table");
    item.headerSize = sizeof(header);
    item.info = UString("Volume GUID: ")
        + guidToUString(header.VolumeGuid, false)
        + usprintf("\nRecord offset: %Xh\nRecord count: %u\n", header.RecordOffset, header.RecordCount);
}

// A place of HP's table, and which of its one-byte or two-byte differences the second copy has there
struct HP_COPY_PLACE {
    UINT32 offset;
    bool twoBytes;
    UINT8 index;
};

struct HP_COPY_TABLE {
    std::vector<UINT8> bytes;
    std::vector<UINT16> words;
    std::vector<HP_COPY_PLACE> places;
    UINT32 copySize;
    UINT32 size;
    UINT32 coveredSize; // Up to the last code read, also of a table that isn't valid
};

static bool readHpCopyTable(const ByteReader & reader, const UINT32 offset, HP_COPY_TABLE & table)
{
    table.coveredSize = 0;
    UINT32 byteCount = 0;
    UINT32 wordCount = 0;
    UINT64 at = (UINT64)offset + sizeof(UINT8);
    if (!reader.read(at, byteCount)
        || byteCount > HP_COPY_TABLE_MAX_COUNT
        || !reader.readArray(at + sizeof(byteCount), byteCount, table.bytes))
        return false;
    at += sizeof(byteCount) + byteCount;
    if (!reader.read(at, wordCount)
        || wordCount > HP_COPY_TABLE_MAX_COUNT
        || !reader.readArray(at + sizeof(wordCount), wordCount, table.words))
        return false;
    at += sizeof(wordCount) + wordCount * sizeof(UINT16);

    // Every difference is one, and has a place
    std::set<std::pair<bool, UINT8>> unused;
    for (UINT8 i = 0; i < byteCount; i++)
        unused.insert(std::make_pair(false, i));
    for (UINT8 i = 0; i < wordCount; i++)
        unused.insert(std::make_pair(true, i));
    if (std::count(table.bytes.begin(), table.bytes.end(), 0) != 0
        || std::count(table.words.begin(), table.words.end(), 0) != 0)
        return false;

    UINT64 place = 0;
    UINT32 distance = 0;
    const UINT64 end = std::min((UINT64)offset + HP_COPY_TABLE_MAX_SIZE, reader.size());
    for (;;) {
        UINT8 code = 0;
        if (at >= end || !reader.read(at, code))
            return false;
        table.coveredSize = (UINT32)(at - offset);
        at++;
        if (code == 0xFF)
            break;
        HP_COPY_PLACE entry = { 0, (code & 0x10) != 0, (UINT8)(code & 0x0F) };
        UINT8 distance8 = 0;
        UINT16 distance16 = 0;
        switch (code >> 5) {
            case 0: // The distance is in the code, and the difference is the first one
                distance = entry.index;
                entry.index = 0;
                break;
            case 1:
                if (!reader.read(at, distance8))
                    return false;
                distance = distance8;
                at += sizeof(distance8);
                break;
            case 2:
                if (!reader.read(at, distance16))
                    return false;
                distance = distance16;
                at += sizeof(distance16);
                break;
            case 3:
                if (!reader.read(at, distance))
                    return false;
                at += sizeof(distance);
                break;
            case 4:  break; // The distance is the one of the place before
            default: return false;
        }
        place += distance;
        if (entry.index >= (entry.twoBytes ? wordCount : byteCount) || place >= HP_COPY_MAX_SIZE)
            return false;
        entry.offset = (UINT32)place;
        table.places.push_back(entry);
        if (!unused.empty())
            unused.erase(std::make_pair(entry.twoBytes, entry.index));
    }
    if (table.places.size() < HP_COPY_TABLE_MIN_PLACES || place < HP_COPY_MIN_SIZE || !unused.empty())
        return false;

    // The copy ends with the page of its last place
    const UINT64 copyEnd = place + (table.places.back().twoBytes ? 2 : 1);
    table.copySize = (UINT32)((copyEnd + HP_COPY_PAGE_SIZE - 1) / HP_COPY_PAGE_SIZE * HP_COPY_PAGE_SIZE);
    table.size = (UINT32)(at - offset);
    return true;
}

UINT32 hpCopyTableSize(const UByteArray & data, const UINT32 offset, UINT32 & coveredSize)
{
    HP_COPY_TABLE table;
    const bool valid = readHpCopyTable(ByteReader(data), offset, table);
    coveredSize = table.coveredSize;
    return valid ? table.size : 0;
}

static UINT32 hpCopyTableSize(const ByteReader & reader, const UINT32 offset)
{
    HP_COPY_TABLE table;
    return readHpCopyTable(reader, offset, table) ? table.size : 0;
}

static void describeHpCopyTable(const UByteArray & data, VENDOR_DATA_INFO & item)
{
    HP_COPY_TABLE table;
    (void)readHpCopyTable(ByteReader(data), 0, table);
    item.type = Types::VendorData;
    item.subtype = Subtypes::HpVendorData;
    item.name = UString("HP copy difference table");
    item.info = usprintf("Copy size: %Xh (%u)\nPlace count: %u\n", table.copySize, table.copySize,
                         (UINT32)table.places.size());
    for (size_t i = 0; i < table.bytes.size(); i++)
        item.info += usprintf("%s%02Xh", i == 0 ? "One-byte differences: " : ", ", table.bytes[i]);
    for (size_t i = 0; i < table.words.size(); i++)
        item.info += usprintf("%s%04Xh", i == 0 ? "\nTwo-byte differences: " : ", ", table.words[i]);
    item.info += UString("\n");
    item.check = HpCopyCheck;
}

// A kind of vendor data: the value it is known by and the offset of that value in it, how its size is found, and
// what the item shows
UINT32 fujitsuPackedSize(const ByteReader & reader, const UINT32 offset)
{
    FUJITSU_PACKED_HEADER header;
    if (!reader.read(offset, header)
        || !isFujitsuPieceCount(header.PieceCount)
        || ((UINT64)header.UnpackedSize + FUJITSU_PACKED_PIECE_SIZE - 1) / FUJITSU_PACKED_PIECE_SIZE
            != header.PieceCount)
        return 0;
    UINT64 pieceOffset = (UINT64)offset + sizeof(header);
    UINT32 sizeLeft = header.UnpackedSize;
    while (sizeLeft > 0) {
        FUJITSU_PACKED_PIECE piece;
        if (!reader.read(pieceOffset, piece)
            || piece.UnpackedSize != std::min(sizeLeft, (UINT32)FUJITSU_PACKED_PIECE_SIZE)
            || piece.Stream.OrigSize != piece.UnpackedSize
            || (UINT64)piece.Stream.CompSize + sizeof(piece.Stream) != piece.StreamSize)
            return 0;
        pieceOffset += sizeof(piece) - sizeof(piece.Stream) + (UINT64)piece.StreamSize;
        sizeLeft -= piece.UnpackedSize;
    }
    return pieceOffset == (UINT64)offset + header.Size && reader.fits(offset, header.Size) ? header.Size : 0;
}

static void describeFujitsuPacked(const UByteArray & data, VENDOR_DATA_INFO & item)
{
    FUJITSU_PACKED_HEADER header;
    (void)ByteReader(data).read(0, header);
    item.type = Types::VendorData;
    item.subtype = Subtypes::FujitsuVendorData;
    item.name = UString("Fujitsu packed data");
    item.headerSize = sizeof(header);
    item.info = usprintf("Number of pieces: %u\nUnpacked size: %Xh (%u)", header.PieceCount, header.UnpackedSize,
                         header.UnpackedSize);
    item.contents = FujitsuPackedContents;
}

// Unpacks the pieces of Fujitsu's packed data, whose sizes are checked already. Returns no data when one fails
static UByteArray unpackFujitsuPieces(const UByteArray & data)
{
    const ByteReader reader(data);
    UByteArray unpacked;
    FUJITSU_PACKED_PIECE piece;
    UINT64 offset = sizeof(FUJITSU_PACKED_HEADER);
    while (reader.read(offset, piece)) {
        offset += sizeof(piece) - sizeof(piece.Stream);
        UINT8 algorithm = COMPRESSION_ALGORITHM_UNKNOWN;
        UINT32 dictionarySize = 0;
        UByteArray tiano;
        UByteArray efi;
        if (decompress(data.mid((int)offset, (int)piece.StreamSize), EFI_STANDARD_COMPRESSION, algorithm,
                       dictionarySize, tiano, efi)
            != U_SUCCESS)
            return UByteArray();
        unpacked += algorithm == COMPRESSION_ALGORITHM_UNDECIDED ? efi : tiano;
        offset += piece.StreamSize;
    }
    return unpacked;
}

// Whether one more block may be unpacked, with a message at the first one that may not
bool FfsParser::canUnpackVendorData(const UModelIndex & index)
{
    if (unpackedBlocks == MAX_UNPACKED_VENDOR_DATA)
        msgWarning(RawAreaMessages::TooMuchPackedData,
                   UString("Too many blocks of packed vendor data, the rest isn't searched"), index);
    return unpackedBlocks++ < MAX_UNPACKED_VENDOR_DATA;
}

static void setUnpackedData(TreeModel* model, const UModelIndex & index, const UByteArray & unpacked)
{
    model->setUncompressedData(index, unpacked);
    model->setCompressed(index, true);
}

// The packed sections of the files in HP's boot block backup hold areas of the flash instead of more sections.
// Returns whether the section is such a one
bool FfsParser::parseHpBootBlockSection(const UModelIndex & index)
{
    const UModelIndex block = model->parent(model->parent(index));
    if (!block.isValid()
        || model->type(block) != Types::VendorData
        || model->subtype(block) != Subtypes::HpVendorData)
        return false;
    if (!canUnpackVendorData(index))
        return true;
    // One of the files holds the end of the flash, on AMD platforms with the directories of the PSP in it
    UModelIndex imageIndex;
    if (model->header(model->parent(index)).left(sizeof(EFI_GUID)) != HP_BOOT_BLOCK_BIOS_FILE_GUID
        || parseNestedImage(NestedAmdFlashEnd, model->wholeBody(index), model->headerSize(index), index,
                            imageIndex)
            != U_SUCCESS)
        parseUnpackedVendorData(index);
    return true;
}

// Searches the unpacked data of an item. It is a padding below the item if nothing in it is known
void FfsParser::parseUnpackedVendorData(const UModelIndex & index)
{
    parseRawArea(index);
    if (model->rowCount(index) == 0)
        addPadding(model, model->headerSize(index), model->uncompressedData(index), index);
}

static bool isPeImage(const UByteArray & data)
{
    const ByteReader reader(data);
    EFI_IMAGE_DOS_HEADER dosHeader;
    EFI_IMAGE_PE_HEADER peHeader;
    return reader.read(0, dosHeader)
        && dosHeader.e_magic == EFI_IMAGE_DOS_SIGNATURE
        && reader.read(dosHeader.e_lfanew, peHeader)
        && peHeader.Signature == EFI_IMAGE_PE_SIGNATURE;
}

// Unpacks Fujitsu's packed data and searches it like other raw data, unless the whole of it is a PE32 image
void FfsParser::parseFujitsuPacked(const UByteArray & data, const UModelIndex & index)
{
    if (!canUnpackVendorData(index))
        return;
    const UByteArray unpacked = unpackFujitsuPieces(data);
    if (unpacked.isEmpty()) {
        msgError(FujitsuMessages::UnpackFailed, UString("Fujitsu packed data can't be unpacked"), index);
        return;
    }
    setUnpackedData(model, index, unpacked);
    const UByteArray signature(FUJITSU_FLASH_SETTINGS, sizeof(FUJITSU_FLASH_SETTINGS) - 1);
    if (unpacked.mid(8, signature.size()) == signature)
        model->addInfo(index, UString("Contents: Insyde flash tool settings\n"), false);
    if (isPeImage(unpacked))
        parseExecutableImage(addExecutableImage(unpacked, model->headerSize(index), index));
    else
        parseUnpackedVendorData(index);
}

// Parses the files or the packed volumes of HP's boot block backup. What follows them is blank
void FfsParser::parseHpBootBlock(const UByteArray & data, const UModelIndex & index)
{
    UINT32 offset = sizeof(HP_BOOT_BLOCK_HEADER);
    if (isHpBootBlockLzma(ByteReader(data), offset)) {
        UINT8 algorithm = COMPRESSION_ALGORITHM_UNKNOWN;
        UINT32 dictionarySize = 0;
        UByteArray unpacked;
        UByteArray efiUnpacked;
        if (!canUnpackVendorData(index))
            return;
        if (decompress(data.mid(offset), EFI_CUSTOMIZED_COMPRESSION, algorithm, dictionarySize, unpacked,
                       efiUnpacked)
                != U_SUCCESS
            || unpacked.isEmpty()) {
            msgError(HpMessages::BootBlockUnpackFailed, UString("HP boot block backup can't be unpacked"), index);
            return;
        }
        model->addInfoLine(index, UString("Compression algorithm: ") + compressionTypeToUString(algorithm));
        setUnpackedData(model, index, unpacked);
        parseUnpackedVendorData(index);
        return;
    }

    EFI_FFS_FILE_HEADER fileHeader;
    while (readValidFileHeader(ByteReader(data), offset, fileHeader)) {
        const UByteArray file = data.mid(offset, uint24ToUint32(fileHeader.Size));
        UModelIndex fileIndex;
        if (parseFileHeader(file, offset, index, fileIndex) == U_SUCCESS)
            (void)parseFileBody(fileIndex);
        else
            addPadding(model, offset, file, index);
        offset += (UINT32)file.size();
    }
    if (offset != sizeof(HP_BOOT_BLOCK_HEADER) && offset < (UINT32)data.size())
        addPadding(model, offset, data.mid(offset), index);
}

struct VendorDataLayout {
    UINT32 value;
    UINT32 valueOffset;
    UINT32 (*size)(const ByteReader & reader, const UINT32 offset);
    void (*describe)(const UByteArray & data, VENDOR_DATA_INFO & item);
};

static const VendorDataLayout vendorDataLayouts[] = {
    { INSYDE_VERSION_TABLE_SIGNATURE, 0, insydeVersionTableSize, describeInsydeVersionTable },
    { INSYDE_DMI_STORE_SIGNATURE, 0, insydeDmiStoreSize, describeInsydeDmiStore },
    { LENOVO_VPD_SIGNATURE, 0, lenovoVpdSize, describeLenovoVpd },
    { LENOVO_FLASH_MAP_SIGNATURE, 0, lenovoFlashMapSize, describeLenovoFlashMap },
    { LENOVO_AREA_TABLE_SIGNATURE, 0, lenovoAreaTableSize, describeLenovoAreaTable },
    { AMI_ROM_LAYOUT_SIGNATURE, 0, amiRomLayoutSize, describeAmiRomLayout },
    { ASUS_BACKUP_SIGNATURE, 0, asusBackupSize, describeAsusBackup },
    { INSYDE_SOFTWARE_LIST_SIGNATURE, 0, insydeSoftwareListSize, describeInsydeSoftwareList },
    { INSYDE_HS2_SIGNATURE, 0, insydeHs2Size, describeInsydeHs2 },
    { INSYDE_HCS_SIGNATURE, 0, insydeHcsSize, describeInsydeHcs },
    { INSYDE_HSS_SIGNATURE, 0, insydeHssSize, describeInsydeHss },
    { INSYDE_FILE_SIGNATURE, 0, insydeFileSize, describeInsydeFile },
    { HP_VERSION_SIGNATURE, 0, hpVersionBlockSize, describeHpVersionBlock },
    { HP_BOOT_BLOCK_VALUE, 0, hpBootBlockSize, describeHpBootBlock },
    { HP_BOOT_BLOCK_VALUE2, 0, hpBootBlockSize, describeHpBootBlock },
    { HP_SIGNATURE_PAGE_VALUE, 0, hpSignaturePageSize, describeHpSignaturePage },
    { HP_FLASH_LOG_VALUE, 0, hpFlashLogSize, describeHpFlashLog },
    { SONY_PICTURE_SIGNATURE, 0, sonyPictureSize, describeSonyPicture },
    { HP_COPY_TABLE_VALUE, 0, hpCopyTableSize, describeHpCopyTable },
    { DELL_HASH_TABLE_SIGNATURE, DELL_SIGNATURE_SIZE, dellHashTableSize, describeDellHashTable },
    { DELL_HASH_TABLE_SIGNATURE, 0, dellEmptyHashTableSize, describeDellEmptyHashTable },
    { DELL_SIST_SIGNATURE, DELL_SIGNATURE_SIZE, dellSistSize, describeDellSist },
    { DELL_RECORD_TABLE_GUID_VALUE, DELL_RECORD_TABLE_GUID_OFFSET, dellRecordTableSize, describeDellRecordTable },
    { FUJITSU_PACKED_VALUE, 0, fujitsuPackedSize, describeFujitsuPacked },
};

// Whether the block that starts at the offset has the layout, and its size then
static bool hasVendorDataLayout(const ByteReader & reader, const UINT32 offset, const VendorDataLayout & layout,
                                UINT32 & size)
{
    UINT32 value = 0;
    if (!reader.read((UINT64)offset + layout.valueOffset, value))
        return false;
    if (isHpCopyTableValue(value))
        value = HP_COPY_TABLE_VALUE;
    else if (isFujitsuPieceCount(value))
        value = FUJITSU_PACKED_VALUE;
    if (value != layout.value)
        return false;
    size = layout.size(reader, offset);
    return size != 0 && reader.fits(offset, size);
}

// The layout of the vendor data that starts at the offset, or NULL
static const VendorDataLayout* vendorDataLayout(const ByteReader & reader, const UINT32 offset, UINT32 & size)
{
    for (size_t i = 0; i < sizeof(vendorDataLayouts) / sizeof(vendorDataLayouts[0]); i++) {
        if (hasVendorDataLayout(reader, offset, vendorDataLayouts[i], size))
            return &vendorDataLayouts[i];
    }
    return NULL;
}

UINT32 vendorDataSize(const UByteArray & data, const UINT32 offset)
{
    UINT32 size = 0;
    return vendorDataLayout(ByteReader(data), offset, size) ? size : 0;
}

UINT32 findVendorData(const UByteArray & data, const UINT32 searchStart, const UINT32 valueOffset,
                      UINT32 & blockOffset)
{
    const ByteReader reader(data);
    for (size_t i = 0; i < sizeof(vendorDataLayouts) / sizeof(vendorDataLayouts[0]); i++) {
        const VendorDataLayout & layout = vendorDataLayouts[i];
        UINT32 size = 0;
        if (valueOffset - searchStart >= layout.valueOffset
            && hasVendorDataLayout(reader, valueOffset - layout.valueOffset, layout, size)) {
            blockOffset = valueOffset - layout.valueOffset;
            return size;
        }
    }
    return 0;
}

// The number of pictures in a pack that ends with the last one, or 0 if it isn't one
static UINT16 msiPictureCount(const ByteReader & reader)
{
    UINT16 count = 0;
    UINT64 offset = MSI_DATA_SIGNATURE_SIZE;
    if (!reader.read(offset, count))
        return 0;
    offset += sizeof(count);
    for (UINT32 i = 1; i <= count; i++) {
        MSI_PICTURE_HEADER header;
        if (!reader.read(offset, header) || header.Number != i)
            return 0;
        offset += sizeof(header) + (UINT64)header.Size;
    }
    return offset == reader.size() ? count : 0;
}

bool isMsiData(const UByteArray & body, UString & text, UString & info)
{
    const ByteReader reader(body);
    if (!reader.fits(0, MSI_DATA_SIGNATURE_SIZE)
        || memcmp(body.constData(), MSI_DATA_SIGNATURE, MSI_DATA_SIGNATURE_SIZE) != 0)
        return false;
    const UINT16 count = msiPictureCount(reader);
    if (count != 0) {
        text = UString("MSI picture pack");
        info = usprintf("Pictures: %u", count);
        return true;
    }
    char name[MSI_BOARD_NAME_SIZE];
    if (!reader.read(MSI_BOARD_NAME_OFFSET, name)
        || memcmp(name, MSI_BOARD_NAME_START, MSI_BOARD_NAME_START_SIZE) != 0)
        return false;
    text = UString("MSI board data");
    info = UString("Board: ") + fieldText(name, sizeof(name));
    return true;
}

USTATUS FfsParser::parseVendorData(const UByteArray & data, const UINT32 localOffset, const UModelIndex & parent)
{
    UINT32 size = 0;
    const VendorDataLayout* layout = vendorDataLayout(ByteReader(data), 0, size);
    if (!layout)
        return U_INVALID_PARAMETER;
    VENDOR_DATA_INFO item = VENDOR_DATA_INFO();
    layout->describe(data, item);
    const ItemFixedState fixed = fixedStateInRawArea(model, parent);
    const UModelIndex index =
        model->addItem(localOffset, item.type, item.subtype, item.name, item.text, item.info,
                       data.left(item.headerSize), data.mid(item.headerSize), UByteArray(), fixed, parent);
    UINT32 end = item.headerSize;
    for (size_t i = 0; i < item.entries.size(); i++) {
        const VENDOR_DATA_ENTRY & entry = item.entries[i];
        if (end < entry.offset)
            addPadding(model, end, data.mid(end, entry.offset - end), index);
        const UByteArray bytes = data.mid(entry.offset, entry.size);
        if (entry.dataSubtype != 0)
            model->addItem(entry.offset, Types::VendorData, entry.dataSubtype, entry.name, UString(), entry.info,
                           UByteArray(), bytes, UByteArray(), fixed, index);
        else
            model->addItem(entry.offset, Types::DirectoryTableEntry, item.subtype, entry.name, UString(),
                           entry.info, bytes, UByteArray(), UByteArray(), fixed, index);
        end = entry.offset + entry.size;
    }
    if (!item.entries.empty() && end < (UINT32)data.size())
        addPadding(model, end, data.mid(end), index);
    if (!item.unpacked.isEmpty()) {
        setUnpackedData(model, index, item.unpacked);
        if (canUnpackVendorData(index))
            parseUnpackedVendorData(index);
    }
    switch (item.contents) {
        case RawAreaContents:       parseRawArea(index); break;
        case FujitsuPackedContents: parseFujitsuPacked(data, index); break;
        case HpBootBlockContents:   parseHpBootBlock(data, index); break;
        case InsydeDmiContents:     parseInsydeDmiStore(data, index); break;
    }
    if (item.check != NoVendorDataCheck && model->inImage(index) && vendorChecks.size() < MAX_CHECKED_VENDOR_DATA)
        vendorChecks.push_back(std::make_pair(index, item.check));
    if (!item.error.text.isEmpty())
        msgError(item.error.number, item.name + UString(" ") + item.error.text, index);
    return U_SUCCESS;
}

// The places the start of the flash can have, as offsets in the opened image. An Intel image has it at its start.
// Other images are the end of a flash or of its BIOS region, so the flash or one of the ranges ends with them. A
// table can have ranges for flashes of two sizes. Returns whether the place is certain
static bool dellFlashStarts(const TreeModel* model, const UModelIndex & table, const UINT32 imageSize,
                            const std::vector<DELL_HASH_RECORD> & records, std::vector<INT64> & starts)
{
    for (UModelIndex parent = model->parent(table); parent.isValid(); parent = model->parent(parent)) {
        if (model->type(parent) == Types::Image && model->subtype(parent) == Subtypes::IntelImage) {
            starts.push_back(model->base(parent));
            return true;
        }
    }
    std::vector<UINT64> ends;
    for (size_t i = 0; i < records.size(); i++) {
        if (isDellBiosRange(records[i]))
            ends.push_back(records[i].FlashOffset + (UINT64)records[i].PageCount * DELL_PAGE_SIZE);
    }
    if (ends.empty())
        return false;
    std::sort(ends.rbegin(), ends.rend());
    ends.push_back((ends[0] + DELL_FLASH_SIZE_STEP - 1) / DELL_FLASH_SIZE_STEP * DELL_FLASH_SIZE_STEP);
    const UINT32 imageEnd = imageSize / DELL_PAGE_SIZE * DELL_PAGE_SIZE;
    for (size_t i = 0; i < ends.size(); i++) {
        const INT64 start = (INT64)imageEnd - (INT64)ends[i];
        if (std::find(starts.begin(), starts.end(), start) == starts.end())
            starts.push_back(start);
    }
    return false;
}

void FfsParser::checkDellSignature(const UModelIndex & item)
{
    const UByteArray bytes = model->header(item) + model->body(item);
    const bool valid = isDellSignatureValid(bytes, dellPublicKey);
    const UString result = usprintf("Signature: %s\n", valid ? "valid" : "invalid");
    model->addInfoLine(item, result);
    securityInfo += model->name(item)
        + usprintf(" found at base %Xh\nECDSA signature:", model->base(item))
        + hexBytes(std::string(bytes.constData(), DELL_SIGNATURE_SIZE), true)
        + UString("\n")
        + result;
    if (!valid)
        msgError(DellMessages::SignatureInvalid,
                 UString("Signature of the ") + model->name(item) + UString(" is invalid"), item);
}

// Compares a range with its hash. Returns the result, or 0 when the image doesn't hold the range
static UINT8 dellRangeResult(const UByteArray & image, const INT64 flashStart, const DELL_HASH_RECORD & record,
                             UINT64 & sizeLeft)
{
    const INT64 offset = flashStart + record.FlashOffset;
    const UINT64 size = dellHashedSize(record);
    if (size == 0 || offset < 0 || (UINT64)offset + size > (UINT64)image.size() || size > sizeLeft)
        return 0;
    sizeLeft -= size;
    UINT8 hash[SHA256_HASH_SIZE];
    sha256(image.constData() + offset, (size_t)size, hash);
    return memcmp(hash, record.Hash, sizeof(hash)) == 0 ? IntegrityResults::Valid : IntegrityResults::Invalid;
}

static DELL_PAGE_ECC dellPageEcc(const UByteArray & data)
{
    UINT8 page[DELL_PAGE_SIZE] = { };
    memcpy(page, data.constData(), std::min((size_t)data.size(), sizeof(page)));
    DELL_PAGE_ECC ecc = { };
    for (UINT32 i = 0; i < DELL_PAGE_SIZE; i += DELL_ECC_BLOCK_SIZE) {
        UINT8 bits = 0;
        for (UINT32 j = 0; j < DELL_ECC_BLOCK_SIZE; j++) {
            const UINT8 byte = page[i + j];
            ecc.BlockXor[j] ^= byte;
            ecc.Sum += (UINT32)byte << j % 4 * 8;
            bits ^= byte;
        }
        bits ^= bits >> 4;
        bits ^= bits >> 2;
        bits ^= bits >> 1;
        const UINT32 block = i / DELL_ECC_BLOCK_SIZE;
        ecc.Parity[block / 8] |= (bits & 1) << block % 8;
    }
    return ecc;
}

// Which pages of a range with a wrong hash differ from the ones the table was made for. Says nothing when the
// range is a single page, or when the table doesn't hold the entries of all pages
static UString dellChangedPages(const UByteArray & table, const UByteArray & image, const INT64 flashStart,
                                const DELL_HASH_RECORD & record)
{
    const ByteReader reader(table);
    DELL_HASH_TABLE_HEADER header;
    if (record.PageCount == 1 || !reader.read(DELL_SIGNATURE_SIZE, header))
        return UString();
    const UByteArray range = image.mid((UINT32)(flashStart + record.FlashOffset), dellHashedSize(record));
    UINT32 changed = 0;
    UINT32 first = 0;
    for (UINT32 i = 0; i < record.PageCount; i++) {
        DELL_PAGE_ECC ecc;
        const UINT64 entry = (UINT64)record.FirstPage + i;
        if (!reader.read(DELL_SIGNATURE_SIZE + header.EccOffset + entry * sizeof(ecc), ecc))
            return UString();
        const DELL_PAGE_ECC found = dellPageEcc(range.mid(i * DELL_PAGE_SIZE, DELL_PAGE_SIZE));
        if (memcmp(&found, &ecc, sizeof(ecc)) == 0)
            continue;
        if (changed++ == 0)
            first = record.FlashOffset + i * DELL_PAGE_SIZE;
    }
    return usprintf("Pages that differ: %u of %u", changed, record.PageCount)
        + (changed == 0 ? UString() : usprintf(", first at %Xh", first))
        + UString("\n");
}

// The ranges of the ME are the header of its region, its partition table and its boot partition, and the table was
// made for one version of them. An image can have another one, so a wrong hash is only a warning for these ranges
void FfsParser::checkDellHashTable(const UModelIndex & index, const UModelIndex & item, UINT64 & sizeLeft)
{
    const UByteArray bytes = model->header(item) + model->body(item);
    const std::vector<DELL_HASH_RECORD> records = dellHashRecords(ByteReader(bytes));
    std::vector<INT64> starts;
    const bool certain = dellFlashStarts(model, item, (UINT32)openedImage.size(), records, starts);

    // The right place is the one where most hashes of BIOS ranges match
    std::vector<UINT8> results(records.size(), 0);
    INT64 flashStart = 0;
    size_t mostValid = 0;
    for (size_t j = 0; j < starts.size(); j++) {
        std::vector<UINT8> found(records.size(), 0);
        size_t valid = 0;
        size_t invalid = 0;
        for (size_t k = 0; k < records.size(); k++) {
            if (!isDellBiosRange(records[k]))
                continue;
            found[k] = dellRangeResult(openedImage, starts[j], records[k], sizeLeft);
            valid += found[k] == IntegrityResults::Valid;
            invalid += found[k] == IntegrityResults::Invalid;
        }
        if (j == 0 || valid > mostValid) {
            results = found;
            flashStart = starts[j];
            mostValid = valid;
        }
        if (valid != 0 && invalid == 0)
            break;
    }
    // Without a match nothing tells if the image lies there
    const bool placed = certain || mostValid != 0;
    for (size_t j = 0; j < records.size(); j++) {
        if (!placed)
            results[j] = 0;
        else if (!isDellBiosRange(records[j]))
            results[j] = dellRangeResult(openedImage, flashStart, records[j], sizeLeft);
    }

    checkDellSignature(item);
    bool checked = false;
    bool failed = false;
    for (size_t j = 0; j < records.size(); j++) {
        const DELL_HASH_RECORD & record = records[j];
        const bool isBiosRange = isDellBiosRange(record);
        const bool valid = results[j] == IntegrityResults::Valid;
        const bool invalid = results[j] == IntegrityResults::Invalid;
        // A table can name the same ranges at their places in flashes of two sizes
        bool otherPlace = false;
        for (size_t k = 0; k < records.size() && invalid; k++)
            otherPlace = otherPlace
                || (results[k] == IntegrityResults::Valid
                    && memcmp(records[k].Hash, record.Hash, sizeof(record.Hash)) == 0);

        UString result("valid");
        if (!placed)
            result = UString("not verified, no range fits the image");
        else if (dellHashedSize(record) == 0)
            result = UString("not verified, the size of the hashed data isn't known");
        else if (otherPlace)
            result = UString("not verified, the data belongs to another entry");
        else if (invalid)
            result = UString(isBiosRange ? "invalid" : "invalid, the image has other ME data");
        else if (!valid)
            result = UString("not verified, the image doesn't hold the range");
        result = UString("Hash: ") + result + UString("\n");
        if (invalid && !otherPlace)
            result += dellChangedPages(bytes, openedImage, flashStart, record);
        const UModelIndex entry = model->index((int)j, 0, item);
        model->addInfoLine(entry, result);

        securityInfo +=
            usprintf("Flash offset: %08Xh Size: %Xh", record.FlashOffset, record.PageCount * DELL_PAGE_SIZE);
        if (!isBiosRange)
            securityInfo += usprintf(" ME version: %u.%u.%u.%u", record.MeVersion[0], record.MeVersion[1],
                                     record.MeVersion[2], record.MeVersion[3]);
        securityInfo += UString("\nSHA-256 hash: ")
            + hexBytes(std::string(reinterpret_cast<const char*>(record.Hash), sizeof(record.Hash)), false)
            + UString("\n")
            + result;
        if (invalid && !otherPlace && !isBiosRange)
            msgWarning(DellMessages::MeRangeHashInvalid,
                       usprintf("ME range at flash offset %Xh in the Dell hash table has an invalid hash",
                                record.FlashOffset),
                       entry);
        if (!valid && (!invalid || otherPlace || !isBiosRange))
            continue;

        checked = checked || isBiosRange;
        PROTECTED_RANGE range = { };
        range.Offset = (UINT32)(flashStart + record.FlashOffset);
        range.Size = dellHashedSize(record);
        range.AlgorithmId = TCG_HASH_ALGORITHM_ID_SHA256;
        range.Type = PROTECTED_RANGE_VENDOR_HASH_DELL;
        range.Source = item;
        addIntegrity(item, IntegrityMechanisms::DellRanges, range.AlgorithmId, results[j], ++integrityGroups,
                     range.Offset, range.Size);
        markProtectedRange(index, range);
        if (invalid) {
            failed = true;
            msgError(DellMessages::RangeHashInvalid,
                     usprintf("Range at flash offset %Xh in the Dell hash table has an invalid hash",
                              record.FlashOffset),
                     entry);
        }
    }
    const UString result = UString("BIOS ranges: ")
        + UString(!checked     ? "not verified, no range fits the image"
                      : failed ? "invalid"
                               : "valid");
    model->addInfoLine(item, result);
    securityInfo += result + UString("\n\n");
}

// Whether the second copy has the difference of the place. The copies lie in the image
static bool hasHpDifference(const UByteArray & image, const HP_COPY_TABLE & table, const HP_COPY_PLACE & place,
                            const UINT64 first, const UINT64 distance)
{
    const ByteReader reader(image);
    const UINT64 offset = first + place.offset;
    if (place.twoBytes) {
        UINT16 a = 0;
        UINT16 b = 0;
        return reader.read(offset, a)
            && reader.read(offset + distance, b)
            && (UINT16)(b - a) == table.words[place.index];
    }
    UINT8 a = 0;
    UINT8 b = 0;
    return reader.read(offset, a)
        && reader.read(offset + distance, b)
        && (UINT8)(b - a) == table.bytes[place.index];
}

// The volumes don't tell where the copies are. Addresses in the second differ by its distance from the first, so
// one of the differences is that distance without its low bits. The start is the page from which most of some
// places spread over the table have their difference, and at least half of them
static bool findHpCopies(const UByteArray & image, const HP_COPY_TABLE & table, UINT32 & first, UINT32 & distance)
{
    std::vector<HP_COPY_PLACE> samples;
    const size_t step = std::max((size_t)1, table.places.size() / HP_COPY_SAMPLES);
    for (size_t i = 0; i < table.places.size() && samples.size() < HP_COPY_SAMPLES; i += step)
        samples.push_back(table.places[i]);
    std::set<UINT32> distances;
    for (size_t i = 0; i < table.bytes.size(); i++)
        distances.insert((UINT32)table.bytes[i] << 16);
    for (size_t i = 0; i < table.words.size(); i++)
        distances.insert((UINT32)table.words[i] << 8);

    size_t most = HP_COPY_SAMPLES / 2 - 1;
    for (std::set<UINT32>::const_iterator it = distances.begin(); it != distances.end(); ++it) {
        if (*it < table.copySize || *it % HP_COPY_PAGE_SIZE != 0)
            continue;
        const UINT64 size = (UINT64)*it + table.copySize;
        for (UINT64 start = 0; start + size <= (UINT64)image.size(); start += HP_COPY_PAGE_SIZE) {
            // A few of them rule out most starts
            bool any = false;
            for (size_t i = 0; i < samples.size() && !any; i += 8)
                any = hasHpDifference(image, table, samples[i], start, *it);
            size_t right = 0;
            for (size_t i = 0; i < samples.size() && any; i++)
                right += hasHpDifference(image, table, samples[i], start, *it) ? 1 : 0;
            if (right > most) {
                most = right;
                first = (UINT32)start;
                distance = *it;
            }
        }
    }
    return most >= HP_COPY_SAMPLES / 2;
}

// Old firmware reads some codes of its own table wrongly, so copies that differ are no sign of damage and give no
// message
void FfsParser::checkHpCopies(const UModelIndex & item, UINT64 & sizeLeft)
{
    HP_COPY_TABLE table;
    const UByteArray bytes = model->body(item);
    (void)readHpCopyTable(ByteReader(bytes), 0, table);
    UINT32 first = 0;
    UINT32 distance = 0;
    if (table.copySize > sizeLeft || !findHpCopies(openedImage, table, first, distance)) {
        model->addInfoLine(item, UString("Copies: not compared, the two copies weren't found"));
        return;
    }
    sizeLeft -= table.copySize;

    const char* copy = openedImage.constData() + first;
    std::vector<UINT8> expected(copy, copy + table.copySize);
    for (size_t i = 0; i < table.places.size(); i++) {
        const HP_COPY_PLACE & place = table.places[i];
        if (!place.twoBytes) {
            expected[place.offset] = (UINT8)(expected[place.offset] + table.bytes[place.index]);
            continue;
        }
        const UINT32 value =
            expected[place.offset] + expected[place.offset + 1] * 0x100UL + table.words[place.index];
        expected[place.offset] = (UINT8)value;
        expected[place.offset + 1] = (UINT8)(value >> 8);
    }
    UINT32 differing = 0;
    UINT32 firstDiffering = 0;
    for (UINT32 i = 0; i < table.copySize; i++) {
        if (expected[i] != (UINT8)copy[distance + i] && differing++ == 0)
            firstDiffering = first + i;
    }
    model->addInfoLine(item,
                       differing == 0
                           ? UString("Copies match: yes")
                           : usprintf("Copies match: no, %u %s, first at %Xh", differing,
                                      differing == 1 ? "byte differs" : "bytes differ", firstDiffering));
}

// Checks the hash of the ME recovery capsule, which stands in a file next to it
void FfsParser::checkInsydeFileHash(const UModelIndex & item, UINT64 & sizeLeft)
{
    const UModelIndex parent = model->parent(item);
    for (int i = 0; i < model->rowCount(parent); i++) {
        const UModelIndex capsule = model->index(i, 0, parent);
        if (model->type(capsule) != Types::VendorData
            || model->subtype(capsule) != Subtypes::InsydeVendorData
            || model->text(capsule) != UString(INSYDE_ME_CAPSULE_FILE)
            || model->bodySize(capsule) > sizeLeft)
            continue;
        const UByteArray data = model->body(capsule);
        sizeLeft -= (UINT64)data.size();
        UINT8 hash[SHA256_HASH_SIZE];
        sha256(data.constData(), (size_t)data.size(), hash);
        const bool valid = memcmp(hash, model->body(item).constData(), sizeof(hash)) == 0;
        model->addInfoLine(item, UString("Capsule hash: ") + UString(valid ? "valid" : "invalid"));
        if (!valid)
            msgError(InsydeMessages::MeRecoveryHashInvalid, UString("Hash of the ME recovery capsule is invalid"),
                     item);
        return;
    }
    model->addInfoLine(item, UString("Capsule hash: not verified, the file wasn't found"));
}

// The hash that one of HP's signatures holds, or nothing if no key of the image opens it. A signature is
// little-endian and a key big-endian, and crafted images can repeat the GUID of the key's file everywhere
UByteArray FfsParser::openHpSignature(const std::string & signature, UString & keyPlace) const
{
    const std::string value(signature.rbegin(), signature.rend());
    int file = openedImage.indexOf(HP_PUBLIC_KEY_FILE_GUID);
    for (size_t i = 0; file >= 0 && i < MAX_HP_KEY_FILES; i++) {
        const UByteArray key = openedImage.mid(file + sizeof(EFI_FFS_FILE_HEADER), (int)signature.size());
        UINT8 hash[SHA256_HASH_SIZE];
        if (rsa_signed_sha256(reinterpret_cast<const UINT8*>(key.constData()), (UINT32)key.size(),
                              HP_SIGNATURE_EXPONENT, reinterpret_cast<const UINT8*>(value.data()),
                              (UINT32)value.size(), hash)
            == RSA_SIGNATURE_VALID) {
            keyPlace = usprintf("Public key: in the file at base %Xh\n", file);
            return UByteArray(reinterpret_cast<const char*>(hash), sizeof(hash));
        }
        file = openedImage.indexOf(HP_PUBLIC_KEY_FILE_GUID, file + 1);
    }
    return UByteArray();
}

// The volumes of the flash with their hashes, without the ones inside of volumes or unpacked data
static void hashFlashVolumes(const TreeModel* model, const UByteArray & image, const UModelIndex & index,
                             std::vector<std::pair<UModelIndex, UByteArray>> & volumes)
{
    for (int i = 0; i < model->rowCount(index); i++) {
        const UModelIndex child = model->index(i, 0, index);
        if (!model->inImage(child))
            continue;
        if (model->type(child) != Types::Volume) {
            hashFlashVolumes(model, image, child, volumes);
            continue;
        }
        const UByteArray data = image.mid(model->base(child), model->fullSize(child));
        UINT8 hash[SHA256_HASH_SIZE];
        sha256(data.constData(), (size_t)data.size(), hash);
        volumes.push_back(std::make_pair(child, UByteArray(reinterpret_cast<const char*>(hash), sizeof(hash))));
    }
}

void FfsParser::addHpSignedRange(const UModelIndex & index, const UModelIndex & item, const UINT32 offset,
                                 const UINT32 size, const bool valid)
{
    PROTECTED_RANGE range = { };
    range.Offset = offset;
    range.Size = size;
    range.AlgorithmId = TCG_HASH_ALGORITHM_ID_SHA256;
    range.Type = PROTECTED_RANGE_VENDOR_SIGNED_HP;
    range.Source = item;
    addIntegrity(item, IntegrityMechanisms::HpSignature, range.AlgorithmId,
                 valid ? IntegrityResults::Valid : IntegrityResults::Invalid, ++integrityGroups, offset, size);
    markProtectedRange(index, range);
}

// Looks for the volume that the first signature is the one of, as the page doesn't tell. All volumes are hashed
// once for all pages. What the second signature covers isn't known
void FfsParser::checkHpSignaturePage(const UModelIndex & index, const UModelIndex & item,
                                     std::vector<std::pair<UModelIndex, UByteArray>> & volumes)
{
    const UByteArray bytes = model->body(item);
    HP_SIGNATURE_PAGE_HEADER header;
    HP_SIGNATURE_PAGE_SECOND second;
    if (!ByteReader(bytes).read(0, header))
        return;
    const bool hasSecond = hasSecondHpSignature(ByteReader(bytes), sizeof(header));
    const std::string signature(reinterpret_cast<const char*>(header.Signature), sizeof(header.Signature));
    UString keyPlace;
    const UByteArray hash = openHpSignature(signature, keyPlace);
    securityInfo += usprintf("HP $FVMNSIG page found at base %Xh\n", model->base(item));
    UString result;
    if (hash.isEmpty()) {
        result = UString("Signature 1: not verified, the image doesn't hold the key\n");
    }
    else {
        securityInfo += keyPlace;
        if (volumes.empty())
            hashFlashVolumes(model, openedImage, index, volumes);
        size_t i = 0;
        while (i < volumes.size() && volumes[i].second != hash)
            i++;
        if (i < volumes.size()) {
            const UINT32 offset = model->base(volumes[i].first);
            const UINT32 size = model->fullSize(volumes[i].first);
            result = usprintf("Signature 1: valid\nSigned volume: base %Xh, size %Xh (%u)\n", offset, size, size);
            addHpSignedRange(index, item, offset, size, true);
        }
        else {
            result = UString("Signature 1: invalid, no volume has the signed hash\n");
            msgError(HpMessages::SignaturePageHashUnknown,
                     UString("No volume has the hash that the HP $FVMNSIG page signs"), item);
        }
    }
    securityInfo += UString("RSA signature 1:") + hexBytes(signature, true) + UString("\n");
    if (hasSecond && ByteReader(bytes).read(sizeof(header), second)) {
        result += UString("Signature 2: not verified, the signed data isn't known\n");
        securityInfo += UString("RSA signature 2:")
            + hexBytes(std::string(reinterpret_cast<const char*>(second.Signature), sizeof(second.Signature)),
                       true)
            + UString("\n");
    }
    model->addInfoLine(item, result);
    securityInfo += result + UString("\n");
}

// The signature covers the files of the backup. A block without them has the signature of the boot block itself,
// from the end of the volume that the page in front signs to the end of the flash
void FfsParser::checkHpBootBlock(const UModelIndex & index, const UModelIndex & item, UINT64 & sizeLeft)
{
    const UByteArray header = model->header(item);
    const std::string signature(header.constData() + offsetof(HP_BOOT_BLOCK_HEADER, Signature),
                                sizeof(HP_BOOT_BLOCK_HEADER::Signature));
    if (isZero(reinterpret_cast<const UINT8*>(signature.data()), signature.size())) {
        model->addInfoLine(item, UString("Signature: none\n"));
        return;
    }

    const UModelIndex parent = model->parent(item);
    const UByteArray body = model->body(item);
    UINT32 offset = model->base(item) + model->headerSize(item);
    UINT32 end = offset;
    for (int i = 0; i < model->rowCount(item); i++) {
        const UModelIndex file = model->index(i, 0, item);
        if (model->type(file) == Types::File)
            end = model->base(file) + model->fullSize(file);
    }
    INTEGRITY_RECORD page;
    const bool isBackup = !isBlank(ByteReader(body), 0, (UINT32)body.size());
    if (!isBackup
        && item.row() > 0
        && model->record(model->index(item.row() - 1, 0, parent), page)
        && page.mechanism == IntegrityMechanisms::HpSignature) {
        offset = page.offset + page.size;
        end = std::max(offset, model->base(parent) + model->fullSize(parent));
    }

    UString keyPlace;
    const UByteArray signedHash = openHpSignature(signature, keyPlace);
    securityInfo += model->name(item) + usprintf(" found at base %Xh\n", model->base(item));
    UString result;
    if (signedHash.isEmpty()) {
        result = UString("Signature: not verified, the image doesn't hold the key\n");
    }
    else if (offset == end || end - offset > sizeLeft) {
        result = UString("Signature: not verified, the signed data wasn't found\n");
    }
    else {
        securityInfo += keyPlace;
        const UByteArray data = openedImage.mid(offset, end - offset);
        sizeLeft -= (UINT64)data.size();
        UINT8 hash[SHA256_HASH_SIZE];
        sha256(data.constData(), (size_t)data.size(), hash);
        const bool valid = memcmp(hash, signedHash.constData(), sizeof(hash)) == 0;
        result = usprintf("Signature: %s\nSigned data: base %Xh, size %Xh (%u)\n", valid ? "valid" : "invalid",
                          offset, (UINT32)data.size(), (UINT32)data.size());
        addHpSignedRange(index, item, offset, (UINT32)data.size(), valid);
        if (!valid)
            msgError(HpMessages::BootBlockSignatureInvalid,
                     usprintf("Signature of the HP boot block%s is invalid", isBackup ? " backup" : ""), item);
    }
    model->addInfoLine(item, result);
    securityInfo += UString("RSA signature:") + hexBytes(signature, true) + UString("\n") + result + UString("\n");
}

void FfsParser::checkVendorData(const UModelIndex & index)
{
    UINT64 sizeLeft = (UINT64)openedImage.size() * MAX_VENDOR_CHECK_IMAGE_SIZES;
    std::vector<std::pair<UModelIndex, UByteArray>> volumes; // With their hashes, for HP's signature pages
    for (size_t i = 0; i < vendorChecks.size(); i++) {
        if (vendorChecks[i].second == DellHashCheck)
            checkDellHashTable(index, vendorChecks[i].first, sizeLeft);
        else if (vendorChecks[i].second == DellSistCheck) {
            checkDellSignature(vendorChecks[i].first);
            securityInfo += UString("\n");
        }
        else if (vendorChecks[i].second == InsydeFileHashCheck)
            checkInsydeFileHash(vendorChecks[i].first, sizeLeft);
        else if (vendorChecks[i].second == HpSignaturePageCheck)
            checkHpSignaturePage(index, vendorChecks[i].first, volumes);
        else if (vendorChecks[i].second == HpBootBlockCheck)
            checkHpBootBlock(index, vendorChecks[i].first, sizeLeft);
        else
            checkHpCopies(vendorChecks[i].first, sizeLeft);
    }
}
