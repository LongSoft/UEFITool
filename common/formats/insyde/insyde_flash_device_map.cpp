/* insyde_flash_device_map.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Insyde's flash device map with the areas of the flash.
 */

#include "insyde_flash_device_map.h"

#include <string>
#include <vector>

#include "../../bytereader.h"
#include "../../crypto/sha2.h"
#include "../../iteminfo.h"
#include "../../parsercontext.h"
#include "../../protectedranges.h"
#include "../../types.h"
#include "../../utility.h"
#include "../formats.h"

// The entries with a hash of the only format known
#define KNOWN_ENTRY_SIZE (sizeof(INSYDE_FLASH_DEVICE_MAP_ENTRY) + SHA256_HASH_SIZE)

static const struct {
    const char* guid;
    const char* name;
} REGION_NAMES[] = {
    // 8CC7CC2D-C926-473B-B9D7-B297BB0FCA5F
    { "\x2D\xCC\xC7\x8C\x26\xC9\x3B\x47\xB9\xD7\xB2\x97\xBB\x0F\xCA\x5F", "Aux Firmware Volume" },
    // E3D76D56-988A-4D6B-8913-64F2DF1DF6A6
    { "\x56\x6D\xD7\xE3\x8A\x98\x6B\x4D\x89\x13\x64\xF2\xDF\x1D\xF6\xA6", "Boot Firmware Volume" },
    // 32415DFC-D106-48C7-9EB5-806C114DD107
    { "\xFC\x5D\x41\x32\x06\xD1\xC7\x48\x9E\xB5\x80\x6C\x11\x4D\xD1\x07", "BIOS Version Data Table" },
    // A73EF3BF-33CC-43A9-B39C-A912C7489A57
    { "\xBF\xF3\x3E\xA7\xCC\x33\xA9\x43\xB3\x9C\xA9\x12\xC7\x48\x9A\x57", "EC Firmware" },
    // B78E15D3-F0A5-4248-8E2F-D3157AEF8836
    { "\xD3\x15\x8E\xB7\xA5\xF0\x48\x42\x8E\x2F\xD3\x15\x7A\xEF\x88\x36", "FTW Backup" },
    // C8416E04-9934-4079-BE9A-39F8D6028498
    { "\x04\x6E\x41\xC8\x34\x99\x79\x40\xBE\x9A\x39\xF8\xD6\x02\x84\x98", "FTW State" },
    // B5E8E758-A7E6-4C8B-AB85-FF2A959B99BA
    { "\x58\xE7\xE8\xB5\xE6\xA7\x8B\x4C\xAB\x85\xFF\x2A\x95\x9B\x99\xBA", "Firmware Volume" },
    // A36CBFED-0A2F-4A9D-823C-3C498C06DDD1
    { "\xED\xBF\x6C\xA3\x2F\x0A\x9D\x4A\x82\x3C\x3C\x49\x8C\x06\xDD\xD1", "Other Firmware Volume" },
    // 29280631-623B-43E4-BCA1-005214C483A6
    { "\x31\x06\x28\x29\x3B\x62\xE4\x43\xBC\xA1\x00\x52\x14\xC4\x83\xA6", "GPNV" },
    // 1AB43FAF-4988-47B9-969B-3E31587A75DE
    { "\xAF\x3F\xB4\x1A\x88\x49\xB9\x47\x96\x9B\x3E\x31\x58\x7A\x75\xDE", "License" },
    // DACFAB69-F977-4784-8AD8-7724A6F4B440
    { "\x69\xAB\xCF\xDA\x77\xF9\x84\x47\x8A\xD8\x77\x24\xA6\xF4\xB4\x40", "Logo" },
    // F078C1A0-FC52-4C3F-BE1F-D688815A62C0
    { "\xA0\xC1\x78\xF0\x52\xFC\x3F\x4C\xBE\x1F\xD6\x88\x81\x5A\x62\xC0", "Flash Device Map" },
    // B49866F8-8CD2-49E4-A16D-B60FBEC31C4B
    { "\xF8\x66\x98\xB4\xD2\x8C\xE4\x49\xA1\x6D\xB6\x0F\xBE\xC3\x1C\x4B", "Microcode" },
    // B344EB1A-F97E-4F14-A1E1-7E63BC40C8CE
    { "\x1A\xEB\x44\xB3\x7E\xF9\x14\x4F\xA1\xE1\x7E\x63\xBC\x40\xC8\xCE", "MSDM Table" },
    // 5994B592-2F14-48D5-BB40-BD27969C7780
    { "\x92\xB5\x94\x59\x14\x2F\xD5\x48\xBB\x40\xBD\x27\x96\x9C\x77\x80", "MultiConfig" },
    // A42C1051-73B5-41A9-B635-0CC51C8272F8
    { "\x51\x10\x2C\xA4\xB5\x73\xA9\x41\xB6\x35\x0C\xC5\x1C\x82\x72\xF8", "ODM" },
    // 2FD91AD6-D8E3-4FD6-B679-3030E86AE57A
    { "\xD6\x1A\xD9\x2F\xE3\xD8\xD6\x4F\xB6\x79\x30\x30\xE8\x6A\xE5\x7A", "OEM" },
    // C0027E32-8EE5-4D17-9B28-BA50166C4CB4
    { "\x32\x7E\x02\xC0\xE5\x8E\x17\x4D\x9B\x28\xBA\x50\x16\x6C\x4C\xB4", "Password" },
    // B95D2198-8E70-4CDC-937D-9A3F795F9905
    { "\x98\x21\x5D\xB9\x70\x8E\xDC\x4C\x93\x7D\x9A\x3F\x79\x5F\x99\x05", "SMBIOS Event Log" },
    // 8964FEDC-6FE7-4E1E-A55E-FF821D71FFCF
    { "\xDC\xFE\x64\x89\xE7\x6F\x1E\x4E\xA5\x5E\xFF\x82\x1D\x71\xFF\xCF", "SMBIOS Update" },
    // 773C5374-81D1-4D43-B293-F3D74F181D6B
    { "\x74\x53\x3C\x77\xD1\x81\x43\x4D\xB2\x93\xF3\xD7\x4F\x18\x1D\x6B", "Variables" },
    // D9DDACA2-0816-48F3-ADED-6B71656B248A
    { "\xA2\xAC\xDD\xD9\x16\x08\xF3\x48\xAD\xED\x6B\x71\x65\x6B\x24\x8A", "Variable Defaults" },
    // 201D65E5-BE23-4875-80F8-B1D4795E7E08
    { "\xE5\x65\x1D\x20\x23\xBE\x75\x48\x80\xF8\xB1\xD4\x79\x5E\x7E\x08", "Unknown" },
    // 13C8B020-4F27-453B-8F80-1BFCA187380F
    { "\x20\xB0\xC8\x13\x27\x4F\x3B\x45\x8F\x80\x1B\xFC\xA1\x87\x38\x0F", "Unused" },
    // 607BF30F-5F2B-4DA2-AEED-56F9BDCD2D21
    { "\x0F\xF3\x7B\x60\x2B\x5F\xA2\x4D\xAE\xED\x56\xF9\xBD\xCD\x2D\x21", "USB Option ROM" },
    // 1FD0BACE-6F0A-4085-901E-F6210385CB6F
    { "\xCE\xBA\xD0\x1F\x0A\x6F\x85\x40\x90\x1E\xF6\x21\x03\x85\xCB\x6F", "DXE Firmware Volume" },
    // CF1406C5-3FEC-47EB-A6C3-B71A3EE00B95
    { "\xC5\x06\x14\xCF\xEC\x3F\xEB\x47\xA6\xC3\xB7\x1A\x3E\xE0\x0B\x95", "PEI Firmware Volume" },
    // F2A016B6-E814-402E-A395-46D3CF75264A
    { "\xB6\x16\xA0\xF2\x14\xE8\x2E\x40\xA3\x95\x46\xD3\xCF\x75\x26\x4A", "Unsigned Firmware Volume" },
    // 244A24AF-C124-49A3-B286-ACE1AB31FD25
    { "\xAF\x24\x4A\x24\x24\xC1\xA3\x49\xB2\x86\xAC\xE1\xAB\x31\xFD\x25", "Option ROM" },
    // 8C493122-CE49-4504-9250-1B296C49A5C3
    { "\x22\x31\x49\x8C\x49\xCE\x04\x45\x92\x50\x1B\x29\x6C\x49\xA5\xC3", "BusDeviceFunction Option ROM" },
    // 1A6047F6-7B12-45E1-A26F-E8DDA55D7256
    { "\xF6\x47\x60\x1A\x12\x7B\xE1\x45\xA2\x6F\xE8\xDD\xA5\x5D\x72\x56", "Verb Table" },
    // AD38B3FD-5C53-49FE-A4B3-28EE079D2495
    { "\xFD\xB3\x38\xAD\x53\x5C\xFE\x49\xA4\xB3\x28\xEE\x07\x9D\x24\x95", "Lenovo Variable1" },
    // A63E8136-6933-46A0-B74A-3618A5F7EF04
    { "\x36\x81\x3E\xA6\x33\x69\xA0\x46\xB7\x4A\x36\x18\xA5\xF7\xEF\x04", "Lenovo Variable2" },
    // 3E2DA81C-E401-4B6B-B8A4-5095DA690DDD
    { "\x1C\xA8\x2D\x3E\x01\xE4\x6B\x4B\xB8\xA4\x50\x95\xDA\x69\x0D\xDD", "Lenovo EEPROM" },
    // F392B582-1F08-4E95-B51D-598B19F6993F
    { "\x82\xB5\x92\xF3\x08\x1F\x95\x4E\xB5\x1D\x59\x8B\x19\xF6\x99\x3F", "Lenovo Supervisor Password" },
    // FA01652A-4942-417A-AE1C-B8FA2BD31A84
    { "\x2A\x65\x01\xFA\x42\x49\x7A\x41\xAE\x1C\xB8\xFA\x2B\xD3\x1A\x84", "Lenovo User Password" },
    // D1877CDF-4573-4273-A11C-97428E03A734
    { "\xDF\x7C\x87\xD1\x73\x45\x73\x42\xA1\x1C\x97\x42\x8E\x03\xA7\x34", "Lenovo SLP 2.0" },
    // CD1C653D-D25D-44D2-BF94-37D9633DE22F
    { "\x3D\x65\x1C\xCD\x5D\xD2\xD2\x44\xBF\x94\x37\xD9\x63\x3D\xE2\x2F", "Lenovo Computrace" },
    // 45C3433E-E013-4F0C-AE37-A9AA0B47C42E
    { "\x3E\x43\xC3\x45\x13\xE0\x0C\x4F\xAE\x37\xA9\xAA\x0B\x47\xC4\x2E", "Lenovo Custom MultiLogo" },
    // 0669D988-1C2C-455F-88DD-6DA303F4AA1C
    { "\x88\xD9\x69\x06\x2C\x1C\x5F\x45\x88\xDD\x6D\xA3\x03\xF4\xAA\x1C", "Lenovo Reserved" },
    // 06BFC909-BCEF-4E32-8E64-E909D9F6BBE4
    { "\x09\xC9\xBF\x06\xEF\xBC\x32\x4E\x8E\x64\xE9\x09\xD9\xF6\xBB\xE4", "Lenovo Computrace Volume" },
    // 0978798D-98FA-4A38-BBC5-96F0B4DEC485
    { "\x8D\x79\x78\x09\xFA\x98\x38\x4A\xBB\xC5\x96\xF0\xB4\xDE\xC4\x85", "Lenovo Backup IBB" },
    // C2C749AF-12D6-484A-A39A-81D1C1F04E01
    { "\xAF\x49\xC7\xC2\xD6\x12\x4A\x48\xA3\x9A\x81\xD1\xC1\xF0\x4E\x01", "Lenovo Variable Debug" },
    // C2C749AF-12D6-484A-A39A-81D1C1F04E02
    { "\xAF\x49\xC7\xC2\xD6\x12\x4A\x48\xA3\x9A\x81\xD1\xC1\xF0\x4E\x02", "Lenovo Variable Sub1" },
    // C2C749AF-12D6-484A-A39A-81D1C1F04E03
    { "\xAF\x49\xC7\xC2\xD6\x12\x4A\x48\xA3\x9A\x81\xD1\xC1\xF0\x4E\x03", "Lenovo Variable Sub2" },
};

