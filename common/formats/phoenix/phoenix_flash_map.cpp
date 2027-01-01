/* phoenix_flash_map.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of the flash map of Phoenix firmware.
 */

#include "phoenix_flash_map.h"

#include <cinttypes>

#include "../../bytereader.h"
#include "../../iteminfo.h"
#include "../../messages.h"
#include "../../parsercontext.h"
#include "../../types.h"
#include "../../utility.h"
#include "../formats.h"
#include "../uefi/uefi_volume.h"

const UByteArray PHOENIX_FLASH_MAP_SIGNATURE("\x5F\x46\x4C\x41\x53\x48\x5F\x4D\x41\x50",
                                             PHOENIX_FLASH_MAP_SIGNATURE_SIZE);

static const UByteArray VOLUME_HEADER_GUID // B091E7D2-05A0-4198-94F0-74B7B8C55459
    ("\xD2\xE7\x91\xB0\xA0\x05\x98\x41\x94\xF0\x74\xB7\xB8\xC5\x54\x59", 16);
static const UByteArray MICROCODES_GUID // FD3F690E-B4B0-4D68-89DB-19A1A3318F90
    ("\x0E\x69\x3F\xFD\xB0\xB4\x68\x4D\x89\xDB\x19\xA1\xA3\x31\x8F\x90", 16);
static const UByteArray CMDB_GUID // 46310243-7B03-4132-BE44-2243FACA7CDD
    ("\x43\x02\x31\x46\x03\x7B\x32\x41\xBE\x44\x22\x43\xFA\xCA\x7C\xDD", 16);
static const UByteArray PUBKEY1_GUID // 1B2C4952-D778-4B64-BDA1-15A36F5FA545
    ("\x52\x49\x2C\x1B\x78\xD7\x64\x4B\xBD\xA1\x15\xA3\x6F\x5F\xA5\x45", 16);
static const UByteArray MARKER1_GUID // 127C1C4E-9135-46E3-B006-F9808B0559A5
    ("\x4E\x1C\x7C\x12\x35\x91\xE3\x46\xB0\x06\xF9\x80\x8B\x05\x59\xA5", 16);
static const UByteArray PUBKEY2_GUID // 7CE75114-8272-45AF-B536-761BD38852CE
    ("\x14\x51\xE7\x7C\x72\x82\xAF\x45\xB5\x36\x76\x1B\xD3\x88\x52\xCE", 16);
static const UByteArray MARKER2_GUID // 071A3DBE-CFF4-4B73-83F0-598C13DCFDD5
    ("\xBE\x3D\x1A\x07\xF4\xCF\x73\x4B\x83\xF0\x59\x8C\x13\xDC\xFD\xD5", 16);
static const UByteArray EVSA1_GUID // FACFB110-7BFD-4EFB-873E-88B6B23B97EA
    ("\x10\xB1\xCF\xFA\xFD\x7B\xFB\x4E\x87\x3E\x88\xB6\xB2\x3B\x97\xEA", 16);
static const UByteArray EVSA2_GUID // E68DC11A-A5F4-4AC3-AA2E-29E298BFF645
    ("\x1A\xC1\x8D\xE6\xF4\xA5\xC3\x4A\xAA\x2E\x29\xE2\x98\xBF\xF6\x45", 16);
static const UByteArray EVSA3_GUID // 4B3828AE-0ACE-45B6-8CDB-DAFC28BBF8C5
    ("\xAE\x28\x38\x4B\xCE\x0A\xB6\x45\x8C\xDB\xDA\xFC\x28\xBB\xF8\xC5", 16);
static const UByteArray EVSA4_GUID // C22E6B8A-8159-49A3-B353-E84B79DF19C0
    ("\x8A\x6B\x2E\xC2\x59\x81\xA3\x49\xB3\x53\xE8\x4B\x79\xDF\x19\xC0", 16);
static const UByteArray EVSA5_GUID // B6B5FAB9-75C4-4AAE-8314-7FFFA7156EAA
    ("\xB9\xFA\xB5\xB6\xC4\x75\xAE\x4A\x83\x14\x7F\xFF\xA7\x15\x6E\xAA", 16);
static const UByteArray EVSA6_GUID // 919B9699-8DD0-4376-AA0B-0E54CCA47D8F
    ("\x99\x96\x9B\x91\xD0\x8D\x76\x43\xAA\x0B\x0E\x54\xCC\xA4\x7D\x8F", 16);
static const UByteArray EVSA7_GUID // 58A90A52-929F-44F8-AC35-A7E1AB18AC91
    ("\x52\x0A\xA9\x58\x9F\x92\xF8\x44\xAC\x35\xA7\xE1\xAB\x18\xAC\x91", 16);
static const UByteArray SELF_GUID // 8CB71915-531F-4AF5-82BF-A09140817BAA
    ("\x15\x19\xB7\x8C\x1F\x53\xF5\x4A\x82\xBF\xA0\x91\x40\x81\x7B\xAA", 16);

