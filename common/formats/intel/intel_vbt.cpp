/* intel_vbt.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of Intel's video BIOS tables, called through the table of formats.
 */

#include "intel_vbt.h"

#include <cstring>
#include <string>

#include "../../bytereader.h"
#include "../../iteminfo.h"
#include "../../parsercontext.h"
#include "../../types.h"
#include "../../utility.h"
#include "../formats.h"

struct IntelVbt {
    VIDEO_BIOS_TABLE_HEADER header;
    VIDEO_BIOS_TABLE_DATA data;
    UINT32 offset; // In the block, or 0 without one
    UINT32 size;   // Of the block, or of the table without one
    UString platform;
};

// The printable text at the start of the data, without spaces around it
static UString textAtStart(const std::string & data)
{
    size_t size = 0;
    while (size < data.size() && data[size] >= ' ' && data[size] <= '~')
        size++;
    const std::string text = data.substr(0, size);
    const size_t first = text.find_first_not_of(' ');
    if (first == std::string::npos)
        return UString();
    const size_t last = text.find_last_not_of(' ');
    return UString(text.substr(first, last - first + 1).c_str());
}

static bool readVbt(const ByteReader & reader, const UINT32 offset, IntelVbt & table)
{
    VIDEO_BIOS_TABLE_BLOCK_HEADER blockHeader;
    const bool isBlock = reader.read(offset, blockHeader)
        && blockHeader.Signature == VIDEO_BIOS_TABLE_BLOCK_SIGNATURE
        && strncmp(blockHeader.Name, VIDEO_BIOS_TABLE_BLOCK_NAME, sizeof(blockHeader.Name)) == 0;
    table.offset = isBlock ? (UINT32)sizeof(blockHeader) : 0;
    const UINT64 start = (UINT64)offset + table.offset;
    const VIDEO_BIOS_TABLE_HEADER & header = table.header;
    if (!reader.read(start, table.header)
        || header.Signature != VIDEO_BIOS_TABLE_SIGNATURE
        || header.DataOffset < sizeof(header)
        || !reader.read(start + header.DataOffset, table.data))
        return false;
    const char* signature = VIDEO_BIOS_TABLE_DATA_SIGNATURE;
    if (memcmp(table.data.Signature, signature, sizeof(table.data.Signature)) != 0
        || (UINT64)header.DataOffset + table.data.Size > header.TableSize)
        return false;
    table.size = isBlock ? VIDEO_BIOS_TABLE_BLOCK_SIZE : (UINT16)header.TableSize;
    if (table.offset + header.TableSize > table.size || !reader.fits(offset, table.size))
        return false;
    table.platform = textAtStart(std::string(header.Platform, sizeof(header.Platform)));
    return !table.platform.isEmpty();
}

UINT32 intelVbtSize(RawAreaSearch & search, const UINT32 offset)
{
    IntelVbt table;
    if (offset < search.coveredEnd || !readVbt(search.reader, offset, table))
        return 0;
    return table.size;
}

USTATUS parseIntelVbt(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                      const UModelIndex & parent)
{
    IntelVbt table;
    if (!readVbt(ByteReader(data), 0, table))
        return U_INVALID_PARAMETER;
    const VIDEO_BIOS_TABLE_HEADER & header = table.header;
    ItemInfo info;
    info.text("Platform", table.platform);
    const UINT16 version = header.Version;
    info.text("Version", usprintf("%u.%02u", version / VBT_VERSION_MINORS, version % VBT_VERSION_MINORS));
    info.number("Data version", table.data.Version);
    const std::string bytes(data.constData() + table.offset, header.TableSize);
    const std::string label = VIDEO_BIOS_TABLE_BUILD;
    const size_t build = bytes.find(label);
    if (build != std::string::npos && build + label.size() < bytes.size())
        info.text("Build", textAtStart(bytes.substr(build + label.size() + 1)));
    const UINT8 sum = calculateSum8(reinterpret_cast<const UINT8*>(data.constData()), table.size);
    info.checksum("Checksum", header.Checksum, (UINT8)(header.Checksum - sum), 2);

    const UINT32 headerSize = table.offset + header.DataOffset;
    context.model->addItem(localOffset, Types::VideoBiosTable, 0, UString("Video BIOS table"), table.platform,
                           info.toString(), data.left(headerSize), data.mid(headerSize), UByteArray(),
                           fixedStateInRawArea(context.model, parent), parent);
    return U_SUCCESS;
}

bool findIntelVbt(const UByteArray & data, UINT32 & offset, UString & platform)
{
    const ByteReader reader(data);
    const LE_UINT32 value = VIDEO_BIOS_TABLE_SIGNATURE;
    const UByteArray signature(reinterpret_cast<const char*>(&value), sizeof(value));
    for (int found = data.indexOf(signature); found >= 0; found = data.indexOf(signature, found + 1)) {
        IntelVbt table;
        if (!readVbt(reader, (UINT32)found, table))
            continue;
        offset = (UINT32)found;
        platform = table.platform;
        return true;
    }
    return false;
}