static UString regionName(const EFI_GUID & guid)
{
    const UByteArray bytes(reinterpret_cast<const char*>(&guid), sizeof(guid));
    for (size_t i = 0; i < sizeof(REGION_NAMES) / sizeof(REGION_NAMES[0]); i++) {
        if (bytes == UByteArray(REGION_NAMES[i].guid, sizeof(guid)))
            return UString(REGION_NAMES[i].name);
    }
    return guidToUString(guid);
}

static bool hasKnownEntries(const INSYDE_FLASH_DEVICE_MAP_HEADER & header)
{
    return header.EntryFormat == INSYDE_FLASH_DEVICE_MAP_ENTRY_FORMAT_SHA256
        && header.EntrySize == KNOWN_ENTRY_SIZE;
}

// Entries of another kind can't be counted, and then the map has none
static bool areEntriesValid(const INSYDE_FLASH_DEVICE_MAP_HEADER & header)
{
    if (header.DataOffset < sizeof(header) || header.DataOffset > header.Size)
        return false;
    return !hasKnownEntries(header) || (header.Size - header.DataOffset) % KNOWN_ENTRY_SIZE == 0;
}

UINT32 insydeFlashDeviceMapSize(RawAreaSearch & search, const UINT32 offset)
{
    INSYDE_FLASH_DEVICE_MAP_HEADER header;
    if (!search.reader.read(offset, header) || !search.reader.fits(offset, header.Size))
        return 0;
    if (header.Revision <= INSYDE_FLASH_DEVICE_MAP_MAX_REVISION)
        return areEntriesValid(header) ? (UINT32)header.Size : 0;
    if (!search.placeOnly && header.Size >= sizeof(header)) {
        search.context.msgWarning(
            FdmMessages::RevisionUnknown,
            usprintf("Insyde Flash Device Map candidate with unknown revision %u", header.Revision), search.index);
    }
    return 0;
}

