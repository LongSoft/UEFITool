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
#include "../../messagenumbers.h"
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

USTATUS parseDellWlanFirmware(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                              const UModelIndex & parent)
{
    TreeModel* model = context.model;
    DELL_WLAN_FIRMWARE_HEADER header;
    if (!ByteReader(data).read(0, header))
        return U_INVALID_PARAMETER;

    const UByteArray stream = data.mid(sizeof(header));
    UByteArray unpacked;
    const bool isUnpacked =
        xzDecompress(stream, unpacked) == U_SUCCESS && (UINT64)unpacked.size() == header.UncompressedSize;

    ItemInfo info;
    info.hex("Unknown 1", header.Unknown1);
    info.hex("Unknown 2", header.Unknown2);
    info.text("Compression algorithm", UString("XZ"));
    info.size("Uncompressed size", header.UncompressedSize);
    const UModelIndex index = model->addItem(
        localOffset, Types::DellWlanFirmware, 0, UString("Dell WLAN firmware"), UString(), info.toString(),
        data.left(sizeof(header)), stream, UByteArray(), fixedStateInRawArea(model, parent), parent);
    if (isUnpacked)
        context.parseUnpackedData(index, unpacked);
    else
        context.msgError(DellMessages::WlanFirmwareUnpackFailed,
                         UString("Dell WLAN firmware can't be unpacked to the size its header gives"), index);
    return U_SUCCESS;
}
