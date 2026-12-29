/* picture_list.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of lists of pictures, called for raw sections.
 */

#include "picture_list.h"

#include <vector>

#include "../../bytereader.h"
#include "../../iteminfo.h"
#include "../../parsercontext.h"
#include "../../types.h"
#include "pictures.h"

// The offsets of the entries with a picture. The type and the size of an entry are too little to know a list by:
// the data of each have to be a whole picture, and the last entry has to end with the data
static bool readPictureList(const UByteArray & data, std::vector<UINT32> & offsets)
{
    const ByteReader reader(data);
    PICTURE_LIST_ENTRY entry = { };
    UINT64 offset = 0;
    while (reader.read(offset, entry) && entry.Type == PICTURE_LIST_PICTURE) {
        UString name;
        ItemInfo info;
        const UINT64 dataOffset = offset + sizeof(entry);
        if (!reader.fits(dataOffset, entry.Size)
            || !isPicture(data.mid((int)dataOffset, (int)entry.Size), name, info))
            return false;
        offsets.push_back((UINT32)offset);
        offset = dataOffset + entry.Size;
    }
    const bool isEnd = entry.Type == PICTURE_LIST_END && entry.Size == 0;
    return isEnd && !offsets.empty() && offset + sizeof(entry) == reader.size();
}

USTATUS parsePictureList(ParserContext & context, const UModelIndex & index)
{
    TreeModel* model = context.model;
    const UByteArray body = model->body(index);
    std::vector<UINT32> offsets;
    if (!readPictureList(body, offsets))
        return U_INVALID_PARAMETER;

    static const UINT32 ENTRY_SIZE = sizeof(PICTURE_LIST_ENTRY);
    const UINT32 end = (UINT32)body.size() - ENTRY_SIZE;
    ItemInfo info;
    info.number("Picture count", offsets.size());
    const UModelIndex list =
        model->addItem(model->headerSize(index), Types::PictureList, 0, UString("Picture list"), UString(),
                       info.toString(), UByteArray(), body.left((int)end), body.mid((int)end), index);
    offsets.push_back(end);
    if (!context.hasRoomForItems(offsets.size(), index))
        return U_SUCCESS;
    for (size_t i = 0; i + 1 < offsets.size(); i++) {
        const UINT32 dataOffset = offsets[i] + ENTRY_SIZE;
        const UByteArray header = body.mid((int)offsets[i], (int)ENTRY_SIZE);
        const UByteArray picture = body.mid((int)dataOffset, (int)(offsets[i + 1] - dataOffset));
        (void)parsePictureWithHeader(context, header, picture, offsets[i], list);
    }
    return U_SUCCESS;
}