// An area the firmware verifies joins the ones verified once the image is parsed
static void addProtectedRange(ParserContext & context, const INSYDE_FLASH_DEVICE_MAP_HEADER & header,
                              const INSYDE_FLASH_DEVICE_MAP_ENTRY & entry, const UByteArray & hash,
                              const UModelIndex & index)
{
    PROTECTED_RANGE range = { };
    range.Offset = (UINT32)(header.FdBaseAddress + entry.RegionOffset);
    range.Size = (UINT32)entry.RegionSize;
    range.AlgorithmId = TCG_HASH_ALGORITHM_ID_SHA256;
    range.Type = PROTECTED_RANGE_VENDOR_HASH_INSYDE;
    range.Hash = hash;
    range.Source = index;
    range.HashOffset = context.model->headerSize(index);
    context.protectedRanges.push_back(range);
    context.securityInfo += usprintf("Address: %08Xh Size: %Xh\n", range.Offset, range.Size);
    context.securityInfo += UString("Hash: ") + UString(hash.toHex().constData()) + "\n";
}

static void addEntry(ParserContext & context, const INSYDE_FLASH_DEVICE_MAP_HEADER & header,
                     const UByteArray & data, const UINT32 offset, const UModelIndex & parent,
                     bool & hasProtectedRanges)
{
    INSYDE_FLASH_DEVICE_MAP_ENTRY entry;
    if (!ByteReader(data).read(offset, entry))
        return;
    const UByteArray hash = data.mid(offset + sizeof(entry), SHA256_HASH_SIZE);
    const bool isIgnored = (entry.Attributes & INSYDE_FLASH_DEVICE_MAP_ENTRY_ATTRIBUTE_IGNORED) != 0;
    const bool isModifiable = (entry.Attributes & INSYDE_FLASH_DEVICE_MAP_ENTRY_ATTRIBUTE_MODIFIABLE) != 0;
    const UINT32 unknownAttributes = entry.Attributes
        & ~(UINT32)(INSYDE_FLASH_DEVICE_MAP_ENTRY_ATTRIBUTE_IGNORED
                    | INSYDE_FLASH_DEVICE_MAP_ENTRY_ATTRIBUTE_MODIFIABLE);
    const char* entryState = isIgnored ? "EntryIgnored" : "EntryValid";
    const bool isHashUsed = !isIgnored && !isModifiable;
    const char* hashState = isHashUsed ? "HashVerified" : "HashIgnored";
    std::vector<UString> attributes;
    attributes.push_back(UString(entryState));
    attributes.push_back(UString(hashState));
    if (unknownAttributes != 0) {
        attributes.push_back(usprintf("unknown %Xh", unknownAttributes));
        context.msgWarning(FdmMessages::EntryAttributesUnknown,
                           usprintf("FlashDeviceMap entry with unknown attributes %08Xh", unknownAttributes),
                           parent);
    }

    const EFI_GUID guid = entry.RegionTypeGuid;
    ItemInfo info;
    info.text("Region type", guidToUString(guid, false));
    info.text("Region ID",
              hexBytes(std::string(reinterpret_cast<const char*>(entry.RegionId), sizeof(entry.RegionId))));
    const UINT32 address = (UINT32)(header.FdBaseAddress + entry.RegionOffset);
    info.hex("Region address", address, 8);
    info.hex("Region size", (UINT32)entry.RegionSize, 8);
    info.names("Attributes", entry.Attributes, attributes, 8);
    info.text("SHA256", hexBytes(byteString(hash)));
    const UModelIndex index =
        context.model->addItem(offset, Types::InsydeFlashDeviceMapEntry, 0, regionName(guid), UString(),
                               info.lines(), data.mid(offset, sizeof(entry)), hash, UByteArray(), parent);
    if (!isHashUsed || !isUsedRange(address, (UINT32)entry.RegionSize))
        return;
    if (!hasProtectedRanges) {
        context.securityInfo +=
            usprintf("Insyde Flash Device Map found at base %08Xh\n", context.model->base(parent));
        context.securityInfo += UString("Protected ranges:\n");
        hasProtectedRanges = true;
    }
    addProtectedRange(context, header, entry, hash, index);
}

