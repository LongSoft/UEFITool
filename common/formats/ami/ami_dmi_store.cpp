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

// A record in any of the layouts. The fields its layout doesn't have are 0
struct AmiDmiRecord {
    UINT8 headerSize;
    UINT8 structureType;
    UINT8 fieldOffset;
    UINT16 dataSize;
    UINT8 flags;
    UINT16 handle;
    UINT16 unknown;
};

static void addFlags(const UINT8 flags, ItemInfo & info)
{
    const std::vector<ItemInfo::BitName> names = { { AMI_DMI_WRITE_ONCE, "write once" },
                                                   { AMI_DMI_DELETE_STRUCTURE, "delete structure" },
                                                   { AMI_DMI_ADD_STRUCTURE, "add structure" },
                                                   { AMI_DMI_LONGER_HEADER, "longer header" } };
    if (flags == 0)
        info.named("Flags", flags, UString("none"), 2);
    else
        info.bitsByMask("Flags", flags, names, 2);
}

// Reads the header of the record at the offset in the layout whose headers have the size given. Returns false if
// it doesn't fit, or if a record of the newest layout names another size
static bool readRecord(const ByteReader & reader, const UINT64 offset, const UINT8 headerSize,
                       AmiDmiRecord & record)
{
    record = AmiDmiRecord();
    record.headerSize = headerSize;
    AMI_DMI_RECORD newest;
    AMI_DMI_RECORD_4 four;
    AMI_DMI_RECORD_6 six;
    AMI_DMI_RECORD_7 seven;
    switch (headerSize) {
        case sizeof(AMI_DMI_RECORD):
            if (!reader.read(offset, newest) || newest.HeaderSize != sizeof(newest))
                return false;
            record.structureType = newest.StructureType;
            record.fieldOffset = newest.FieldOffset;
            record.dataSize = newest.DataSize;
            record.flags = newest.Flags;
            record.handle = newest.Handle;
            return true;
        case sizeof(AMI_DMI_RECORD_4):
            if (!reader.read(offset, four))
                return false;
            record.structureType = four.StructureType;
            record.fieldOffset = four.FieldOffset;
            record.dataSize = four.DataSize;
            return true;
        case sizeof(AMI_DMI_RECORD_6):
            if (!reader.read(offset, six))
                return false;
            record.structureType = six.StructureType;
            record.fieldOffset = six.FieldOffset;
            record.dataSize = six.DataSize;
            record.unknown = six.Unknown;
            return true;
        case sizeof(AMI_DMI_RECORD_7):
            if (!reader.read(offset, seven))
                return false;
            record.structureType = seven.StructureType;
            record.fieldOffset = seven.FieldOffset;
            record.dataSize = seven.DataSize;
            record.unknown = seven.Unknown;
            record.flags = seven.Flags;
            return true;
    }
    return false;
}

// The records of a store in one layout, and where they end. Returns false if one doesn't fit, or if the rest
// isn't blank
static bool readRecords(const ByteReader & reader, const UINT32 offset, const UINT32 size, const UINT8 headerSize,
                        std::vector<AmiDmiRecord> & records, UINT32 & end)
{
    records.clear();
    end = 0;
    const UINT64 start = (UINT64)offset + sizeof(AMI_DMI_STORE_HEADER);
    UINT8 type = 0;
    while (end < size && reader.read(start + end, type) && type != AMI_DMI_RECORDS_END) {
        AmiDmiRecord record;
        if ((UINT64)end + headerSize > size || !readRecord(reader, start + end, headerSize, record))
            return false;
        if ((UINT64)end + headerSize + record.dataSize > size)
            return false;
        records.push_back(record);
        end += headerSize + record.dataSize;
    }
    return isFilledWith(reader, start + end, size - end, ERASED_BYTE);
}

