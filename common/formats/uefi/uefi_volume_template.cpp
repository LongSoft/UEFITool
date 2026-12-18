/* uefi_volume_template.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of volume templates, called through the table of formats.
 */

#include "uefi_volume_template.h"

#include "../../bytereader.h"
#include "../../iteminfo.h"
#include "../../parsercontext.h"
#include "../../types.h"
#include "../../utility.h"
#include "../formats.h"
#include "uefi_volume.h"
#include "uefi_vss.h"

// The volume is much larger than the data, which end right behind the two headers. A volume that was cut off has
// some of its body left
UINT32 uefiVolumeTemplateSize(RawAreaSearch & search, const UINT32 offset)
{
    const ByteReader & reader = search.reader;
    EFI_FIRMWARE_VOLUME_HEADER volume;
    VSS2_VARIABLE_STORE_HEADER store;
    const UINT32 smallestHeader = sizeof(volume) + 2 * sizeof(EFI_FV_BLOCK_MAP_ENTRY);
    if (!reader.read(offset, volume)
        || volume.HeaderLength < smallestHeader
        || volume.HeaderLength % sizeof(UINT16) != 0
        || !readVss2StoreHeader(reader, (UINT64)offset + volume.HeaderLength, store))
        return 0;
    const UINT32 size = volume.HeaderLength + (UINT32)sizeof(store);
    const bool endsHere = (UINT64)offset + size == (UINT64)search.data.size();
    if (!endsHere || volume.FvLength <= size || volume.FvLength >= UINT32_MAX)
        return 0;
    if (store.Size > volume.FvLength - volume.HeaderLength)
        return 0;
    return volumeHeaderChecksum(search.data.mid(offset, size), volume) == volume.Checksum ? size : 0;
}

USTATUS parseUefiVolumeTemplate(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                                const UModelIndex & parent)
{
    const ByteReader reader(data);
    EFI_FIRMWARE_VOLUME_HEADER volume;
    VSS2_VARIABLE_STORE_HEADER store;
    if (!reader.read(0, volume) || !readVss2StoreHeader(reader, volume.HeaderLength, store))
        return U_INVALID_VOLUME;

    ItemInfo info;
    info.size("Volume size", (UINT32)volume.FvLength);
    addVolumeHeaderInfo(data, volume, (UINT32)volume.FvLength, info);
    info.text("Store GUID", guidToUString(store.Signature, false));
    info.size("Store size", store.Size);
    info.hex("Store format", store.Format, 2);
    info.hex("Store state", store.State, 2);
    context.model->addItem(localOffset, Types::VolumeTemplate, 0, UString("NVRAM volume template"), UString(),
                           info.lines(), data, UByteArray(), UByteArray(),
                           fixedStateInRawArea(context.model, parent), parent);
    return U_SUCCESS;
}
