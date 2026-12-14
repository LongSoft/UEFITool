/* intel_bios_id.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of the BIOS ID.
 */

#include "intel_bios_id.h"

#include <string>

#include "../../bytereader.h"
#include "../../iteminfo.h"
#include "../../parsercontext.h"
#include "../../types.h"
#include "../../utility.h"
#include "../formats.h"

// The fields at the end of the text, each with a dot in front of it. What is in front of them names the board
static const size_t OEM_LENGTH = 3;
static const size_t VERSION_LENGTH = 4;
static const size_t BUILD_LENGTH = 3;
static const size_t BUILD_TIME_LENGTH = 10;

// The text behind the signature at the offset, or an empty one if it has no end or holds anything but characters
static std::string readText(const ByteReader & reader, const UINT32 offset)
{
    std::string text;
    CHAR16 character = 0;
    UINT64 at = (UINT64)offset + sizeof(UINT64);
    while (reader.read(at, character) && character != 0) {
        if (character < ' ' || character > '~' || text.size() == INTEL_BIOS_ID_MAX_LENGTH)
            return std::string();
        text += (char)character;
        at += sizeof(character);
    }
    return reader.fits(at, sizeof(character)) ? text : std::string();
}

UINT32 intelBiosIdSize(RawAreaSearch & search, const UINT32 offset)
{
    UINT64 signature = 0;
    if (!search.reader.read(offset, signature))
        return 0;
    if (signature != INTEL_BIOS_ID_SIGNATURE
        && signature != DELL_BIOS_ID_SIGNATURE
        && signature != DELL_BIOS_ID_SECOND_SIGNATURE)
        return 0;
    const std::string text = readText(search.reader, offset);
    if (text.empty())
        return 0;
    return (UINT32)(sizeof(signature) + (text.size() + 1) * sizeof(CHAR16));
}

// Takes the last field with its dot off the text. An empty field says that the text has another form
static std::string takeField(std::string & text, const size_t size)
{
    if (text.size() <= size || text[text.size() - size - 1] != '.')
        return std::string();
    const std::string field = text.substr(text.size() - size);
    text.resize(text.size() - size - 1);
    return field.find('.') == std::string::npos ? field : std::string();
}

// The time has two digits each for year, month, day, hour and minute
static void addBuildTime(const std::string & time, ItemInfo & info)
{
    UINT8 numbers[BUILD_TIME_LENGTH / 2] = { };
    for (size_t i = 0; i < time.size(); i++) {
        if (time[i] < '0' || time[i] > '9')
            return;
        numbers[i / 2] = (UINT8)((numbers[i / 2] << 4) | (time[i] - '0'));
    }
    const UINT8 month = numbers[1];
    const UINT8 day = numbers[2];
    const UINT8 hour = numbers[3];
    const UINT8 minute = numbers[4];
    const UINT8 lastHour = 0x23;
    const UINT8 lastMinute = 0x59;
    const bool isDate = isBcd(month, 0x01, 0x12) && isBcd(day, 0x01, 0x31);
    if (isDate && isBcd(hour, 0, lastHour) && isBcd(minute, 0, lastMinute))
        info.text("Build time", usprintf("%02X.%02X.20%02X %02X:%02X", day, month, numbers[0], hour, minute));
}

static void addFields(std::string text, ItemInfo & info)
{
    const std::string time = takeField(text, BUILD_TIME_LENGTH);
    const std::string build = takeField(text, BUILD_LENGTH);
    const std::string version = takeField(text, VERSION_LENGTH);
    const std::string oem = takeField(text, OEM_LENGTH);
    const std::string board = text.substr(0, text.find('.'));
    const bool hasVersion = !oem.empty() && !version.empty() && !build.empty();
    if (board.empty() || !hasVersion || time.empty())
        return;
    info.text("Board", UString(board.c_str()));
    info.text("OEM", UString(oem.c_str()));
    info.text("Version", UString(version.c_str()));
    info.text("Build", UString(build.c_str()));
    addBuildTime(time, info);
}

USTATUS parseIntelBiosId(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                         const UModelIndex & parent)
{
    // Spaces in front of a short board name fill its field
    std::string text = readText(ByteReader(data), 0);
    text.erase(0, text.find_first_not_of(' '));
    const UString shownText(text.c_str());
    ItemInfo info;
    info.text("BIOS ID", shownText);
    addFields(text, info);
    context.model->addItem(localOffset, Types::BiosId, 0, UString("BIOS ID"), shownText, info.lines(), data,
                           UByteArray(), UByteArray(), fixedStateInRawArea(context.model, parent), parent);
    return U_SUCCESS;
}
