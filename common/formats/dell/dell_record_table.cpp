/* dell_record_table.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of Dell's record tables, called through the table of formats.
 */

#include "dell_record_table.h"

#include <cstring>

#include "../../bytereader.h"
#include "../../ffs.h"
#include "../../guiddatabase.h"
#include "../../iteminfo.h"
#include "../../parsercontext.h"
#include "../../types.h"
#include "../../utility.h"
#include "../formats.h"

// Dell's volume of hash tables
extern const UByteArray DELL_HASH_TABLE_VOLUME_GUID // 41218296-CE80-41FC-BDF3-001CBD0395C7
    ("\x96\x82\x21\x41\x80\xCE\xFC\x41\xBD\xF3\x00\x1C\xBD\x03\x95\xC7", 16);

UINT32 dellRecordTableSize(RawAreaSearch & search, const UINT32 offset)
{
    DELL_RECORD_TABLE_HEADER header;
    if (!search.reader.read(offset, header)
        || memcmp(&header.VolumeGuid, DELL_HASH_TABLE_VOLUME_GUID.constData(), sizeof(EFI_GUID)) != 0
        || header.RecordCount == 0
        || header.RecordsSize != header.RecordCount * (UINT32)DELL_RECORD_SIZE)
        return 0;
    const UINT32 size = sizeof(header) + header.RecordsSize;
    return search.reader.fits(offset, size) ? size : 0;
}

USTATUS parseDellRecordTable(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                             const UModelIndex & parent)
{
    DELL_RECORD_TABLE_HEADER header;
    if (!ByteReader(data).read(0, header))
        return U_INVALID_PARAMETER;
    ItemInfo info;
    info.text("Volume GUID", guidToUString(header.VolumeGuid, false));
    info.hex("Record offset", header.RecordOffset);
    info.number("Record count", header.RecordCount);
    context.model->addItem(localOffset, Types::DellRecordTable, 0, UString("Dell record table"), UString(),
                           info.toString(), data.left(sizeof(header)), data.mid(sizeof(header)), UByteArray(),
                           fixedStateInRawArea(context.model, parent), parent);
    return U_SUCCESS;
}
