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
#include "../../messagenumbers.h"
#include "../../parsercontext.h"
#include "../../third-party/zlib/zlib.h"
#include "../../utility.h"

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
    const Bytef* bytes = reinterpret_cast<const Bytef*>(region.constData());
    uLong crc = crc32(0, bytes, offsetof(IMD_HEADER, Crc32));
    crc = crc32(crc, bytes + sizeof(IMD_HEADER), header.Size - sizeof(IMD_HEADER));
    return (UINT32)crc == header.Crc32;
}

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

// The properties that fill an $IMD record from offset to end: a key and a value, each a length byte and that many
// bytes, as a line each. Nothing tells the values' types, so they are shown as bytes
static bool imdProperties(const UByteArray & imd, UINT32 offset, const UINT32 end, UString & text)
{
    const ByteReader reader(imd);
    while (offset < end) {
        UINT8 keyLength = 0;
        UINT8 valueLength = 0;
        if (!reader.read(offset, keyLength)
            || (UINT64)offset + 1 + keyLength >= end
            || !reader.read(offset + 1 + keyLength, valueLength)
            || (UINT64)offset + 2 + keyLength + valueLength > end)
            return false;
        text +=
            UString("\n") + imdPropertyName(std::string(imd.constData() + offset + 1, keyLength)) + UString(":");
        for (UINT32 i = 0; i < valueLength; i++)
            text += usprintf(" %02X", (UINT8)imd.at(offset + 2 + keyLength + i));
        offset += 2 + keyLength + valueLength;
    }
    return true;
}

// The $IMD directory is a table in the region with the records as its entries, though no record names an offset
// or a size in the image. A record that doesn't fit ends the table, and the rest of the directory is padding
USTATUS parseImdRegionBody(ParserContext & context, const UModelIndex & index)
{
    if (!index.isValid())
        return U_INVALID_PARAMETER;
    const UByteArray imd = context.model->body(index);
    // The region was told by its header and CRC-32, so the header is there and the directory lies in the region
    const ByteReader reader(imd);
    IMD_HEADER header;
    if (!reader.read(0, header))
        return U_INVALID_REGION;

    // The records are found first, so the directory's info can count them
    std::vector<UINT32> offsets;
    UINT32 offset = sizeof(IMD_HEADER);
    while (offset < header.Size) {
        IMD_RECORD record;
        if (header.Size - offset < sizeof(IMD_RECORD)
            || !reader.read(offset, record)
            || record.Length < sizeof(IMD_RECORD)
            || record.Length > header.Size - offset)
            break;
        offsets.push_back(offset);
        offset += record.Length;
    }

    const UByteArray directory = imd.left(header.Size);
    const UString info = usprintf("Unknown: %Xh\nCRC32: %08Xh, valid\nRecords: %u", header.Unknown, header.Crc32,
                                  (UINT32)offsets.size());
    const UModelIndex directoryIndex = context.model->addItem(
        0, Types::DirectoryTable, Subtypes::ImdDirectory, UString("$IMD directory"), UString(), info,
        directory.left(sizeof(IMD_HEADER)), directory.mid(sizeof(IMD_HEADER)), UByteArray(), Fixed, index);
    for (size_t i = 0; i < offsets.size(); i++) {
        IMD_RECORD record;
        (void)reader.read(offsets[i], record);
        UString name = paddedString(record.Name, sizeof(record.Name));
        if (name.isEmpty())
            name = UString("$IMD record");
        UString recordInfo =
            usprintf("Type: %u\nVersion: %u.%u.%u.%u\nValue: %Xh\nUnknown: %Xh", record.Type, record.Version[0],
                     record.Version[1], record.Version[2], record.Version[3], record.Value, record.Unknown);
        const bool propertiesFit =
            imdProperties(imd, offsets[i] + sizeof(IMD_RECORD), offsets[i] + record.Length, recordInfo);
        const UModelIndex recordIndex = context.model->addItem(
            offsets[i], Types::DirectoryTableEntry, Subtypes::ImdDirectory, name, UString(), recordInfo,
            directory.mid(offsets[i], sizeof(IMD_RECORD)),
            directory.mid(offsets[i] + sizeof(IMD_RECORD), record.Length - sizeof(IMD_RECORD)), UByteArray(),
            Fixed, directoryIndex);
        if (!propertiesFit)
            context.msgError(ImdMessages::PropertiesTooBig,
                             usprintf("Properties of $IMD record at %Xh run past it", offsets[i]), recordIndex);
    }
    if (offset < header.Size) {
        context.msgError(ImdMessages::RecordTooBig,
                         usprintf("$IMD record at %Xh doesn't fit in the directory", offset), directoryIndex);
        addPadding(context.model, offset, directory.mid(offset), directoryIndex);
    }
    if (header.Size < (UINT32)imd.size())
        addPadding(context.model, header.Size, imd.mid(header.Size), index);
    return U_SUCCESS;
}
