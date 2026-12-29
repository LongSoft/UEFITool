/* intel_imd.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The $IMD image directory that region 2 holds instead of ME firmware on server flash without a PCH.
 */

#include "intel_imd.h"

#include <algorithm>
#include <string>
#include <vector>

#include "../../bytereader.h"
#include "../../iteminfo.h"
#include "../../messages.h"
#include "../../parsercontext.h"
#include "../../third-party/zlib/zlib.h"
#include "../../utility.h"

// The CRC-32 of an $IMD directory: of its first Size bytes, without the field that keeps it. The caller makes sure
// the directory lies in the region
static UINT32 imdCrc32(const UByteArray & region, const IMD_HEADER & header)
{
    const Bytef* bytes = reinterpret_cast<const Bytef*>(region.constData());
    uLong crc = crc32(0, bytes, offsetof(IMD_HEADER, Crc32));
    crc = crc32(crc, bytes + sizeof(IMD_HEADER), header.Size - sizeof(IMD_HEADER));
    return (UINT32)crc;
}

// Region 2 holds an $IMD image directory instead of ME firmware on server flash without a PCH. The directory's
// CRC-32 tells it from data that only starts with the signature
bool isImdRegion(const UByteArray & region)
{
    IMD_HEADER header;
    if (!ByteReader(region).read(0, header)
        || header.Signature != IMD_SIGNATURE
        || header.Size < sizeof(IMD_HEADER)
        || header.Size > (UINT32)region.size())
        return false;
    return imdCrc32(region, header) == header.Crc32;
}

// A record of an $IMD directory and where it starts
struct ImdRecordEntry {
    UINT32 offset;
    IMD_RECORD record;
};

// The name of an $IMD property the way other fields are written, as images keep it in lower case: the words
// between underscores start with a capital letter, and "cpu" and "id" are all capitals
static UString imdPropertyName(std::string name)
{
    size_t start = 0;
    while (start < name.size()) {
        const size_t end = std::min(name.find('_', start), name.size());
        const std::string word = name.substr(start, end - start);
        const size_t capitals = (word == "cpu" || word == "id") ? word.size() : 1;
        for (size_t i = start; i < std::min(start + capitals, end); i++) {
            if (name[i] >= 'a' && name[i] <= 'z')
                name[i] = (char)(name[i] - 'a' + 'A');
        }
        start = end + 1;
    }
    return paddedString(name.data(), (UINT32)name.size());
}

// Adds the properties that fill an $IMD record from offset to end: a key and a value, each a length byte and that
// many bytes, as a line each. Nothing tells the values' types, so they are shown as bytes
static bool addImdProperties(ItemInfo & info, const UByteArray & directory, UINT32 offset, const UINT32 end)
{
    const ByteReader reader(directory);
    while (offset < end) {
        UINT8 keyLength = 0;
        UINT8 valueLength = 0;
        if (!reader.read(offset, keyLength)
            || (UINT64)offset + 1 + keyLength >= end
            || !reader.read(offset + 1 + keyLength, valueLength)
            || (UINT64)offset + 2 + keyLength + valueLength > end)
            return false;
        const UString key = imdPropertyName(std::string(directory.constData() + offset + 1, keyLength));
        UString value("none");
        for (UINT32 i = 0; i < valueLength; i++) {
            const UString byte = usprintf("%02X", (UINT8)directory.at(offset + 2 + keyLength + i));
            if (i == 0)
                value = byte;
            else
                value += UString(" ") + byte;
        }
        info.text(key.toLocal8Bit(), value);
        offset += 2 + keyLength + valueLength;
    }
    return true;
}

// The version of an $IMD record, its parts joined by dots
static UString imdVersion(const IMD_RECORD & record)
{
    UString version = usprintf("%u", record.Version[0]);
    for (size_t i = 1; i < sizeof(record.Version) / sizeof(record.Version[0]); i++)
        version += usprintf(".%u", record.Version[i]);
    return version;
}

// Adds a record as an entry of the directory, with its properties in its info
static void addImdRecord(ParserContext & context, const UByteArray & directory, const ImdRecordEntry & entry,
                         const UModelIndex & parent)
{
    const IMD_RECORD & record = entry.record;
    UString name = paddedString(record.Name, sizeof(record.Name));
    if (name.isEmpty())
        name = UString("$IMD record");
    ItemInfo info;
    info.number("Type", record.Type);
    info.text("Version", imdVersion(record));
    info.hex("Value", record.Value);
    info.hex("Unknown", record.Unknown);
    const bool propertiesFit =
        addImdProperties(info, directory, entry.offset + sizeof(IMD_RECORD), entry.offset + record.Length);
    const UModelIndex index = context.model->addItem(
        entry.offset, Types::ImdRecord, 0, name, UString(), info.lines(),
        directory.mid(entry.offset, sizeof(IMD_RECORD)),
        directory.mid(entry.offset + sizeof(IMD_RECORD), record.Length - sizeof(IMD_RECORD)), UByteArray(),
        parent);
    if (!propertiesFit)
        context.msgError(ImdMessages::PropertiesTooBig,
                         usprintf("Properties of $IMD record at %Xh run past it", entry.offset), index);
}

// The $IMD directory is a table in the region with the records as its entries, though no record names an offset
// or a size in the image. A record that doesn't fit ends the table, and the rest of the directory is padding
USTATUS parseImdRegionBody(ParserContext & context, const UModelIndex & index)
{
    if (!index.isValid())
        return U_INVALID_PARAMETER;
    // The region was told by its header and CRC-32. They are checked again, so the directory lies in the region
    const UByteArray imd = context.model->body(index);
    const ByteReader reader(imd);
    IMD_HEADER header;
    if (!isImdRegion(imd) || !reader.read(0, header))
        return U_INVALID_REGION;

    // The records are found first, so the directory's info can count them
    std::vector<ImdRecordEntry> records;
    UINT32 offset = sizeof(IMD_HEADER);
    while (offset < header.Size) {
        ImdRecordEntry entry = { };
        entry.offset = offset;
        if (header.Size - offset < sizeof(IMD_RECORD)
            || !reader.read(offset, entry.record)
            || entry.record.Length < sizeof(IMD_RECORD)
            || entry.record.Length > header.Size - offset)
            break;
        records.push_back(entry);
        offset += entry.record.Length;
    }

    const UByteArray directory = imd.left(header.Size);
    ItemInfo info;
    info.hex("Unknown", header.Unknown);
    info.checksum("CRC32", header.Crc32, imdCrc32(imd, header), 8);
    info.number("Records", records.size());
    const UModelIndex directoryIndex = context.model->addItem(
        0, Types::ImdDirectory, 0, UString("$IMD directory"), UString(), info.lines(),
        directory.left(sizeof(IMD_HEADER)), directory.mid(sizeof(IMD_HEADER)), UByteArray(), index);
    const bool hasRoom = context.hasRoomForItems(records.size(), directoryIndex);
    for (size_t i = 0; i < records.size() && hasRoom; i++)
        addImdRecord(context, directory, records[i], directoryIndex);
    if (offset < header.Size && hasRoom) {
        context.msgError(ImdMessages::RecordTooBig,
                         usprintf("$IMD record at %Xh doesn't fit in the directory", offset), directoryIndex);
        addPadding(context.model, offset, directory.mid(offset), directoryIndex);
    }
    if (header.Size < (UINT32)imd.size())
        addPadding(context.model, header.Size, imd.mid(header.Size), index);
    return U_SUCCESS;
}