USTATUS parseInsydeFlashDeviceMap(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                                  const UModelIndex & parent)
{
    INSYDE_FLASH_DEVICE_MAP_HEADER header;
    if (!ByteReader(data).read(0, header) || header.Size != (UINT32)data.size() || !areEntriesValid(header))
        return U_INVALID_STORE;

    INSYDE_FLASH_DEVICE_MAP_HEADER blankChecksum = header;
    blankChecksum.Checksum = 0;
    const UINT8 checksum =
        calculateChecksum8(reinterpret_cast<const UINT8*>(&blankChecksum), sizeof(blankChecksum));

    ItemInfo info;
    info.size("Entry size", header.EntrySize);
    info.hex("Entry format", header.EntryFormat, 2);
    info.hex("Revision", header.Revision, 2);
    info.number("Extension count", header.ExtensionCount);
    info.hex("Flash descriptor base address", (UINT32)header.FdBaseAddress, 8);
    const bool isValid = info.checksum("Checksum", header.Checksum, checksum, 2);
    const UModelIndex index = context.model->addItem(
        localOffset, Types::InsydeFlashDeviceMapStore, 0, UString("Insyde H2O FlashDeviceMap"), UString(),
        info.lines(), data.left(header.DataOffset), data.mid(header.DataOffset), UByteArray(), parent);
    if (!isValid)
        context.msgError(FdmMessages::ChecksumInvalid, UString("FlashDeviceMap store checksum is invalid"), index);
    if (hasKnownEntries(header) && context.model->inImage(index))
        context.verifyLater(ItemLists::InsydeFlashDeviceMaps, index);
    if (!hasKnownEntries(header)) {
        context.msgWarning(FdmMessages::EntryFormatUnknown,
                           UString("FlashDeviceMap store with unknown entry format or size"), index);
        return U_SUCCESS;
    }

    bool hasProtectedRanges = false;
    for (UINT32 offset = header.DataOffset; offset < header.Size; offset += (UINT32)KNOWN_ENTRY_SIZE)
        addEntry(context, header, data, offset, index, hasProtectedRanges);
    if (hasProtectedRanges)
        context.securityInfo += "\n";
    return U_SUCCESS;
}

