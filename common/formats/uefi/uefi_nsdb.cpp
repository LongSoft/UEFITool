/* uefi_nsdb.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of EDK2's stores of default settings, called through the table of formats.
 */

#include "uefi_nsdb.h"

#include <algorithm>
#include <vector>

#include "../../bytereader.h"
#include "../../iteminfo.h"
#include "../../nvramparser.h"
#include "../../parsercontext.h"
#include "../../types.h"
#include "../../utility.h"
#include "../formats.h"
#include "uefi_vss.h"

// The longest part of a variable's name that a change shows. A name can fill a store, and a store can hold many
// changes, so a small image could take gigabytes of text
#define NSDB_MAX_NAME_LENGTH 64

UINT32 settingsStoreSize(const ByteReader & reader, const UINT64 offset)
{
    VSS2_VARIABLE_STORE_HEADER store;
    if (!reader.read(offset, store) || store.Size < sizeof(store) || !reader.fits(offset, store.Size))
        return 0;
    const UByteArray guid(reinterpret_cast<const char*>(&store.Signature), sizeof(store.Signature));
    const bool isKnown = guid == NVRAM_FDC_STORE_GUID || guid == NVRAM_VSS2_AUTH_VAR_KEY_DATABASE_GUID;
    return isKnown ? (UINT32)store.Size : 0;
}

UModelIndex parseSettingsStore(ParserContext & context, const UModelIndex & settings)
{
    parseNvramStores(context, settings);
    return context.model->index(0, 0, settings);
}

// The last item of the store that starts at the offset or before it. The items are in the order of their offsets
static UModelIndex storeItemAt(const TreeModel* model, const UModelIndex & store, const UINT32 offset)
{
    int first = 0;
    int last = store.isValid() ? model->rowCount(store) : 0;
    while (first < last) {
        const int middle = first + (last - first) / 2;
        if (model->offset(model->index(middle, 0, store)) <= offset)
            first = middle + 1;
        else
            last = middle;
    }
    return first > 0 ? model->index(first - 1, 0, store) : UModelIndex();
}

UString settingsChangeText(const TreeModel* model, const UModelIndex & store, const UINT32 offset,
                           const UINT32 value)
{
    const UString change = usprintf("%Xh: %02Xh", offset, value);
    const UModelIndex variable = storeItemAt(model, store, offset);
    if (!variable.isValid() || model->text(variable).isEmpty())
        return change;
    const UINT32 dataStart = model->offset(variable) + model->headerSize(variable);
    if (offset < dataStart || offset - dataStart >= model->bodySize(variable))
        return change;

    UString name = model->text(variable);
    if (name.length() > NSDB_MAX_NAME_LENGTH)
        name = name.left(NSDB_MAX_NAME_LENGTH) + UString("...");
    std::vector<UString> place(1, name);
    place.push_back(usprintf("offset %Xh", offset - dataStart));
    ItemInfo info;
    info.names(uToUtf8(usprintf("%Xh", offset)).c_str(), value, place, 2);
    return info.lines();
}

// The sizes have to be the same and fit, and the first record has to hold a variable store of its size. The other
// records are checked when they are parsed
UINT32 nsdbStoreSize(RawAreaSearch & search, const UINT32 offset)
{
    const ByteReader & reader = search.reader;
    NSDB_STORE_HEADER header;
    if (!reader.read(offset, header) || header.Length != header.MaxLength || !reader.fits(offset, header.Length))
        return 0;

    const UINT64 recordOffset = (UINT64)offset + sizeof(header);
    NSDB_RECORD_HEADER record;
    if (!reader.read(recordOffset, record)
        || record.HeaderSize != NSDB_RECORD_HEADER_SIZE
        || (UINT64)sizeof(header) + record.DataSize > header.Length)
        return 0;
    const UINT64 storeSize = settingsStoreSize(reader, recordOffset + sizeof(record));
    return storeSize != 0 && storeSize + sizeof(record) == record.DataSize ? (UINT32)header.Length : 0;
}

UString restOfChanges(const RowLimit & rows)
{
    const UString rest = rows.rest();
    return rest.isEmpty() ? rest : UString("\n") + rest;
}

