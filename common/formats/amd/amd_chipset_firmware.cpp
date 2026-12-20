/* amd_chipset_firmware.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parsers of the firmware of AMD's chipsets and of the controllers in them.
 */

#include "amd_chipset_firmware.h"

#include <cstddef>
#include <sstream>
#include <string>

#include "../../bytereader.h"
#include "../../messages.h"
#include "../../parsercontext.h"
#include "../../types.h"
#include "../../utility.h"
#include "../controllers/controller_firmware.h"
#include "../formats.h"

UINT32 amdImcFirmwareSize(RawAreaSearch & search, const UINT32 offset)
{
    const UByteArray marker(AMD_IMC_MARKER);
    if (!search.reader.fits(offset, AMD_IMC_SIZE)
        || search.data.mid(offset + AMD_IMC_MARKER_OFFSET, marker.size()) != marker)
        return 0;
    return AMD_IMC_SIZE;
}

// The text is "KABINI 2013-02-01 Revision: 1.0.3"
static void describeImcText(const UByteArray & firmware, ControllerFirmwareInfo & item)
{
    const std::string field = byteString(firmware.mid(AMD_IMC_TEXT_OFFSET, AMD_IMC_TEXT_SIZE));
    std::istringstream words(field.substr(0, field.find('\0')));
    std::string chip;
    std::string date;
    std::string label;
    std::string revision;
    words >> chip >> date >> label >> revision;
    if (revision.empty() || label != "Revision:")
        return;
    item.text = UString((chip + " " + revision).c_str());
    item.info.text("Chip", UString(chip.c_str()));
    item.info.text("Date", UString(date.c_str()));
    item.info.text("Revision", UString(revision.c_str()));
}

USTATUS parseAmdImcFirmware(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                            const UModelIndex & parent)
{
    ControllerFirmwareInfo item("AMD IMC firmware", Types::EmbeddedControllerFirmware,
                                Subtypes::AmdControllerFirmware);
    describeImcText(data, item);
    const bool valid = (UINT8)sumOfBytes(data) == 0;
    item.info.result("Checksum", valid);
    if (!valid)
        item.addError(ControllerMessages::AmdImcChecksumInvalid, "checksum is invalid");
    addControllerFirmware(context, data, localOffset, parent, item);
    return U_SUCCESS;
}

static bool readXhciHeader(const ByteReader & reader, const UINT64 offset, AMD_XHCI_HEADER & header)
{
    if (!reader.read(offset, header) || header.Magic != AMD_XHCI_MAGIC)
        return false;
    if (header.SignatureOffset != AMD_XHCI_OFFSET && header.SignatureOffset != AMD_XHCI_OFFSET2)
        return false;
    UINT32 signature = 0;
    UINT16 signature2 = 0;
    const UINT64 signatureOffset = offset + header.SignatureOffset;
    return reader.read(signatureOffset, signature)
        && reader.read(signatureOffset + sizeof(signature), signature2)
        && signature == AMD_XHCI_SIGNATURE
        && signature2 == AMD_XHCI_SIGNATURE2;
}

UINT32 amdXhciFirmwareSize(RawAreaSearch & search, const UINT32 offset)
{
    AMD_XHCI_HEADER header;
    if (!readXhciHeader(search.reader, offset, header))
        return 0;
    const UINT32 size = (UINT32)header.SignatureOffset + AMD_XHCI_CODE_OFFSET + header.CodeSize;
    if (!search.reader.fits(offset, size))
        return 0;
    return size;
}

UINT32 amdXhciPartsSize(RawAreaSearch & search, const UINT32 offset)
{
    UINT32 signature = 0;
    if (!search.reader.read(offset, signature)
        || signature != AMD_XHCI_FIRST_PART
        || !search.reader.fits(offset, AMD_XHCI_FIRST_PART_SIZE))
        return 0;
    const UINT32 size = amdXhciFirmwareSize(search, offset + AMD_XHCI_FIRST_PART_SIZE);
    if (size == 0)
        return 0;
    return AMD_XHCI_FIRST_PART_SIZE + size;
}

static USTATUS addXhciFirmware(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                               const UModelIndex & parent, const UINT32 headerOffset)
{
    AMD_XHCI_HEADER header;
    if (!readXhciHeader(ByteReader(data), headerOffset, header))
        return U_INVALID_PARAMETER;
    const UINT32 partCount = headerOffset == 0 ? 1 : 2;
    ControllerFirmwareInfo item("AMD xHCI firmware", Types::UsbControllerFirmware,
                                Subtypes::AmdControllerFirmware);
    item.info.number("Number of parts", partCount);
    item.info.size("Code size", header.CodeSize);
    addControllerFirmware(context, data, localOffset, parent, item);
    return U_SUCCESS;
}

USTATUS parseAmdXhciFirmware(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                             const UModelIndex & parent)
{
    return addXhciFirmware(context, data, localOffset, parent, 0);
}

USTATUS parseAmdXhciParts(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                          const UModelIndex & parent)
{
    return addXhciFirmware(context, data, localOffset, parent, AMD_XHCI_FIRST_PART_SIZE);
}

UINT32 amdPromontoryFirmwareSize(RawAreaSearch & search, const UINT32 offset)
{
    AMD_PROMONTORY_HEADER header;
    if (!search.reader.read(offset, header)
        || (header.Size != AMD_PROMONTORY_SIZE && header.Size != AMD_PROMONTORY_SIZE2)
        || std::string(header.ChipSuffix, sizeof(header.ChipSuffix)) != AMD_PROMONTORY_SUFFIX)
        return 0;
    const bool isChipName = fieldText(header.Chip, sizeof(header.Chip)).length() == (int)sizeof(header.Chip)
        && std::string(header.Chip, sizeof(header.Chip)).find(' ') == std::string::npos;
    if (!isChipName || !search.reader.fits(offset, header.Size))
        return 0;
    return header.Size;
}

USTATUS parseAmdPromontoryFirmware(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                                   const UModelIndex & parent)
{
    AMD_PROMONTORY_HEADER header;
    if (!ByteReader(data).read(0, header))
        return U_INVALID_PARAMETER;
    ControllerFirmwareInfo item("AMD Promontory firmware", Types::ChipsetFirmware,
                                Subtypes::AmdControllerFirmware);
    item.text = fieldText(header.Chip, sizeof(header.Chip));
    item.info.text("Chip", item.text);
    const bool isDate = isBcd(header.Date[0], 0x00, BCD_LAST_BYTE)
        && isBcd(header.Date[1], 0x01, BCD_LAST_MONTH)
        && isBcd(header.Date[2], 0x01, BCD_LAST_DAY);
    if (isDate)
        item.info.text("Date", usprintf("%02X.%02X.20%02X", header.Date[2], header.Date[1], header.Date[0]));
    UINT32 codeSize = AMD_PROMONTORY_CODE_SIZE;
    if (header.Size == AMD_PROMONTORY_SIZE2)
        codeSize = AMD_PROMONTORY_CODE_SIZE2;
    const UINT32 computed = sumOfBytes(data.mid(offsetof(AMD_PROMONTORY_HEADER, Unknown), codeSize));
    item.info.checksum("Checksum", header.Checksum, computed, 8);
    if (computed != header.Checksum)
        item.addError(ControllerMessages::AmdPromontoryChecksumInvalid, "checksum is invalid");
    addControllerFirmware(context, data, localOffset, parent, item);
    return U_SUCCESS;
}
