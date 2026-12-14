/* sony_picture.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of Sony's picture data, called through the table of formats.
 */

#include "sony_picture.h"

#include "../../bytereader.h"
#include "../../iteminfo.h"
#include "../../parsercontext.h"
#include "../../types.h"
#include "../../utility.h"
#include "../formats.h"

UINT32 sonyPictureSize(RawAreaSearch & search, const UINT32 offset)
{
    SONY_PICTURE_HEADER header;
    if (!search.reader.read(offset, header)
        || header.Size < sizeof(header)
        || header.Size - sizeof(header) != header.CompressedSize
        || !search.reader.fits(offset, header.Size))
        return 0;
    return header.Size;
}

USTATUS parseSonyPicture(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                         const UModelIndex & parent)
{
    SONY_PICTURE_HEADER header;
    if (!ByteReader(data).read(0, header))
        return U_INVALID_PARAMETER;
    const UINT8 sum = calculateSum8(reinterpret_cast<const UINT8*>(data.constData()), (UINT32)data.size());
    const UINT8 checksum = (UINT8)(header.Checksum - sum);

    ItemInfo info;
    info.size("Uncompressed size", header.UncompressedSize);
    info.checksum("Checksum", header.Checksum, checksum, 2);
    const UModelIndex index = context.model->addItem(
        localOffset, Types::VendorData, Subtypes::SonyVendorData, UString("Sony picture data"), UString(),
        info.toString(), UByteArray(), data, UByteArray(), fixedStateInRawArea(context.model, parent), parent);
    if (header.Checksum != checksum)
        context.msgError(SonyMessages::PictureChecksumInvalid, UString("Sony picture data checksum is invalid"),
                         index);
    return U_SUCCESS;
}