// The changes of a record as a line each
static UString changesText(ParserContext & context, const UModelIndex & store, const UByteArray & data)
{
    UString text;
    const ByteReader reader(data);
    UINT32 change = 0;
    RowLimit rows(context.rowBudget);
    for (UINT32 i = 0; reader.read(i, change); i += sizeof(change)) {
        const UINT32 offset = change & NSDB_CHANGE_OFFSET_MASK;
        const UINT8 value = change >> NSDB_CHANGE_VALUE_SHIFT;
        if (rows.take())
            text += UString("\n") + settingsChangeText(context.model, store, offset, value);
    }
    return text + restOfChanges(rows);
}

// The size of the record at the offset, or 0 if there is none. All but the first one hold changes
static UINT32 recordSize(const ByteReader & reader, const UINT32 offset, const bool isFirst)
{
    NSDB_RECORD_HEADER record;
    if (!reader.read(offset, record)
        || record.HeaderSize != NSDB_RECORD_HEADER_SIZE
        || record.DataSize < sizeof(record)
        || !reader.fits(offset, record.DataSize))
        return 0;
    const bool areChanges = (record.DataSize - sizeof(record)) % sizeof(UINT32) == 0;
    return isFirst || areChanges ? (UINT32)record.DataSize : 0;
}

// The variables of the first record are items, and the changes of the others are listed in their info, each with
// the variable it changes
USTATUS parseNsdbStore(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                       const UModelIndex & parent)
{
    TreeModel* model = context.model;
    const ByteReader reader(data);
    NSDB_STORE_HEADER header;
    if (!reader.read(0, header))
        return U_INVALID_STORE;

    // The records are found first, so the store's info can count them
    std::vector<UINT32> offsets;
    UINT32 end = sizeof(header);
    for (UINT32 size = recordSize(reader, end, true); size != 0; size = recordSize(reader, end, false)) {
        offsets.push_back(end);
        end = (UINT32)std::min(ALIGN8((UINT64)end + size), reader.size());
    }

    ItemInfo info;
    info.size("Length", header.Length);
    info.size("Max length", header.MaxLength);
    info.hex("Reserved", header.Reserved);
    info.number("Records", offsets.size());
    const UModelIndex index =
        model->addItem(localOffset, Types::NsdbStore, 0, UString("NSDB store"), UString(), info.toString(),
                       data.left(sizeof(header)), data.mid(sizeof(header)), UByteArray(), parent);
    offsets.push_back(end);
    if (!context.hasRoomForItems(offsets.size(), index))
        return U_SUCCESS;

    UModelIndex store;
    for (size_t i = 0; i + 1 < offsets.size(); i++) {
        const UINT32 offset = offsets[i];
        NSDB_RECORD_HEADER record = { };
        (void)reader.read(offset, record);
        const UByteArray body = data.mid(offset + sizeof(record), record.DataSize - sizeof(record));
        const UString name = usprintf("SKU %" PRIX64 "h, default %Xh", record.SkuId, record.DefaultId);
        ItemInfo recordInfo;
        recordInfo.size("Data size", record.DataSize);
        recordInfo.hex("SKU ID", record.SkuId);
        recordInfo.hex("Default ID", record.DefaultId);
        UString changes;
        if (i > 0) {
            recordInfo.number("Changes", body.size() / sizeof(UINT32));
            changes = changesText(context, store, body);
        }
        const UModelIndex recordIndex =
            model->addItem(offset, Types::NsdbEntry, 0, name, UString(), recordInfo.lines() + changes,
                           data.mid(offset, sizeof(record)), body, UByteArray(), index);
        const UINT32 recordEnd = offset + record.DataSize;
        if (offsets[i + 1] > recordEnd)
            model->setAlignmentBytes(recordIndex, data.mid(recordEnd, offsets[i + 1] - recordEnd));
        if (i == 0)
            store = parseSettingsStore(context, recordIndex);
    }

    if (end < (UINT32)data.size()) {
        context.msgError(NsdbMessages::RecordInvalid, usprintf("NSDB record at %Xh is invalid", end), index);
        addPadding(model, end, data.mid(end), index);
    }
    return U_SUCCESS;
}
