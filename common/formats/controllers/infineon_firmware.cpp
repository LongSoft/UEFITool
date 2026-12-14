/* infineon_firmware.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of the firmware of Infineon's USB-C controllers.
 */

#include "infineon_firmware.h"

#include <cstddef>

#include "../../bytereader.h"
#include "../../parsercontext.h"
#include "../../types.h"
#include "../../utility.h"
#include "../formats.h"
#include "controller_firmware.h"

static bool isInfineonFirmware(const ByteReader & reader, const UINT64 offset)
{
    INFINEON_FIRMWARE_HEADER header;
    return reader.read(offset, header)
        && header.Signature == INFINEON_FIRMWARE_SIGNATURE
        && header.Signature2 == INFINEON_FIRMWARE_SIGNATURE2
        && header.Signature3 == INFINEON_FIRMWARE_SIGNATURE3;
}

// Whether the footer at the offset is the one of firmware that starts at this address
static bool readFooter(const ByteReader & reader, const UINT64 offset, const UINT32 start,
                       INFINEON_FIRMWARE_FOOTER & footer)
{
    if (!reader.read(offset, footer)
        || footer.Signature != INFINEON_FOOTER_SIGNATURE
        || footer.Start != start
        || footer.Size > INFINEON_FIRMWARE_MAX_SIZE)
        return false;
    return footer.CodeStart == (UINT64)start + INFINEON_CODE_OFFSET
        && footer.Size == (UINT64)footer.CodeSize + INFINEON_CODE_OFFSET;
}

static void addFooterInfo(ItemInfo & info, const UByteArray & data, const UINT32 firmwareOffset,
                          const INFINEON_FIRMWARE_FOOTER & footer)
{
    const UINT32 vendorOffset = firmwareOffset + (UINT32)offsetof(INFINEON_FIRMWARE_HEADER, Vendor);
    info.text("Vendor", printableText(data, vendorOffset, sizeof(INFINEON_FIRMWARE_HEADER::Vendor)));
    info.hex("Start address", footer.Start);
    info.size("Code size", footer.CodeSize);
    info.size("Firmware size", footer.Size);
    info.number("Firmware index", footer.Index);
}

// Nothing tells how far behind the firmware its footer stands. The search ends at the next firmware
UINT32 infineonFirmwareSize(RawAreaSearch & search, const UINT32 offset)
{
    const ByteReader & reader = search.reader;
    UINT32 start = 0;
    if (!reader.read(offset, start) || !isInfineonFirmware(reader, (UINT64)offset + sizeof(start)))
        return 0;
    INFINEON_FIRMWARE_FOOTER footer;
    UINT32 value = 0;
    for (UINT32 i = sizeof(start) + sizeof(INFINEON_FIRMWARE_HEADER); i < INFINEON_FIRMWARE_MAX_SIZE;
         i += sizeof(value)) {
        const UINT64 place = (UINT64)offset + i;
        if (!reader.read(place, value) || isInfineonFirmware(reader, place))
            return 0;
        if (value == start + INFINEON_CODE_OFFSET && readFooter(reader, place, start, footer) && footer.Size <= i)
            return i + (UINT32)sizeof(footer);
    }
    return 0;
}

USTATUS parseInfineonFirmware(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                              const UModelIndex & parent)
{
    INFINEON_FIRMWARE_FOOTER footer;
    const UINT64 size = (UINT64)data.size();
    if (size < sizeof(footer) || !ByteReader(data).read(size - sizeof(footer), footer))
        return U_INVALID_PARAMETER;
    ControllerFirmwareInfo item("Infineon USB-C controller firmware", Types::UsbcControllerFirmware,
                                Subtypes::InfineonControllerFirmware);
    item.tailSize = sizeof(footer);
    addFooterInfo(item.info, data, sizeof(UINT32), footer);
    addControllerFirmware(context, data, localOffset, parent, item);
    return U_SUCCESS;
}

struct InfineonFlash {
    UINT32 size;
    INFINEON_FIRMWARE_FOOTER first;
    INFINEON_FIRMWARE_FOOTER second;
};

