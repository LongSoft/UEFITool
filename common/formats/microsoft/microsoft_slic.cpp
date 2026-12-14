/* microsoft_slic.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of the keys and markers of the software licensing table.
 */

#include "microsoft_slic.h"

#include "../../bytereader.h"
#include "../../iteminfo.h"
#include "../../parsercontext.h"
#include "../../types.h"
#include "../../utility.h"
#include "../formats.h"

UINT32 slicPubkeySize(RawAreaSearch & search, const UINT32 offset)
{
    SLIC_PUBKEY key;
    if (!search.reader.read(offset, key) || key.Size != sizeof(key) || key.Magic != SLIC_PUBKEY_MAGIC)
        return 0;
    return sizeof(key);
}

UINT32 slicMarkerSize(RawAreaSearch & search, const UINT32 offset)
{
    SLIC_MARKER marker;
    if (!search.reader.read(offset, marker)
        || marker.Size != sizeof(marker)
        || marker.WindowsFlag != SLIC_MARKER_WINDOWS_FLAG
        || !isFilledWith(search.reader, (UINT64)offset + offsetof(SLIC_MARKER, Reserved), sizeof(marker.Reserved),
                         0))
        return 0;
    return sizeof(marker);
}

static USTATUS addSlicItem(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                           const UModelIndex & parent, const UINT8 subtype, const ItemInfo & info)
{
    const char* name = subtype == Subtypes::PubkeySlicData ? "SLIC pubkey" : "SLIC marker";
    context.model->addItem(localOffset, Types::SlicData, subtype, UString(name), UString(), info.lines(), data,
                           UByteArray(), UByteArray(), Fixed, parent);
    return U_SUCCESS;
}

USTATUS parseSlicPubkey(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                        const UModelIndex & parent)
{
    SLIC_PUBKEY key;
    if (!ByteReader(data).read(0, key))
        return U_INVALID_STORE;

    ItemInfo info;
    info.hex("Type", key.Type);
    info.hex("Key type", key.KeyType, 2);
    info.hex("Version", key.Version, 2);
    info.hex("Algorithm", key.Algorithm, 8);
    info.text("Magic", UString("RSA1"));
    info.hex("Bit length", key.BitLength, 8);
    info.hex("Exponent", key.Exponent, 8);
    return addSlicItem(context, data, localOffset, parent, Subtypes::PubkeySlicData, info);
}

USTATUS parseSlicMarker(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                        const UModelIndex & parent)
{
    SLIC_MARKER marker;
    if (!ByteReader(data).read(0, marker))
        return U_INVALID_STORE;

    ItemInfo info;
    info.hex("Type", marker.Type);
    info.hex("Version", marker.Version, 8);
    info.text("OEM ID", uFromLatin1(marker.OemId, sizeof(marker.OemId)));
    info.text("OEM table ID", uFromLatin1(marker.OemTableId, sizeof(marker.OemTableId)));
    info.text("Windows flag", UString("WINDOWS "));
    info.hex("SLIC version", marker.SlicVersion, 8);
    return addSlicItem(context, data, localOffset, parent, Subtypes::MarkerSlicData, info);
}
