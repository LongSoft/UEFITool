/* ite_firmware.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of ITE's firmware of embedded controllers and Super I/O chips.
 */

#include "ite_firmware.h"

#include <algorithm>

#include "../../bytereader.h"
#include "../../parsercontext.h"
#include "../../rawarea.h"
#include "../../types.h"
#include "../../utility.h"
#include "../formats.h"
#include "controller_firmware.h"

// What the names of Super I/O chips have in them
#define ITE_SUPER_IO_NAME "-ESIO"

// Firmware for the 8051 starts with a jump or with one of a few other instructions
static bool isCodeStart(const UINT8 start)
{
    static const UINT8 starts[] = { 0x01, 0x02, 0x21, 0xC5 };
    return std::find(starts, starts + sizeof(starts), start) != starts + sizeof(starts);
}

static bool isJumpTable(const ByteReader & reader, const UINT32 offset)
{
    for (UINT32 i = 0; i < ITE_JUMP_TABLE_MIN_ENTRIES; i++) {
        UINT8 start = 0;
        if (!reader.read((UINT64)offset + i * sizeof(UINT32), start) || start != ITE_JUMP_TABLE_ENTRY_START)
            return false;
    }
    return true;
}

static bool isMarker(const ITE_MARKER & marker)
{
    if (marker.Signature3 != ITE_MARKER_SIGNATURE3 && marker.Signature3 != ITE_MARKER_SIGNATURE3_2)
        return false;
    return marker.Signature == ITE_MARKER_SIGNATURE
        && marker.Signature2 == ITE_MARKER_SIGNATURE2
        && marker.Signature4 == ITE_MARKER_SIGNATURE4
        && marker.Signature5 == ITE_MARKER_SIGNATURE5;
}

// Where the marker stands in the firmware, or 0 if there is none
static UINT32 markerOffset(const ByteReader & reader, const UINT32 offset)
{
    UINT8 start = 0;
    UINT32 markerPlace = ITE_MARKER_OFFSET;
    if (isJumpTable(reader, offset))
        markerPlace = ITE_MARKER_OFFSET2;
    else if (!reader.read(offset, start) || !isCodeStart(start))
        return 0;
    ITE_MARKER marker;
    if (!reader.read((UINT64)offset + markerPlace, marker) || !isMarker(marker))
        return 0;
    return markerPlace;
}

static bool readCodeHeader(const ByteReader & reader, const UINT64 marker, ITE_CODE_HEADER & header)
{
    return reader.read(marker + ITE_CODE_HEADER_OFFSET, header) && header.Signature == ITE_CODE_HEADER_SIGNATURE;
}

// Where firmware that doesn't state its size can end at most, which is where the next item starts. That can be
// more of such firmware, of which only the place counts, so this goes no deeper
static UINT32 findNextItem(RawAreaSearch & search, const UINT32 offset, const UINT32 marker)
{
    const UINT32 dataSize = (UINT32)search.data.size();
    if (search.placeOnly)
        return dataSize;
    RawAreaSearch placeSearch(search.context, search.data, search.index);
    placeSearch.placeOnly = true;
    UINT32 searchOffset = offset + marker + ITE_MIN_SIZE_BEHIND_MARKER;
    for (UINT32 i = 0; i <= ITE_MAX_INNER_FIRMWARE; i++) {
        RawAreaItem next;
        if (findNextRawAreaItem(search.context, placeSearch, searchOffset, next) != U_SUCCESS)
            return dataSize;
        const bool isAligned = (next.offset - offset) % ITE_FIRMWARE_ALIGNMENT == 0;
        if (!isControllerFirmware(next.type) || isAligned || i == ITE_MAX_INNER_FIRMWARE)
            return next.offset;
        searchOffset = next.offset + next.size;
    }
    return dataSize;
}

// Whether the record that names a chip of this vendor stands at the offset
static bool readChipRecord(const ByteReader & reader, const UINT64 offset, ITE_CHIP_RECORD & record)
{
    return reader.read(offset, record)
        && memcmp(record.Signature, ITE_CHIP_RECORD_SIGNATURE, sizeof(record.Signature)) == 0
        && record.Vendor == ITE_CHIP_RECORD_VENDOR
        && memcmp(record.Chip, ITE_CHIP_RECORD_NAME, strlen(ITE_CHIP_RECORD_NAME)) == 0;
}

static bool isBlankBank(const UByteArray & data, const UINT64 bank, const UINT32 end)
{
    return isBlankData(data.mid((int)bank, (int)std::min((UINT64)ITE_BANK_SIZE, end - bank)));
}

