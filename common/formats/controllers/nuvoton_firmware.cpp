/* nuvoton_firmware.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of Nuvoton's firmware of embedded controllers.
 */

#include "nuvoton_firmware.h"

#include <cstddef>

#include "../../bytereader.h"
#include "../../messages.h"
#include "../../parsercontext.h"
#include "../../types.h"
#include "../../utility.h"
#include "../../third-party/zlib/zlib.h"
#include "../formats.h"
#include "controller_firmware.h"

// A CRC-32 without its last inversion and with the bits in reverse order
static UINT32 nuvotonChecksum(const UByteArray & data)
{
    const UINT32 crc = ~(UINT32)crc32(0, reinterpret_cast<const Bytef*>(data.constData()), (uInt)data.size());
    const UINT32 bits = 32;
    UINT32 reversed = 0;
    for (UINT32 i = 0; i < bits; i++)
        reversed |= ((crc >> i) & 1) << (bits - 1 - i);
    return reversed;
}

static bool isFirstHeader(const NUVOTON_FIRMWARE_HEADER & header)
{
    return header.Type == NUVOTON_TYPE_CHECKED || header.Type == NUVOTON_TYPE_UNCHECKED;
}

// 0 for an unknown version
static UINT32 newHeaderSize(const NUVOTON_NEW_HEADER & header)
{
    switch (header.Version) {
        case NUVOTON_VERSION_SMALL: return NUVOTON_HEADER_SIZE_SMALL;
        case NUVOTON_VERSION_LARGE: return NUVOTON_HEADER_SIZE_LARGE;
        default:                    return 0;
    }
}

static UINT32 sizeWithHeader(const ByteReader & reader, const UINT32 offset, const UINT32 headerSize,
                             const UINT32 codeSize)
{
    const UINT64 size = (UINT64)headerSize + codeSize;
    if (headerSize == 0 || codeSize < NUVOTON_MIN_CODE_SIZE || !reader.fits(offset, size))
        return 0;
    return (UINT32)size;
}

// The checksum of the header is needed to tell the type that has one apart
UINT32 nuvotonFirmwareSize(RawAreaSearch & search, const UINT32 offset)
{
    NUVOTON_FIRMWARE_HEADER header;
    NUVOTON_NEW_HEADER newHeader;
    if (!search.reader.read(offset, header) || !search.reader.read(offset, newHeader))
        return 0;
    if (!isFirstHeader(header))
        return sizeWithHeader(search.reader, offset, newHeaderSize(newHeader), newHeader.CodeSize);
    const UINT32 checkedSize = offsetof(NUVOTON_FIRMWARE_HEADER, HeaderChecksum);
    if (header.Type == NUVOTON_TYPE_CHECKED
        && nuvotonChecksum(search.data.mid(offset, checkedSize)) != header.HeaderChecksum)
        return 0;
    return sizeWithHeader(search.reader, offset, sizeof(header), header.CodeSize);
}

static void describeHeader(const UINT32 loadAddress, const UINT32 entryPoint, const UINT32 codeSize,
                           ItemInfo & info)
{
    info.hex("Load address", loadAddress, 8);
    info.hex("Entry point", entryPoint, 8);
    info.size("Firmware size", codeSize);
}

static void describeChromeVersion(const UByteArray & code, ControllerFirmwareInfo & item)
{
    CHROME_EC_VERSION version;
    if (!ByteReader(code).read(CHROME_EC_VERSION_OFFSET, version)
        || version.Signature != CHROME_EC_VERSION_SIGNATURE
        || version.Signature2 != CHROME_EC_VERSION_SIGNATURE2)
        return;
    const UString text = fieldText(version.Version, sizeof(version.Version));
    if (!item.text.isEmpty())
        item.text += UString(", ");
    item.text += text;
    item.info.text("Version", text);
}

static bool isCodeChecksumValid(const NUVOTON_FIRMWARE_HEADER & header, const UByteArray & code)
{
    if (header.CheckedStart > header.CheckedEnd || header.CheckedEnd >= (UINT32)code.size())
        return false;
    const UINT32 checkedSize = header.CheckedEnd - header.CheckedStart + 1;
    return nuvotonChecksum(code.mid(header.CheckedStart, checkedSize)) == header.CodeChecksum;
}

USTATUS parseNuvotonFirmware(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                             const UModelIndex & parent)
{
    const ByteReader reader(data);
    NUVOTON_FIRMWARE_HEADER header;
    NUVOTON_NEW_HEADER newHeader;
    if (!reader.read(0, header) || !reader.read(0, newHeader))
        return U_INVALID_PARAMETER;
    ControllerFirmwareInfo item("Nuvoton controller firmware", Types::EmbeddedControllerFirmware,
                                Subtypes::NuvotonControllerFirmware);
    if (!isFirstHeader(header)) {
        item.headerSize = newHeaderSize(newHeader);
        describeHeader(newHeader.LoadAddress, newHeader.EntryPoint, newHeader.CodeSize, item.info);
        addControllerFirmware(context, data, localOffset, parent, item);
        return U_SUCCESS;
    }

    item.headerSize = sizeof(header);
    const UByteArray code = data.mid(sizeof(header));
    describeControllerCode(code, item);
    describeHeader(header.LoadAddress, header.EntryPoint, header.CodeSize, item.info);
    describeChromeVersion(code, item);
    if (header.Type == NUVOTON_TYPE_CHECKED) {
        const bool valid = isCodeChecksumValid(header, code);
        item.info.result("Header checksum", true); // The size function has verified it
        item.info.result("Firmware checksum", valid);
        if (!valid)
            item.addError(ControllerMessages::NuvotonChecksumInvalid, "checksum is invalid");
    }
    addControllerFirmware(context, data, localOffset, parent, item);
    return U_SUCCESS;
}
