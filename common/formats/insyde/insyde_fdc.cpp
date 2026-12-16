/* insyde_fdc.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Insyde's copy of the factory data (FDC).
 */

#include "insyde_fdc.h"

#include <algorithm>

#include "../../bytereader.h"
#include "../../nvramparser.h"
#include "../../parsercontext.h"
#include "../../types.h"
#include "../formats.h"
#include "../uefi/uefi_volume.h"

static bool readHeader(const ByteReader & reader, const UINT32 offset, INSYDE_FDC_STORE_HEADER & header)
{
    return reader.read(offset, header)
        && header.Signature == INSYDE_FDC_STORE_SIGNATURE
        && header.VolumeHeader.Signature == EFI_FV_SIGNATURE;
}

UINT32 insydeFdcSize(RawAreaSearch & search, const UINT32 offset)
{
    INSYDE_FDC_STORE_HEADER header;
    if (!readHeader(search.reader, offset, header)
        || header.Size <= sizeof(header)
        || !search.reader.fits(offset, header.Size))
        return 0;
    return header.Size;
}

// The volume tells where a store ends at the latest, and one that runs past it is cut there
UINT32 insydeFdcSizeInVolume(RawAreaSearch & search, const UINT32 offset)
{
    INSYDE_FDC_STORE_HEADER header;
    if (!readHeader(search.reader, offset, header))
        return 0;
    if (header.Size > sizeof(header))
        return std::min<UINT32>(header.Size, (UINT32)search.data.size() - offset);
    search.context.msgError(
        FdcMessages::SizeInvalid,
        usprintf("Insyde FDC store candidate at offset %Xh can't be parsed: its size %Xh is too "
                 "small",
                 search.dataOffset + offset, header.Size),
        search.index);
    return 0;
}

UINT32 insydeFdcExtent(const ByteReader & reader, const UINT32 offset)
{
    INSYDE_FDC_STORE_HEADER header;
    if (!readHeader(reader, offset, header) || header.Size <= sizeof(header))
        return 0;
    return (UINT32)std::min<UINT64>(header.Size, reader.size() - offset);
}

USTATUS parseInsydeFdc(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                       const UModelIndex & parent)
{
    INSYDE_FDC_STORE_HEADER header;
    if (!readHeader(ByteReader(data), 0, header))
        return U_INVALID_STORE;
    const UModelIndex index =
        context.model->addItem(localOffset, Types::FdcStore, 0, UString("Insyde FDC store"), UString(), UString(),
                               data.left(sizeof(header)), data.mid(sizeof(header)), UByteArray(), Fixed, parent);
    if (header.Size > (UINT32)data.size()) {
        context.msgError(FdcMessages::CutShort,
                         usprintf("Insyde FDC store at offset %Xh is cut at the end of the volume: its size is "
                                  "%Xh bytes, %Xh fit",
                                  localOffset, header.Size, (UINT32)data.size()),
                         index);
    }
    parseNvramStores(context, index);
    return U_SUCCESS;
}
