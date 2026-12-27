/* insyde_keyboard_firmware.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of the firmware of keyboard controllers in laptops with Insyde's BIOS.
 */

#include "insyde_keyboard_firmware.h"

#include <cstddef>
#include <string>

#include "../../bytereader.h"
#include "../../messages.h"
#include "../../parsercontext.h"
#include "../../types.h"
#include "../../utility.h"
#include "../controllers/controller_firmware.h"
#include "../formats.h"

// Only the copyright tells whose firmware it is
#define INSYDE_COPYRIGHT_TEXT "Insyde Software Corp."

static void describeVendor(const UByteArray & firmware, ControllerFirmwareInfo & item)
{
    if (findText(firmware, INSYDE_COPYRIGHT_TEXT) < 0)
        return;
    item.subtype = Subtypes::InsydeControllerFirmware;
    item.info.text("Vendor", "Insyde");
}

UINT32 keyboardFirmwareSize(RawAreaSearch & search, const UINT32 offset)
{
    KEYBOARD_FIRMWARE_HEADER header;
    if (!search.reader.read(offset, header) || header.CodeWords == 0)
        return 0;
    const UINT32 summedSize = offsetof(KEYBOARD_FIRMWARE_HEADER, HeaderChecksum);
    const UINT64 size = sizeof(header) + (UINT64)header.CodeWords * sizeof(UINT16);
    if (sumOfBytes(search.data.mid(offset, summedSize)) != header.HeaderChecksum
        || !search.reader.fits(offset, size))
        return 0;
    return (UINT32)size;
}

// The project stands between dollar signs, and only firmware that has one has a version too
static void describeProject(const KEYBOARD_FIRMWARE_HEADER & header, const UByteArray & firmware,
                            ControllerFirmwareInfo & item)
{
    const std::string project(header.Project, KEYBOARD_FIRMWARE_PROJECT_SIZE);
    if (project[0] != '$' || project[project.size() - 1] != '$')
        return;
    item.info.text("Project", UString(project.substr(1, project.size() - 2).c_str()));
    const UINT32 versionOffset = offsetof(KEYBOARD_FIRMWARE_HEADER, Version);
    item.text = printableText(firmware, versionOffset, sizeof(header.Version));
    if (!item.text.isEmpty())
        item.info.text("Version", item.text);
}

USTATUS parseKeyboardFirmware(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                              const UModelIndex & parent)
{
    KEYBOARD_FIRMWARE_HEADER header;
    if (!ByteReader(data).read(0, header))
        return U_INVALID_PARAMETER;
    const UByteArray code = data.mid(sizeof(header));
    ControllerFirmwareInfo item("Keyboard controller firmware", Types::KeyboardControllerFirmware,
                                Subtypes::UnknownControllerFirmware);
    item.headerSize = sizeof(header);
    describeVendor(data, item);
    describeProject(header, data, item);
    const UINT32 computed = sumOfBytes(code);
    item.info.hex("Header ID", header.Signature);
    item.info.hex("Flags", header.Flags);
    item.info.size("Code size", (UINT32)code.size());
    item.info.checksum("Code checksum", header.CodeChecksum, computed, 0);
    if (computed != header.CodeChecksum)
        item.addError(ControllerMessages::KeyboardCodeChecksumInvalid, "code checksum is invalid");
    addControllerFirmware(context, data, localOffset, parent, item);
    return U_SUCCESS;
}

// The tables end in front of blank bytes. Without those nothing tells where they end, so the block ends in
// front of the tables
static UINT32 sizeWithTables(const ByteReader & reader, const UINT32 offset, const UINT32 size)
{
    UINT32 blank = 0;
    UINT8 last = 0;
    for (UINT32 i = 0; i < INSYDE_KEYBOARD_MAX_TABLES_SIZE + INSYDE_KEYBOARD_BLANK_SIZE; i++) {
        UINT8 value = 0;
        if (!reader.read((UINT64)offset + size + i, value))
            break;
        if (value != ERASED_BYTE && value != 0)
            blank = 0;
        else if (value == last)
            blank++;
        else
            blank = 1;
        last = value;
        if (blank == INSYDE_KEYBOARD_BLANK_SIZE)
            return size + i + 1 - blank;
    }
    return size;
}

UINT32 insydeKeyboardBlockSize(RawAreaSearch & search, const UINT32 offset)
{
    INSYDE_KEYBOARD_HEADER header;
    if (!search.reader.read(offset, header) || header.Zero != 0 || header.One != 1 || header.Four != 4)
        return 0;
    if (header.Size <= sizeof(header) || !search.reader.fits(offset, header.Size))
        return 0;
    return sizeWithTables(search.reader, offset, header.Size);
}

USTATUS parseInsydeKeyboardBlock(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                                 const UModelIndex & parent)
{
    INSYDE_KEYBOARD_HEADER header;
    if (!ByteReader(data).read(0, header))
        return U_INVALID_PARAMETER;
    const UINT32 start = offsetof(INSYDE_KEYBOARD_HEADER, Zero);
    const UINT8 sum = (UINT8)sumOfBytes(data.mid(start, header.Size - start));
    const UINT8 computed = (UINT8)(header.Checksum - sum);
    ControllerFirmwareInfo item("Keyboard controller firmware", Types::KeyboardControllerFirmware,
                                Subtypes::UnknownControllerFirmware);
    describeVendor(data, item);
    item.info.size("Checked size", header.Size);
    item.info.checksum("Checksum", header.Checksum, computed, 2);
    if (computed != header.Checksum)
        item.addError(ControllerMessages::InsydeChecksumInvalid, "checksum is invalid");
    addControllerFirmware(context, data, localOffset, parent, item);
    return U_SUCCESS;
}