static const struct {
    const UByteArray & guid;
    const char* name;
} RANGE_NAMES[] = {
    { VOLUME_HEADER_GUID, "Volume header" },
    { MICROCODES_GUID, "Microcodes" },
    { CMDB_GUID, "CMDB" },
    { PUBKEY1_GUID, "SLIC pubkey" },
    { MARKER1_GUID, "SLIC marker" },
    { PUBKEY2_GUID, "SLIC pubkey" },
    { MARKER2_GUID, "SLIC marker" },
    { EVSA1_GUID, "EVSA store" },
    { EVSA2_GUID, "EVSA store" },
    { EVSA3_GUID, "EVSA store" },
    { EVSA4_GUID, "EVSA store" },
    { EVSA5_GUID, "EVSA store" },
    { EVSA6_GUID, "EVSA store" },
    { EVSA7_GUID, "EVSA store" },
    { SELF_GUID, "Flash map" },
};

// The name of what a range holds, when its GUID is one of these. Other GUIDs are names of their own
static UString rangeName(const EFI_GUID & guid)
{
    const UByteArray bytes(reinterpret_cast<const char*>(&guid), sizeof(guid));
    for (size_t i = 0; i < sizeof(RANGE_NAMES) / sizeof(RANGE_NAMES[0]); i++) {
        if (bytes == RANGE_NAMES[i].guid)
            return UString(RANGE_NAMES[i].name);
    }
    return UString();
}

static bool readHeader(const ByteReader & reader, const UINT32 offset, PHOENIX_FLASH_MAP_HEADER & header)
{
    return reader.read(offset, header)
        && UByteArray(reinterpret_cast<const char*>(header.Signature), sizeof(header.Signature))
        == PHOENIX_FLASH_MAP_SIGNATURE
        && header.NumEntries <= PHOENIX_FLASH_MAP_MAX_ENTRIES;
}

static UINT32 sizeOfMap(const PHOENIX_FLASH_MAP_HEADER & header)
{
    return (UINT32)(sizeof(header) + header.NumEntries * sizeof(PHOENIX_FLASH_MAP_ENTRY));
}

UINT32 phoenixFlashMapSize(RawAreaSearch & search, const UINT32 offset)
{
    PHOENIX_FLASH_MAP_HEADER header;
    if (!readHeader(search.reader, offset, header))
        return 0;
    if (search.reader.fits(offset, sizeOfMap(header)))
        return sizeOfMap(header);
    search.context.msgError(
        PhoenixMessages::FlashMapUnreadable,
        usprintf("Phoenix SCT flash map candidate at offset %Xh can't be parsed: its %u entries "
                 "are larger than the rest of the volume",
                 search.dataOffset + offset, header.NumEntries),
        search.index);
    return 0;
}

// Where the flash begins that a map describes, which can lie in front of the data. Returns false for a map without
// an entry for itself
static bool findFlashStart(const std::vector<PHOENIX_FLASH_MAP_ENTRY> & entries, const UINT32 mapOffset,
                           INT64 & start)
{
    for (size_t i = 0; i < entries.size(); i++) {
        const UByteArray guid(reinterpret_cast<const char*>(&entries[i].Guid), sizeof(EFI_GUID));
        if (guid != SELF_GUID)
            continue;
        start = (INT64)mapOffset - entries[i].Offset;
        return true;
    }
    return false;
}

// Whether a range of the map begins in the volume and ends behind it, but still where the map has the volume
static bool isRangeCut(const std::vector<PHOENIX_FLASH_MAP_ENTRY> & entries,
                       const PHOENIX_FLASH_MAP_ENTRY & volume, const UINT64 statedSize)
{
    const UINT64 statedEnd = volume.Offset + statedSize;
    const UINT64 mappedEnd = (UINT64)volume.Offset + volume.Size;
    for (size_t i = 0; i < entries.size(); i++) {
        const UINT64 start = entries[i].Offset;
        const UINT64 end = start + entries[i].Size;
        const bool isCut = start >= volume.Offset && start < statedEnd && end > statedEnd;
        if (isCut && end <= mappedEnd && entries[i].DataType == PHOENIX_FLASH_MAP_DATA_TYPE_DATA_BLOCK)
            return true;
    }
    return false;
}

static void addVolumeSizes(const std::vector<PHOENIX_FLASH_MAP_ENTRY> & entries, const INT64 flashStart,
                           const ByteReader & reader, std::map<UINT32, UINT32> & sizes)
{
    for (size_t i = 0; i < entries.size(); i++) {
        const INT64 offset = flashStart + entries[i].Offset;
        const UINT32 size = entries[i].Size;
        const bool isVolume = entries[i].DataType == PHOENIX_FLASH_MAP_DATA_TYPE_VOLUME;
        EFI_FIRMWARE_VOLUME_HEADER header;
        if (!isVolume || offset < 0 || !reader.fits((UINT64)offset, size) || !reader.read((UINT64)offset, header))
            continue;
        if (!isRangeCut(entries, entries[i], header.FvLength))
            continue;
        const std::map<UINT32, UINT32>::iterator known = sizes.find((UINT32)offset);
        if (known == sizes.end())
            sizes[(UINT32)offset] = size;
        else if (known->second != size)
            known->second = 0;
    }
}

