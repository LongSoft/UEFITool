/* smsc_keyboard_firmware.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of SMSC's firmware of keyboard controllers.
 */

#include "smsc_keyboard_firmware.h"

#include <algorithm>
#include <cstring>
#include <string>

#include "../../bytereader.h"
#include "../../parsercontext.h"
#include "../../types.h"
#include "../../utility.h"
#include "../formats.h"
#include "controller_firmware.h"

// The chip of Samsung's firmware, which names it in a text
#define SMSC_KEYBOARD_CHIP "MEC5004"

// HP's main firmware has a line such as "09/02/09 patek    Copyright 2003 - 2008 by Hewlett-Packard Company"
#define HP_COPYRIGHT_TEXT      "Copyright 2"
#define HP_BUILD_MAX_TEXT_SIZE 32 // In front of the copyright

// The first bytes of the loaders and of Samsung's firmware are the same everywhere
static const UINT8 loaderStart[] = { 0x02, 0xFF, 0x10, 0x00, 0x00, 0x00, 0x00, 0x00,
                                     0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00 };
static const UINT8 loader2Start[] = { 0x12, 0x00, 0x0C, 0x7F, 0xFF, 0x7D, 0xFF, 0x7B,
                                      0x04, 0x12, 0x00, 0x08, 0x7E, 0x00, 0x7F, 0x04 };
static const UINT8 samsungStart[] = { 0x75, 0x81, 0x6F, 0x12, 0xF8, 0x19, 0xE4, 0xF8,
                                      0x90, 0x7F, 0x1D, 0xE0, 0x30, 0xE2, 0x02, 0x80 };

static bool isSamsungFirmware(const SMSC_KEYBOARD_HEADER & header)
{
    return memcmp(header.Code, samsungStart, sizeof(samsungStart)) == 0;
}

static bool isLoader(const SMSC_KEYBOARD_HEADER & header)
{
    if (header.CodeSize == SMSC_KEYBOARD_LOADER_SIZE)
        return memcmp(header.Code, loaderStart, sizeof(loaderStart)) == 0;
    return header.CodeSize == SMSC_KEYBOARD_LOADER2_SIZE
        && memcmp(header.Code, loader2Start, sizeof(loader2Start)) == 0;
}

static bool isMainFirmware(const SMSC_KEYBOARD_HEADER & header)
{
    if (header.CodeSize < SMSC_KEYBOARD_MAIN_MIN_SIZE)
        return false;
    for (UINT32 i = 0; i < SMSC_KEYBOARD_VECTOR_COUNT; i++) {
        const UINT8* vector = header.Code + SMSC_KEYBOARD_FIRST_VECTOR + i * SMSC_KEYBOARD_VECTOR_SIZE;
        const UINT8* end = vector + SMSC_KEYBOARD_VECTOR_SIZE;
        const UINT8* rest = vector + SMSC_KEYBOARD_JUMP_SIZE;
        if (vector[0] != SMSC_KEYBOARD_JUMP || std::count(rest, end, 0) != end - rest)
            return false;
    }
    return true;
}

static bool isCodeSumValid(const ByteReader & reader, const UINT32 offset, const SMSC_KEYBOARD_HEADER & header)
{
    std::vector<UINT8> code;
    if (!reader.readArray((UINT64)offset + SMSC_KEYBOARD_CODE_OFFSET, header.CodeSize, code))
        return false;
    UINT16 sum = 0;
    for (size_t i = 0; i < code.size(); i++)
        sum += code[i];
    return sum == header.CodeChecksum;
}

// None of what tells the firmware apart is long, so the sum of the code has to be right too
UINT32 smscKeyboardFirmwareSize(RawAreaSearch & search, const UINT32 offset)
{
    SMSC_KEYBOARD_HEADER header;
    if (!search.reader.read(offset, header))
        return 0;
    UINT32 size = SMSC_KEYBOARD_CODE_OFFSET + header.CodeSize;
    if (isSamsungFirmware(header)) {
        if (header.CodeSize > SMSC_KEYBOARD_START_MAX_SIZE)
            return 0;
        size = SMSC_KEYBOARD_SAMSUNG_SIZE;
    }
    else if (!isLoader(header) && !isMainFirmware(header)) {
        return 0;
    }
    if (!search.reader.fits(offset, size) || !isCodeSumValid(search.reader, offset, header))
        return 0;
    return size;
}

// The date of HP's line has the month first, and is the last thing with a slash in front of the copyright
static void describeHpBuild(const UByteArray & firmware, ControllerFirmwareInfo & item)
{
    const int end = findText(firmware, HP_COPYRIGHT_TEXT);
    if (end < 0)
        return;
    const int start = std::max(0, end - HP_BUILD_MAX_TEXT_SIZE);
    const std::string line = byteString(firmware.mid(start, end - start));
    // The date is "mm/dd/yy", counted here from its second slash, and the project follows a character behind it
    const size_t monthBack = 5;
    const size_t slashBack = 3;
    const size_t projectAhead = 4;
    const size_t slash = line.rfind('/');
    if (slash == std::string::npos || slash < monthBack || slash + projectAhead > line.size())
        return;
    if (line[slash - slashBack] != '/')
        return;
    const std::string month = line.substr(slash - monthBack, 2);
    const std::string day = line.substr(slash - 2, 2);
    const std::string year = line.substr(slash + 1, 2);
    if ((month + day + year).find_first_not_of("0123456789") != std::string::npos)
        return;
    const UINT32 projectOffset = (UINT32)(slash + projectAhead);
    item.text = printableText(firmware, start + projectOffset, (UINT32)line.size() - projectOffset);
    if (!item.text.isEmpty())
        item.info.text("Project", item.text);
    item.info.text("Build date", UString(("20" + year + "-" + month + "-" + day).c_str()));
}

USTATUS parseSmscKeyboardFirmware(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                                  const UModelIndex & parent)
{
    SMSC_KEYBOARD_HEADER header;
    if (!ByteReader(data).read(0, header))
        return U_INVALID_PARAMETER;
    ControllerFirmwareInfo item("SMSC keyboard controller firmware", Types::KeyboardControllerFirmware,
                                Subtypes::SmscControllerFirmware);
    item.headerSize = SMSC_KEYBOARD_CODE_OFFSET;
    if (findText(data, SMSC_KEYBOARD_CHIP) >= 0) {
        item.text = UString(SMSC_KEYBOARD_CHIP);
        item.info.text("Chip", UString("SMSC ") + item.text);
    }
    describeHpBuild(data, item);

    // The size function has checked the sum, as without it nothing tells the firmware apart
    if (isSamsungFirmware(header)) {
        item.info.size("Start code size", header.CodeSize);
        item.info.checksum("Start code checksum", header.CodeChecksum, header.CodeChecksum, 4);
    }
    else {
        item.info.size("Code size", header.CodeSize);
        item.info.checksum("Code checksum", header.CodeChecksum, header.CodeChecksum, 4);
    }
    addControllerFirmware(context, data, localOffset, parent, item);
    return U_SUCCESS;
}