// The controller reads whole banks, so the firmware ends in front of the first blank one. It goes on behind blank
// banks if the next one starts with the record of the chip
static UINT32 sizeUpToBlankBank(const UByteArray & data, const UINT32 offset, const UINT32 end)
{
    const ByteReader reader(data);
    UINT64 blankBank = offset;
    bool isBehindBlank = false;
    for (UINT64 bank = offset; bank < end; bank += ITE_BANK_SIZE) {
        if (isBlankBank(data, bank, end)) {
            if (!isBehindBlank)
                blankBank = bank;
            isBehindBlank = true;
            continue;
        }
        ITE_CHIP_RECORD record;
        if (isBehindBlank && !readChipRecord(reader, bank, record))
            return (UINT32)(blankBank - offset);
        isBehindBlank = false;
    }
    if (isBehindBlank)
        return (UINT32)(blankBank - offset);
    return end - offset;
}

UINT32 iteFirmwareSize(RawAreaSearch & search, const UINT32 offset)
{
    const UINT32 marker = markerOffset(search.reader, offset);
    if (marker == 0)
        return 0;
    ITE_CODE_HEADER header = { };
    if (!readCodeHeader(search.reader, (UINT64)offset + marker, header))
        return sizeUpToBlankBank(search.data, offset, findNextItem(search, offset, marker));
    UINT64 size = header.CodeOffset;
    if (size == 0)
        size = (UINT64)header.CodeSize + header.SignatureSize;
    if (!search.reader.fits(offset, size))
        return 0;
    return (UINT32)size;
}

static void describeSignature(const UByteArray & firmware, const ITE_CODE_HEADER & header,
                              ControllerFirmwareInfo & item)
{
    const UINT32 keySize = header.Type == ITE_TYPE_RSA_4096 ? ITE_RSA_4096_SIZE : ITE_RSA_2048_SIZE;
    const UINT32 signatureSize = std::min((UINT32)header.SignatureSize, keySize);
    item.tailSize = header.SignatureSize;
    item.info.size("Code size", header.CodeSize);
    item.addKey("RSA signature", byteString(firmware.mid(header.CodeSize, signatureSize)));
    item.results.notVerified("Signature", "the firmware doesn't hold the key");
}

static void describeChipRecord(const UByteArray & firmware, ItemInfo & info)
{
    const UByteArray signature(ITE_CHIP_RECORD_SIGNATURE);
    const ByteReader reader(firmware);
    for (int offset = (int)firmware.indexOf(signature); offset >= 0;
         offset = (int)firmware.indexOf(signature, offset + 1)) {
        ITE_CHIP_RECORD record;
        if (!readChipRecord(reader, (UINT64)offset, record))
            continue;
        const UINT32 chipOffset = (UINT32)offset + (UINT32)offsetof(ITE_CHIP_RECORD, Chip);
        info.text("Chip in the $JIG$ record", printableText(firmware, chipOffset, sizeof(record.Chip)));
        info.hex("Record offset", (UINT32)offset);
        return;
    }
}

USTATUS parseIteFirmware(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                         const UModelIndex & parent)
{
    const ByteReader reader(data);
    const UINT32 marker = markerOffset(reader, 0);
    if (marker == 0)
        return U_INVALID_PARAMETER;
    ITE_CODE_HEADER header = { };
    const bool hasHeader = readCodeHeader(reader, marker, header);
    const UINT32 nameOffset = marker + (UINT32)sizeof(ITE_MARKER);
    const UINT32 nameSize = hasHeader ? ITE_NAME_SIZE : ITE_LONG_NAME_SIZE;
    ControllerFirmwareInfo item("ITE controller firmware", Types::EmbeddedControllerFirmware,
                                Subtypes::IteControllerFirmware);
    item.text = printableText(data, nameOffset, nameSize);
    if (!item.text.isEmpty())
        item.info.text("Firmware name", item.text);
    if (findText(data.mid(nameOffset, ITE_NAME_SIZE), ITE_SUPER_IO_NAME) >= 0)
        item.type = Types::SuperIoFirmware;

    if (!hasHeader) {
        item.info.text("Size", "not stated in the firmware");
    }
    else if (header.CodeOffset != 0) {
        item.subtype = Subtypes::ControllerFirmwareLoader;
        item.info.text("Kind", "Loader");
        item.info.hex("Code offset", header.CodeOffset);
        item.info.size("Code size", header.CodeSize);
        item.info.hex("Signature offset", header.SignatureSize);
    }
    else {
        describeSignature(data, header, item);
    }
    describeChipRecord(data, item.info);
    addControllerFirmware(context, data, localOffset, parent, item);
    return U_SUCCESS;
}