std::map<UINT32, UINT32> phoenixVolumeSizes(const UByteArray & data)
{
    std::map<UINT32, UINT32> sizes;
    const ByteReader reader(data);
    UINT32 searchedSize = 0;
    for (;;) {
        const int place = data.indexOf(PHOENIX_FLASH_MAP_SIGNATURE, (int)searchedSize);
        if (place < 0)
            return sizes;
        const UINT32 mapOffset = (UINT32)place;
        searchedSize = mapOffset + PHOENIX_FLASH_MAP_SIGNATURE_SIZE;
        PHOENIX_FLASH_MAP_HEADER header;
        std::vector<PHOENIX_FLASH_MAP_ENTRY> entries;
        if (!readHeader(reader, mapOffset, header)
            || !reader.readArray((UINT64)mapOffset + sizeof(header), header.NumEntries, entries))
            continue;
        searchedSize = mapOffset + sizeOfMap(header);
        INT64 flashStart = 0;
        if (findFlashStart(entries, mapOffset, flashStart))
            addVolumeSizes(entries, flashStart, reader, sizes);
    }
}

static void addEntry(ParserContext & context, const UByteArray & data, const UINT32 offset,
                     const PHOENIX_FLASH_MAP_ENTRY & entry, const UModelIndex & parent)
{
    UINT8 subtype = Subtypes::UnknownFlashMapEntry;
    if (entry.DataType == PHOENIX_FLASH_MAP_DATA_TYPE_VOLUME)
        subtype = Subtypes::VolumeFlashMapEntry;
    else if (entry.DataType == PHOENIX_FLASH_MAP_DATA_TYPE_DATA_BLOCK)
        subtype = Subtypes::DataFlashMapEntry;

    ItemInfo info;
    info.hex("Data type", entry.DataType, 4);
    info.hex("Entry type", entry.EntryType, 4);
    info.hex("Size", entry.Size, 8);
    info.hex("Offset", entry.Offset, 8);
    info.hex("Physical address", entry.PhysicalAddress);
    const EFI_GUID guid = entry.Guid;
    const UModelIndex item =
        context.model->addItem(offset, Types::PhoenixFlashMapEntry, subtype, guidToUString(guid), rangeName(guid),
                               info.lines(), data.mid(offset, sizeof(entry)), UByteArray(), UByteArray(), parent);

    // The address is a reference to the range, added once the image's place in the address space is known. An
    // entry without a GUID is unused
    const UByteArray guidBytes(reinterpret_cast<const char*>(&guid), sizeof(guid));
    if (guidBytes == UByteArray(sizeof(guid), '\0'))
        return;
    context.deferReference(item, offsetof(PHOENIX_FLASH_MAP_ENTRY, PhysicalAddress), sizeof(entry.PhysicalAddress),
                           entry.PhysicalAddress, context.addressEncoding(item));
}

USTATUS parsePhoenixFlashMap(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                             const UModelIndex & parent)
{
    const ByteReader reader(data);
    PHOENIX_FLASH_MAP_HEADER header;
    std::vector<PHOENIX_FLASH_MAP_ENTRY> entries;
    if (!readHeader(reader, 0, header) || !reader.readArray(sizeof(header), header.NumEntries, entries))
        return U_INVALID_STORE;

    ItemInfo info;
    info.number("Entries", header.NumEntries);
    info.hex("Reserved", header.Reserved, 8);
    const UModelIndex index = context.model->addItem(
        localOffset, Types::PhoenixFlashMapStore, 0, UString("Phoenix SCT flash map"), UString(), info.lines(),
        data.left(sizeof(header)), data.mid(sizeof(header)), UByteArray(), parent);
    for (size_t i = 0; i < entries.size(); i++)
        addEntry(context, data, (UINT32)(sizeof(header) + i * sizeof(entries[i])), entries[i], index);
    return U_SUCCESS;
}

void parsePhoenixFlashMapVariable(ParserContext & context, const UModelIndex & index)
{
    const UByteArray data = context.model->body(index);
    PHOENIX_FLASH_MAP_HEADER header;
    if (!readHeader(ByteReader(data), 0, header))
        return;
    const UINT32 size = sizeOfMap(header);
    if (size > (UINT32)data.size()) {
        context.msgError(
            PhoenixMessages::FlashMapVariableUnreadable,
            usprintf("Phoenix SCT flash map in variable data can't be parsed: its %u entries are larger "
                     "than the variable",
                     header.NumEntries),
            index);
        return;
    }
    const UINT32 headerSize = (UINT32)context.model->headerSize(index);
    (void)parsePhoenixFlashMap(context, data.left(size), headerSize, index);
    if (size < (UINT32)data.size())
        addPadding(context.model, headerSize + size, data.mid(size), index);
}
