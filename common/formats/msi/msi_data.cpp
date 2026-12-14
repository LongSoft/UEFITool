/* msi_data.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Tells MSI's data in PE32 sections.
 */

#include "msi_data.h"

#include <cstring>

#include "../../bytereader.h"
#include "../../utility.h"

// The number of pictures of a pack, or 0 if this is none. The last one has to end with the data
static UINT16 pictureCount(const ByteReader & reader)
{
    UINT16 count = 0;
    UINT64 offset = MSI_DATA_SIGNATURE_SIZE;
    if (!reader.read(offset, count))
        return 0;
    offset += sizeof(count);
    for (UINT32 i = 1; i <= count; i++) {
        MSI_PICTURE_HEADER header;
        if (!reader.read(offset, header) || header.Number != i)
            return 0;
        offset += sizeof(header) + (UINT64)header.Size;
    }
    return offset == reader.size() ? count : 0;
}

bool isMsiData(const UByteArray & body, UString & text, ItemInfo & info)
{
    const ByteReader reader(body);
    char signature[MSI_DATA_SIGNATURE_SIZE];
    if (!reader.read(0, signature) || memcmp(signature, MSI_DATA_SIGNATURE, sizeof(signature)) != 0)
        return false;
    const UINT16 count = pictureCount(reader);
    if (count != 0) {
        text = UString("MSI picture pack");
        info.number("Pictures", count);
        return true;
    }
    char name[MSI_BOARD_NAME_SIZE];
    if (!reader.read(MSI_BOARD_NAME_OFFSET, name)
        || memcmp(name, MSI_BOARD_NAME_START, MSI_BOARD_NAME_START_SIZE) != 0)
        return false;
    text = UString("MSI board data");
    info.text("Board", fieldText(name, sizeof(name)));
    return true;
}
