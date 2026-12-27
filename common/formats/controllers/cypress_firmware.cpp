/* cypress_firmware.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of the firmware of Cypress's USB-C controllers.
 */

#include "cypress_firmware.h"

#include <vector>

#include "../../bytereader.h"
#include "../../parsercontext.h"
#include "../../types.h"
#include "../../utility.h"
#include "../formats.h"
#include "controller_firmware.h"

// The rows of the firmware, up to the first one that isn't valid
struct CypressRows {
    UINT64 size; // With the header in front and the line break behind them
    UINT32 count;
    UINT32 first;
    UINT32 last;
    UINT32 dataSize;
};

static bool readRow(const ByteReader & reader, const UINT64 offset, UINT32 & number, UINT32 & dataSize)
{
    CYPRESS_ROW_HEADER row;
    if (!reader.read(offset, row) || row.Start[0] != '\r' || row.Start[1] != '\n' || row.Start[2] != ':')
        return false;
    number = row.Number[0] << 8 | row.Number[1];
    dataSize = row.Size[0] << 8 | row.Size[1];
    std::vector<UINT8> data; // With the checksum behind it
    if (dataSize == 0
        || dataSize > CYPRESS_MAX_ROW_SIZE
        || !reader.readArray(offset + sizeof(row), dataSize + sizeof(UINT8), data))
        return false;
    UINT8 sum = row.Array + row.Number[0] + row.Number[1] + row.Size[0] + row.Size[1];
    for (size_t i = 0; i < data.size(); i++)
        sum += data[i];
    return sum == 0;
}

static CypressRows cypressRows(const ByteReader & reader, const UINT32 offset)
{
    CypressRows rows = { };
    UINT64 rowOffset = (UINT64)offset + sizeof(CYPRESS_FIRMWARE_HEADER);
    UINT32 number = 0;
    UINT32 dataSize = 0;
    while (readRow(reader, rowOffset, number, dataSize)) {
        if (rows.count == 0)
            rows.first = number;
        rows.last = number;
        rows.count++;
        rows.dataSize += dataSize;
        rowOffset += sizeof(CYPRESS_ROW_HEADER) + dataSize + sizeof(UINT8);
    }

    // Some files end with the colon of a row that doesn't follow, behind the line break of the last row
    const size_t lineBreakAndColon = 3;
    UINT8 end[lineBreakAndColon] = { };
    UINT8 next = ERASED_BYTE;
    if (reader.read(rowOffset, end) && end[2] == ':') {
        (void)reader.read(rowOffset + sizeof(end), next);
        if (next == ERASED_BYTE)
            rowOffset++;
    }
    rows.size = rowOffset + 2 - offset;
    return rows;
}

UINT32 cypressFirmwareSize(RawAreaSearch & search, const UINT32 offset)
{
    const ByteReader & reader = search.reader;
    CYPRESS_FIRMWARE_HEADER header;
    if (search.isCovered(CoveringFormats::Cypress, offset)
        || !reader.read(offset, header)
        || header.Zero[0] != 0
        || header.Zero[1] != 0)
        return 0;
    const CypressRows rows = cypressRows(reader, offset);
    if (rows.count < CYPRESS_MIN_ROW_COUNT)
        return 0;
    if (reader.fits(offset, rows.size))
        return (UINT32)rows.size;
    // The line break behind the last row is cut off, so firmware from any other of the rows on has no end either
    search.covered.ends[CoveringFormats::Cypress] = (UINT32)reader.size();
    return 0;
}

USTATUS parseCypressFirmware(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                             const UModelIndex & parent)
{
    const ByteReader reader(data);
    CYPRESS_FIRMWARE_HEADER header;
    if (!reader.read(0, header))
        return U_INVALID_PARAMETER;
    const CypressRows rows = cypressRows(reader, 0);
    ControllerFirmwareInfo item("Cypress USB-C controller firmware", Types::UsbcControllerFirmware,
                                Subtypes::CypressControllerFirmware);
    item.info.hex("Silicon ID", bigEndian32(header.SiliconId), 8);
    item.info.number("Number of rows", rows.count);
    item.info.hex("First row", rows.first);
    item.info.hex("Last row", rows.last);
    item.info.size("Data size", rows.dataSize);
    addControllerFirmware(context, data, localOffset, parent, item);
    return U_SUCCESS;
}
