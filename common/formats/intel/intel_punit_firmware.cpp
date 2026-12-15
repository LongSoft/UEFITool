/* intel_punit_firmware.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.
 The firmware of the power unit (P-unit) of Intel's Cedarview processors: 8051 code in pages of 1 KB and a
 trailer with its version.
 */

#include "intel_punit_firmware.h"

#include <cstring>
#include <string>
#include <vector>

#include "../../bytereader.h"
#include "../../iteminfo.h"
#include "../../parsercontext.h"
#include "../../types.h"
#include "../../utility.h"
#include "../controllers/controller_firmware.h"
#include "../formats.h"

struct PunitTrailer {
    UINT32 size;
    UString version;
    UString date;
    UString time;
};

// Printable characters from the position up to the one that ends the text, behind which the position is left
static bool readText(const std::string & fields, size_t & position, const char last, UString & text)
{
    const size_t end = fields.find(last, position);
    if (end == std::string::npos || end == position)
        return false;
    for (size_t i = position; i < end; i++) {
        if (fields[i] < ' ' || fields[i] > '~')
            return false;
    }
    text = UString(fields.substr(position, end - position).c_str());
    position = end + 1;
    return true;
}

static bool readFields(const std::string & fields, PunitTrailer & trailer)
{
    size_t position = fields.find_first_not_of('\0');
    if (position == std::string::npos)
        return false;
    if (!readText(fields, position, PUNIT_FIELD_SEPARATOR, trailer.version)
        || !readText(fields, position, '\0', trailer.date)
        || position >= fields.size()
        || fields[position] != PUNIT_FIELD_SEPARATOR)
        return false;
    position++;
    return readText(fields, position, '\0', trailer.time)
        && fields.substr(position) == std::string(1, PUNIT_TRAILER_END);
}

// The code has no header, so its first byte is the only thing to verify besides the trailer
static bool readFirmware(const ByteReader & reader, const UINT32 offset, PunitTrailer & trailer)
{
    const UINT64 start = (UINT64)offset + PUNIT_TRAILER_OFFSET;
    UINT8 firstByte = 0;
    UINT8 sizeHigh = 0;
    UINT8 sizeLow = 0;
    const bool read =
        reader.read(offset, firstByte) && reader.read(start, sizeHigh) && reader.read(start + 1, sizeLow);
    if (!read || firstByte != PUNIT_RESET_JUMP)
        return false;

    const std::string title = std::string(1, PUNIT_FIELD_SEPARATOR) + PUNIT_TITLE;
    const UINT64 titleStart = start + PUNIT_TITLE_OFFSET - 1;
    trailer.size = ((UINT32)sizeHigh << 8) | sizeLow;
    std::vector<char> bytes;
    if (trailer.size <= PUNIT_TITLE_OFFSET + strlen(PUNIT_TITLE)
        || !reader.readArray(titleStart, start + trailer.size - titleStart, bytes))
        return false;
    const std::string text(bytes.begin(), bytes.end());
    return text.compare(0, title.size(), title) == 0 && readFields(text.substr(title.size()), trailer);
}

UINT32 intelPunitFirmwareSize(RawAreaSearch & search, const UINT32 offset)
{
    PunitTrailer trailer;
    return readFirmware(search.reader, offset, trailer) ? PUNIT_TRAILER_OFFSET + trailer.size : 0;
}

USTATUS parseIntelPunitFirmware(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                                const UModelIndex & parent)
{
    TreeModel* model = context.model;
    PunitTrailer trailer;
    if (!readFirmware(ByteReader(data), 0, trailer))
        return U_INVALID_PARAMETER;

    ControllerFirmwareInfo item("Intel P-unit firmware", Types::PowerUnitFirmware,
                                Subtypes::IntelControllerFirmware);
    item.text = UString(PUNIT_CHIP);
    item.info.text("Chip", item.text);
    item.info.text("Version", trailer.version);
    item.info.text("Build date", trailer.date + UString(" ") + trailer.time);
    item.tailSize = trailer.size;
    const UModelIndex index = addControllerFirmware(context, data, localOffset, parent, item);

    // The first page runs where it is loaded, and each of the others in the window behind it when it is called
    const ItemFixedState fixed = fixedStateInRawArea(model, parent);
    for (UINT32 page = 0; page < PUNIT_CODE_PAGES; page++) {
        const UINT32 runsAt = page == 0 ? 0 : PUNIT_OVERLAY_START;
        ItemInfo info;
        info.range("Runs at", runsAt, runsAt + PUNIT_PAGE_SIZE - 1);
        model->addItem(page * PUNIT_PAGE_SIZE, Types::ControllerFirmware, Subtypes::ControllerFirmwarePage,
                       usprintf("Page %u", page), UString(), info.toString(), UByteArray(),
                       data.mid(page * PUNIT_PAGE_SIZE, PUNIT_PAGE_SIZE), UByteArray(), fixed, index);
    }
    return U_SUCCESS;
}