// The size of the record headers of a store, which tells its layout. Records of the newest layout name it; the
// older layouts have nothing that tells them apart, so a store is in the one of them that reads all of it. 0 if
// none does, or more than one older layout
static UINT8 recordLayout(const ByteReader & reader, const UINT32 offset, const UINT32 size,
                          std::vector<AmiDmiRecord> & records, UINT32 & end)
{
    if (readRecords(reader, offset, size, sizeof(AMI_DMI_RECORD), records, end))
        return sizeof(AMI_DMI_RECORD);
    static const UINT8 olderLayouts[] = { sizeof(AMI_DMI_RECORD_4), sizeof(AMI_DMI_RECORD_6),
                                          sizeof(AMI_DMI_RECORD_7) };
    UINT8 layout = 0;
    std::vector<AmiDmiRecord> tried;
    UINT32 triedEnd = 0;
    for (size_t i = 0; i < sizeof(olderLayouts) / sizeof(olderLayouts[0]); i++) {
        if (!readRecords(reader, offset, size, olderLayouts[i], tried, triedEnd))
            continue;
        if (layout != 0)
            return 0;
        layout = olderLayouts[i];
        records = tried;
        end = triedEnd;
    }
    return layout;
}

UINT32 amiDmiStoreSize(RawAreaSearch & search, const UINT32 offset)
{
    AMI_DMI_STORE_HEADER header;
    if (!search.reader.read(offset, header) || header.Size == 0)
        return 0;
    if (!search.reader.fits((UINT64)offset + sizeof(header), header.Size) || !search.mayRead(header.Size))
        return 0;
    std::vector<AmiDmiRecord> records;
    UINT32 end = 0;
    if (recordLayout(search.reader, offset, header.Size, records, end) == 0)
        return 0;
    return sizeof(header) + header.Size;
}

// The subtype of a store by the size of its record headers. A store without records has none
static UINT8 storeSubtype(const UINT8 headerSize, const bool hasRecords)
{
    if (!hasRecords)
        return 0;
    switch (headerSize) {
        case sizeof(AMI_DMI_RECORD_4): return Subtypes::FourByteRecordsAmiDmiStore;
        case sizeof(AMI_DMI_RECORD_6): return Subtypes::SixByteRecordsAmiDmiStore;
        case sizeof(AMI_DMI_RECORD_7): return Subtypes::SevenByteRecordsAmiDmiStore;
    }
    return Subtypes::NineByteRecordsAmiDmiStore;
}

USTATUS parseAmiDmiStore(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                         const UModelIndex & parent)
{
    TreeModel* model = context.model;
    const ByteReader reader(data);
    AMI_DMI_STORE_HEADER header;
    std::vector<AmiDmiRecord> records;
    UINT32 end = 0;
    if (!reader.read(0, header))
        return U_INVALID_PARAMETER;
    const UINT8 layout = recordLayout(reader, 0, header.Size, records, end);
    if (layout == 0)
        return U_INVALID_PARAMETER;

    ItemInfo info;
    info.number("Records", records.size());
    const UModelIndex index = model->addItem(
        localOffset, Types::AmiDmiStore, storeSubtype(layout, !records.empty()), UString("AMI DMI store"),
        UString(), info.toString(), data.left(sizeof(header)), data.mid(sizeof(header)), UByteArray(), parent);
    if (!context.hasRoomForItems(records.size(), index))
        return U_SUCCESS;
    UINT32 offset = sizeof(header);
    for (size_t i = 0; i < records.size(); i++) {
        const AmiDmiRecord & record = records[i];
        ItemInfo recordInfo;
        recordInfo.number("SMBIOS structure type", record.structureType);
        recordInfo.hex("Field offset", record.fieldOffset);
        if (layout == sizeof(AMI_DMI_RECORD)) {
            addFlags(record.flags, recordInfo);
            recordInfo.hex("Handle", record.handle, 4);
        }
        if (layout == sizeof(AMI_DMI_RECORD_6) || layout == sizeof(AMI_DMI_RECORD_7))
            recordInfo.hex("Unknown", record.unknown, 4);
        if (layout == sizeof(AMI_DMI_RECORD_7))
            addFlags(record.flags, recordInfo);
        const UByteArray value = data.mid(offset + layout, record.dataSize);
        recordInfo.text("Value", smbiosValueText(record.structureType, record.fieldOffset, value));
        const UString name(smbiosFieldName(record.structureType, record.fieldOffset));
        model->addItem(offset, Types::AmiDmiEntry, 0, name, UString(), recordInfo.toString(),
                       data.mid(offset, layout), value, UByteArray(), index);
        offset += layout + record.dataSize;
    }
    addStoreRest(model, offset, data.mid(offset), index);
    return U_SUCCESS;
}
