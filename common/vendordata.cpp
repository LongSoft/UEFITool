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
#include <string>

#include "bytereader.h"
#include "ffsparser.h"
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

static UINT32 insydeVersionTableSize(const ByteReader & reader, const UINT32 offset)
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
        item.error = UString("can't be unpacked");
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
                                                   ranges[i].Size, ranges[i].Size) };
        item.entries.push_back(entry);
    }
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
        item.error = UString("checksum is invalid");
    }
}

// A kind of vendor data: the value it starts with, how its size is found, and what the item shows
struct VendorDataLayout {
    UINT32 value;
    UINT32 (*size)(const ByteReader & reader, const UINT32 offset);
    void (*describe)(const UByteArray & data, VENDOR_DATA_INFO & item);
};

static const VendorDataLayout vendorDataLayouts[] = {
    { INSYDE_VERSION_TABLE_SIGNATURE, insydeVersionTableSize, describeInsydeVersionTable },
    { LENOVO_VPD_SIGNATURE, lenovoVpdSize, describeLenovoVpd },
    { LENOVO_FLASH_MAP_SIGNATURE, lenovoFlashMapSize, describeLenovoFlashMap },
    { AMI_ROM_LAYOUT_SIGNATURE, amiRomLayoutSize, describeAmiRomLayout },
    { ASUS_BACKUP_SIGNATURE, asusBackupSize, describeAsusBackup },
    { INSYDE_SOFTWARE_LIST_SIGNATURE, insydeSoftwareListSize, describeInsydeSoftwareList },
    { INSYDE_HS2_SIGNATURE, insydeHs2Size, describeInsydeHs2 },
    { INSYDE_HCS_SIGNATURE, insydeHcsSize, describeInsydeHcs },
    { INSYDE_HSS_SIGNATURE, insydeHssSize, describeInsydeHss },
    { HP_VERSION_SIGNATURE, hpVersionBlockSize, describeHpVersionBlock },
    { SONY_PICTURE_SIGNATURE, sonyPictureSize, describeSonyPicture },
};

// The layout of the vendor data at the offset, or NULL
static const VendorDataLayout* vendorDataLayout(const ByteReader & reader, const UINT32 offset, UINT32 & size)
{
    UINT32 value = 0;
    if (!reader.read(offset, value))
        return NULL;
    for (size_t i = 0; i < sizeof(vendorDataLayouts) / sizeof(vendorDataLayouts[0]); i++) {
        if (vendorDataLayouts[i].value != value)
            continue;
        size = vendorDataLayouts[i].size(reader, offset);
        if (size != 0 && reader.fits(offset, size))
            return &vendorDataLayouts[i];
    }
    return NULL;
}

UINT32 vendorDataSize(const UByteArray & data, const UINT32 offset)
{
    UINT32 size = 0;
    return vendorDataLayout(ByteReader(data), offset, size) ? size : 0;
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
    VENDOR_DATA_INFO item;
    layout->describe(data, item);
    const ItemFixedState fixed = fixedStateInRawArea(model, parent);
    const UModelIndex index =
        model->addItem(localOffset, item.type, item.subtype, item.name, item.text, item.info,
                       data.left(item.headerSize), data.mid(item.headerSize), UByteArray(), fixed, parent);
    UINT32 end = 0;
    for (size_t i = 0; i < item.entries.size(); i++) {
        const VENDOR_DATA_ENTRY & entry = item.entries[i];
        model->addItem(entry.offset, Types::DirectoryTableEntry, item.subtype, entry.name, UString(), entry.info,
                       data.mid(entry.offset, entry.size), UByteArray(), UByteArray(), fixed, index);
        end = entry.offset + entry.size;
    }
    if (end != 0 && end < (UINT32)data.size())
        addPadding(model, end, data.mid(end), index);
    if (!item.unpacked.isEmpty()) {
        model->setUncompressedData(index, item.unpacked);
        model->setCompressed(index, true);
    }
    if (!item.error.isEmpty())
        msg(usprintf("%s: ", __FUNCTION__) + item.name + UString(" ") + item.error, index);
    return U_SUCCESS;
}
