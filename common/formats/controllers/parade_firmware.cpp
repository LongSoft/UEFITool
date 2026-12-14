/* parade_firmware.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of the firmware of Parade's USB4 retimers.
 */

#include "parade_firmware.h"

#include <string>

#include "../../bytereader.h"
#include "../../parsercontext.h"
#include "../../types.h"
#include "../../utility.h"
#include "../formats.h"
#include "controller_firmware.h"

UINT32 paradeFirmwareSize(RawAreaSearch & search, const UINT32 offset)
{
    const UByteArray start(PARADE_CODE_START);
    const std::string chipPrefix(PARADE_CHIP_PREFIX);
    PARADE_TEXTS texts;
    if (search.data.mid(offset, start.size()) != start
        || !search.reader.read((UINT64)offset + PARADE_TEXT_OFFSET, texts)
        || std::string(texts.Project, chipPrefix.size()) != chipPrefix
        || !search.reader.fits(offset, PARADE_FIRMWARE_SIZE))
        return 0;
    return PARADE_FIRMWARE_SIZE;
}

USTATUS parseParadeFirmware(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                            const UModelIndex & parent)
{
    PARADE_TEXTS texts;
    if (!ByteReader(data).read(PARADE_TEXT_OFFSET, texts))
        return U_INVALID_PARAMETER;
    const std::string project(texts.Project, sizeof(texts.Project));
    ControllerFirmwareInfo item("Parade USB4 retimer firmware", Types::UsbcControllerFirmware,
                                Subtypes::ParadeControllerFirmware);
    item.text = fieldText(project.data(), std::min(project.find(' '), project.size()));
    item.info.text("Chip", item.text);
    item.info.text("Customer", fieldText(texts.Customer, sizeof(texts.Customer)));
    item.info.text("Loader", fieldText(texts.Loader, sizeof(texts.Loader)));
    item.info.text("Project", fieldText(texts.Project, sizeof(texts.Project)));
    addControllerFirmware(context, data, localOffset, parent, item);
    return U_SUCCESS;
}