// Both firmwares lie in the flash in the order of their footers, and in front of these
static bool readFlash(const ByteReader & reader, const UINT32 offset, const UINT32 size, const UINT32 firmware,
                      InfineonFlash & flash)
{
    const UINT64 end = (UINT64)offset + size;
    const UINT64 secondFooter = end - INFINEON_FLASH_SECOND_FOOTER;
    INFINEON_FIRMWARE_FOOTER footer;
    if (!isInfineonFirmware(reader, (UINT64)offset + firmware)
        || !readFooter(reader, end - INFINEON_FLASH_FIRST_FOOTER, firmware, flash.first)
        || !reader.read(secondFooter, footer)
        || !readFooter(reader, secondFooter, footer.Start, flash.second))
        return false;
    flash.size = size;
    return isInfineonFirmware(reader, (UINT64)offset + footer.Start)
        && (UINT64)flash.first.Start + flash.first.Size <= footer.Start
        && (UINT64)footer.Start + footer.Size <= size - INFINEON_FLASH_SECOND_FOOTER;
}

static bool findFlash(const ByteReader & reader, const UINT32 offset, InfineonFlash & flash)
{
    return readFlash(reader, offset, INFINEON_FLASH_SIZE, INFINEON_FLASH_FIRMWARE, flash)
        || readFlash(reader, offset, INFINEON_FLASH_SIZE_SMALL, INFINEON_FLASH_FIRMWARE_SMALL, flash);
}

UINT32 infineonFlashSize(RawAreaSearch & search, const UINT32 offset)
{
    InfineonFlash flash;
    if (!findFlash(search.reader, offset, flash) || !search.reader.fits(offset, flash.size))
        return 0;
    return flash.size;
}

USTATUS parseInfineonFlash(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                           const UModelIndex & parent)
{
    InfineonFlash flash;
    if (!findFlash(ByteReader(data), 0, flash))
        return U_INVALID_PARAMETER;
    ControllerFirmwareInfo item("Infineon USB-C controller flash", Types::UsbcControllerFirmware,
                                Subtypes::InfineonControllerFirmware);
    const UINT32 vendorOffset = flash.second.Start + (UINT32)offsetof(INFINEON_FIRMWARE_HEADER, Vendor);
    item.info.text("Vendor", printableText(data, vendorOffset, sizeof(INFINEON_FIRMWARE_HEADER::Vendor)));
    item.tailSize = INFINEON_FLASH_SECOND_FOOTER;
    const UModelIndex index = addControllerFirmware(context, data, localOffset, parent, item);

    TreeModel* model = context.model;
    const ItemFixedState fixed = fixedStateInRawArea(model, parent);
    model->addItem(0, item.type, item.subtype, UString("Boot code"), UString(), UString(), UByteArray(),
                   data.left(flash.first.Start), UByteArray(), fixed, index);
    UINT32 partsEnd = flash.first.Start;
    const INFINEON_FIRMWARE_FOOTER* const footers[] = { &flash.first, &flash.second };
    for (size_t i = 0; i < 2; i++) {
        const INFINEON_FIRMWARE_FOOTER & footer = *footers[i];
        if (footer.Start > partsEnd)
            addPadding(model, partsEnd, data.mid(partsEnd, footer.Start - partsEnd), index);
        ItemInfo info;
        addFooterInfo(info, data, footer.Start, footer);
        model->addItem(footer.Start, item.type, item.subtype, UString("Infineon USB-C controller firmware"),
                       UString(), info.toString(), UByteArray(), data.mid(footer.Start, footer.Size), UByteArray(),
                       fixed, index);
        partsEnd = footer.Start + footer.Size;
    }
    const UINT32 bodySize = flash.size - INFINEON_FLASH_SECOND_FOOTER;
    if (partsEnd < bodySize)
        addPadding(model, partsEnd, data.mid(partsEnd, bodySize - partsEnd), index);
    return U_SUCCESS;
}
