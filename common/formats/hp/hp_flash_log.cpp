/* hp_flash_log.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of HP's flash log, called through the table of formats.
 */

#include "hp_flash_log.h"

#include <cstring>
#include <vector>

#include "../../bytereader.h"
#include "../../iteminfo.h"
#include "../../parsercontext.h"
#include "../../types.h"
#include "../../utility.h"
#include "../formats.h"

// Reads a record with its data. Returns false if there is none at the offset
static bool readRecord(const ByteReader & reader, const UINT64 offset, HP_FLASH_LOG_RECORD & record,
                       std::vector<char> & data)
{
    if (!reader.read(offset, record) || record.Start != HP_FLASH_LOG_RECORD_START || record.Size <= sizeof(record))
        return false;
    UINT8 end = 0;
    return reader.readArray(offset + sizeof(record), record.Size - sizeof(record) - sizeof(end), data)
        && reader.read(offset + record.Size - sizeof(end), end)
        && end == HP_FLASH_LOG_RECORD_END;
}

// Up to the end of the last record. A log without any isn't taken for one
UINT32 hpFlashLogSize(RawAreaSearch & search, const UINT32 offset)
{
    HP_FLASH_LOG_HEADER header;
    if (!search.reader.read(offset, header)
        || memcmp(header.Marker, HP_FLASH_LOG_MARKER, sizeof(header.Marker)) != 0
        || header.Blank != UINT32_MAX)
        return 0;
    UINT32 size = sizeof(header);
    HP_FLASH_LOG_RECORD record;
    std::vector<char> data;
    while (readRecord(search.reader, (UINT64)offset + size, record, data) && size + record.Size <= header.Size)
        size += record.Size;
    return size == sizeof(header) ? 0 : size;
}

static UString timeText(const std::vector<char> & data)
{
    HP_FLASH_LOG_TIME time;
    if (data.size() != sizeof(time))
        return UString("invalid date");
    memcpy(&time, data.data(), sizeof(time));
    const bool dateValid = isBcd(time.Century, 0x00, BCD_LAST_BYTE)
        && isBcd(time.Year, 0x00, BCD_LAST_BYTE)
        && isBcd(time.Month, 0x01, BCD_LAST_MONTH)
        && isBcd(time.Day, 0x01, BCD_LAST_DAY);
    if (!dateValid
        || !isBcd(time.Hour, 0x00, BCD_LAST_HOUR)
        || !isBcd(time.Minute, 0x00, BCD_LAST_MINUTE)
        || !isBcd(time.Second, 0x00, BCD_LAST_MINUTE))
        return UString("invalid date");
    return bcdDateText((UINT16)(time.Century << 8 | time.Year), time.Month, time.Day)
        + usprintf(" %02X:%02X:%02X", time.Hour, time.Minute, time.Second);
}

USTATUS parseHpFlashLog(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                        const UModelIndex & parent)
{
    // The names and versions in front of the end of an update are those of the update. One that wasn't finished
    // has no end, and is logged again when it is tried again
    const ByteReader reader(data);
    HP_FLASH_LOG_HEADER header;
    if (!reader.read(0, header))
        return U_INVALID_PARAMETER;
    ItemInfo updateLines;
    UINT32 records = 0;
    UINT32 updates = 0;
    UString file;
    UString versions;
    HP_FLASH_LOG_RECORD record;
    std::vector<char> value;
    UINT64 offset = sizeof(HP_FLASH_LOG_HEADER);
    while (readRecord(reader, offset, record, value)) {
        records++;
        offset += record.Size;
        switch (record.Type) {
            case HP_FLASH_LOG_FILE:     file = UString(", ") + fieldText(value.data(), value.size()); break;
            case HP_FLASH_LOG_BIOS:
            case HP_FLASH_LOG_FIRMWARE: versions = UString(", ") + fieldText(value.data(), value.size()); break;
            case HP_FLASH_LOG_UPDATE_END:
                updates++;
                updateLines.text("Update", timeText(value) + file + versions);
                file = UString();
                versions = UString();
                break;
        }
    }

    ItemInfo info;
    info.number("Version", header.Version);
    info.size("Room for the log", header.Size);
    info.number("Records", records);
    info.number("Updates", updates);
    info.add(updateLines);
    const UINT32 headerSize = sizeof(HP_FLASH_LOG_HEADER);
    context.model->addItem(localOffset, Types::HpFlashLog, 0, UString("HP flash log"), UString(), info.toString(),
                           data.left(headerSize), data.mid(headerSize), UByteArray(), parent);
    return U_SUCCESS;
}
