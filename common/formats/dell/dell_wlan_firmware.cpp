/* dell_wlan_firmware.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of Dell's packed Wi-Fi firmware, called through the table of formats.
 */

#include "dell_wlan_firmware.h"

#include "../../bytereader.h"
#include "../../iteminfo.h"
#include "../../messages.h"
#include "../../parsercontext.h"
#include "../../types.h"
#include "../../utility.h"
#include "../formats.h"

UINT32 dellWlanFirmwareSize(RawAreaSearch & search, const UINT32 offset)
{
    const ByteReader & reader = search.reader;
    DELL_WLAN_FIRMWARE_HEADER header;
    if (!reader.read(offset, header) || header.CompressedSize == 0)
        return 0;
    if (header.UncompressedSize == 0 || header.UncompressedSize > DELL_WLAN_FIRMWARE_MAX_UNPACKED)
        return 0;
    const UINT64 streamOffset = (UINT64)offset + sizeof(header);
    if (!reader.fits(streamOffset, header.CompressedSize) || !isXzStream(reader, streamOffset))
        return 0;
    return sizeof(header) + header.CompressedSize;
}

// Shows what the unpacked data are, if they are Intel's firmware, and returns its description
static UString addIntelInfo(const UByteArray & unpacked, ItemInfo & info)
{
    INTEL_WLAN_FIRMWARE_HEADER firmware;
    if (!ByteReader(unpacked).read(0, firmware)
        || firmware.Zero != 0
        || firmware.Signature != INTEL_WLAN_FIRMWARE_SIGNATURE)
        return UString();
    const UString description = fieldText(firmware.Description, sizeof(firmware.Description));
    info.text("Contents", UString("Intel Wi-Fi firmware"));
    info.text("Description", description);
    info.number("Firmware version", firmware.Version);
    return description;
}

USTATUS parseDellWlanFirmware(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                              const UModelIndex & parent)
{
    TreeModel* model = context.model;
    DELL_WLAN_FIRMWARE_HEADER header;
    if (!ByteReader(data).read(0, header))
        return U_INVALID_PARAMETER;

    const UByteArray stream = data.mid(sizeof(header));
    UByteArray unpacked;
    const bool isSkipped = context.unpackingStopped;
    const bool isUnpacked = !isSkipped
        && xzDecompress(stream, unpacked) == U_SUCCESS
        && (UINT64)unpacked.size() == header.UncompressedSize;

    ItemInfo info;
    info.hex("Unknown 1", header.Unknown1);
    info.hex("Unknown 2", header.Unknown2);
    info.text("Compression algorithm", compressionTypeToUString(COMPRESSION_ALGORITHM_XZ));
    info.size("Uncompressed size", header.UncompressedSize);
    UString text;
    if (isUnpacked)
        text = addIntelInfo(unpacked, info);
    const UModelIndex index =
        model->addItem(localOffset, Types::DellWlanFirmware, 0, UString("Dell WLAN firmware"), text,
                       info.toString(), data.left(sizeof(header)), stream, UByteArray(), parent);
    model->setPacking(index, COMPRESSION_ALGORITHM_XZ);
    if (isUnpacked)
        context.parseUnpackedData(index, unpacked, COMPRESSION_ALGORITHM_XZ);
    else if (!isSkipped)
        context.msgError(DellMessages::WlanFirmwareUnpackFailed,
                         UString("Dell WLAN firmware can't be unpacked to the size its header gives"), index);
    return U_SUCCESS;
}
