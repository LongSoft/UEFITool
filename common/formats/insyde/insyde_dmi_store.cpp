/* insyde_dmi_store.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of Insyde's DMI store, called through the table of formats.
 */

#include "insyde_dmi_store.h"

#include <string>
#include <vector>

#include "../../bytereader.h"
#include "../../guiddatabase.h"
#include "../../iteminfo.h"
#include "../../parsercontext.h"
#include "../../types.h"
#include "../../utility.h"
#include "../formats.h"
#include "../misc/smbios_table.h"

// The records of a store, and where they end. Returns false if one isn't valid, or if the rest isn't blank
static bool readRecords(const ByteReader & reader, const UINT32 offset, std::vector<INSYDE_DMI_RECORD> & records,
                        UINT32 & end)
{
    if (!reader.fits(offset, INSYDE_DMI_STORE_SIZE))
        return false;
    end = sizeof(UINT32);
    INSYDE_DMI_RECORD record;
    while (end + sizeof(record) <= INSYDE_DMI_STORE_SIZE
           && reader.read((UINT64)offset + end, record)
           && record.StructureType != INSYDE_DMI_RECORDS_END) {
        if (record.State != INSYDE_DMI_RECORD_VALID && record.State != INSYDE_DMI_RECORD_REPLACED)
            return false;
        if (record.Size < sizeof(record) || end + record.Size > INSYDE_DMI_STORE_SIZE)
            return false;
        records.push_back(record);
        end += record.Size;
    }
    return isFilledWith(reader, (UINT64)offset + end, INSYDE_DMI_STORE_SIZE - end, ERASED_BYTE);
}

UINT32 insydeDmiStoreSize(RawAreaSearch & search, const UINT32 offset)
{
    std::vector<INSYDE_DMI_RECORD> records;
    UINT32 end = 0;
    if (!readRecords(search.reader, offset, records, end))
        return 0;
    return INSYDE_DMI_STORE_SIZE;
}

// The value of a record as its field has it: a UUID, a text, or bytes if it is neither
static UString valueText(const INSYDE_DMI_RECORD & record, const UByteArray & value)
{
    EFI_GUID uuid;
    const bool isUuid = record.StructureType == SMBIOS_SYSTEM
        && record.FieldOffset == SMBIOS_SYSTEM_UUID
        && (size_t)value.size() == sizeof(uuid);
    if (isUuid && ByteReader(value).read(0, uuid))
        return guidToUString(uuid, false);
    const std::string text = byteString(value);
    for (size_t i = 0; i < text.size(); i++) {
        if (text[i] < ' ' || text[i] > '~')
            return UString(value.toHex().constData());
    }
    return UString(text.c_str());
}

USTATUS parseInsydeDmiStore(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                            const UModelIndex & parent)
{
    TreeModel* model = context.model;
    std::vector<INSYDE_DMI_RECORD> records;
    UINT32 end = 0;
    if (!readRecords(ByteReader(data), 0, records, end))
        return U_INVALID_PARAMETER;
    UINT32 replaced = 0;
    for (size_t i = 0; i < records.size(); i++) {
        if (records[i].State == INSYDE_DMI_RECORD_REPLACED)
            replaced++;
    }

    ItemInfo info;
    info.number("Records", records.size());
    info.number("Replaced records", replaced);
    const ItemFixedState fixed = fixedStateInRawArea(model, parent);
    UINT32 offset = sizeof(UINT32);
    const UModelIndex index =
        model->addItem(localOffset, Types::InsydeDmiStore, 0, UString("Insyde DMI store"), UString(),
                       info.toString(), data.left(offset), data.mid(offset), UByteArray(), fixed, parent);
    for (size_t i = 0; i < records.size(); i++) {
        const INSYDE_DMI_RECORD & record = records[i];
        const char* state = record.State == INSYDE_DMI_RECORD_REPLACED ? "replaced" : "valid";
        const UByteArray value = data.mid(offset + sizeof(record), record.Size - sizeof(record));
        ItemInfo recordInfo;
        recordInfo.number("SMBIOS structure type", record.StructureType);
        recordInfo.hex("Field offset", record.FieldOffset);
        recordInfo.named("State", record.State, UString(state), 2);
        recordInfo.text("Value", valueText(record, value));
        model->addItem(offset, Types::InsydeDmiEntry, 0,
                       UString(smbiosFieldName(record.StructureType, record.FieldOffset)), UString(),
                       recordInfo.toString(), data.mid(offset, sizeof(record)), value, UByteArray(), fixed, index);
        offset += record.Size;
    }
    if (!records.empty() && end < (UINT32)data.size())
        addPadding(model, end, data.mid(end), index);
    return U_SUCCESS;
}
