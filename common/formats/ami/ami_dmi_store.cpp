/* ami_dmi_store.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of AMI's DMI store, called through the table of formats.
 */

#include "ami_dmi_store.h"

#include <vector>

#include "../../bytereader.h"
#include "../../iteminfo.h"
#include "../../parsercontext.h"
#include "../../types.h"
#include "../../utility.h"
#include "../formats.h"
#include "../misc/smbios_table.h"

// The records of a store, and where they end. Returns false if one doesn't fit, or if the rest isn't blank
static bool readRecords(const ByteReader & reader, const UINT32 offset, const UINT32 size,
                        std::vector<AMI_DMI_RECORD> & records, UINT32 & end)
{
    end = 0;
    const UINT64 start = (UINT64)offset + sizeof(AMI_DMI_STORE_HEADER);
    AMI_DMI_RECORD record;
    while ((UINT64)end + sizeof(record) <= size
           && reader.read(start + end, record)
           && record.StructureType != AMI_DMI_RECORDS_END) {
        if (record.HeaderSize != sizeof(record) || (UINT64)end + sizeof(record) + record.DataSize > size)
            return false;
        records.push_back(record);
        end += sizeof(record) + record.DataSize;
    }
    return isFilledWith(reader, start + end, size - end, ERASED_BYTE);
}

UINT32 amiDmiStoreSize(RawAreaSearch & search, const UINT32 offset)
{
    AMI_DMI_STORE_HEADER header;
    if (!search.reader.read(offset, header) || header.Size == 0)
        return 0;
    if (!search.reader.fits((UINT64)offset + sizeof(header), header.Size))
        return 0;
    std::vector<AMI_DMI_RECORD> records;
    UINT32 end = 0;
    if (!readRecords(search.reader, offset, header.Size, records, end))
        return 0;
    return sizeof(header) + header.Size;
}

USTATUS parseAmiDmiStore(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                         const UModelIndex & parent)
{
    TreeModel* model = context.model;
    const ByteReader reader(data);
    AMI_DMI_STORE_HEADER header;
    std::vector<AMI_DMI_RECORD> records;
    UINT32 end = 0;
    if (!reader.read(0, header) || !readRecords(reader, 0, header.Size, records, end))
        return U_INVALID_PARAMETER;

    ItemInfo info;
    info.number("Records", records.size());
    const ItemFixedState fixed = fixedStateInRawArea(model, parent);
    const UModelIndex index =
        model->addItem(localOffset, Types::AmiDmiStore, 0, UString("AMI DMI store"), UString(), info.toString(),
                       data.left(sizeof(header)), data.mid(sizeof(header)), UByteArray(), fixed, parent);
    UINT32 offset = sizeof(header);
    for (size_t i = 0; i < records.size(); i++) {
        const AMI_DMI_RECORD & record = records[i];
        ItemInfo recordInfo;
        recordInfo.number("SMBIOS structure type", record.StructureType);
        recordInfo.hex("Field offset", record.FieldOffset);
        recordInfo.hex("Flags", record.Flags, 2);
        recordInfo.hex("Handle", record.Handle, 4);
        const UString name(smbiosFieldName(record.StructureType, record.FieldOffset));
        model->addItem(offset, Types::AmiDmiEntry, 0, name, UString(), recordInfo.toString(),
                       data.mid(offset, sizeof(record)), data.mid(offset + sizeof(record), record.DataSize),
                       UByteArray(), fixed, index);
        offset += sizeof(record) + record.DataSize;
    }
    addStoreRest(model, offset, data.mid(offset), index);
    return U_SUCCESS;
}