std::vector<InsydeFlashArea> insydeFlashAreas(ParserContext & context)
{
    const TreeModel* model = context.model;
    std::vector<InsydeFlashArea> areas;
    const std::vector<UModelIndex> & maps = context.itemsToVerify[ItemLists::InsydeFlashDeviceMaps];
    for (size_t i = 0; i < maps.size() && i < MAX_VERIFIED_ITEMS; i++) {
        INSYDE_FLASH_DEVICE_MAP_HEADER header;
        const UByteArray headerBytes = model->header(maps[i]);
        if (!ByteReader(headerBytes).read(0, header))
            continue;
        for (int row = 0; row < model->rowCount(maps[i]); row++) {
            INSYDE_FLASH_DEVICE_MAP_ENTRY entry;
            const UByteArray entryBytes = model->header(model->index(row, 0, maps[i]));
            if (!ByteReader(entryBytes).read(0, entry))
                continue;
            InsydeFlashArea area;
            area.start = (UINT32)(header.FdBaseAddress + entry.RegionOffset);
            area.end = area.start + (UINT32)entry.RegionSize;
            area.type = entry.RegionTypeGuid;
            area.id = UByteArray(reinterpret_cast<const char*>(entry.RegionId), sizeof(entry.RegionId));
            areas.push_back(area);
        }
    }
    return areas;
}
