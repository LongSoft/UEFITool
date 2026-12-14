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
#include <map>
#include <vector>

#include "../../bytereader.h"
#include "../../iteminfo.h"
#include "../../parsercontext.h"
#include "../../types.h"
#include "../../utility.h"
#include "../formats.h"
#include "../../ffs.h"
#include "../../nvram.h"

// The longest part of a variable's name that a change shows. A name can fill a store, and a store can hold many
// changes, so a small image could take gigabytes of text
#define NSDB_MAX_NAME_LENGTH 64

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
    VSS2_VARIABLE_STORE_HEADER settings;
    if (!reader.read(recordOffset, record)
        || record.HeaderSize != NSDB_RECORD_HEADER_SIZE
        || (UINT64)sizeof(header) + record.DataSize > header.Length)
        return 0;
    if (!reader.read(recordOffset + sizeof(record), settings)
        || (UINT64)settings.Size + sizeof(record) != record.DataSize)
        return 0;
    const UByteArray guid(reinterpret_cast<const char*>(&settings.Signature), sizeof(settings.Signature));
    const bool isKnown = guid == NVRAM_FDC_STORE_GUID || guid == NVRAM_VSS2_AUTH_VAR_KEY_DATABASE_GUID;
    return isKnown ? header.Length : 0;
}

// A variable of the first record: the size of its data, and its name for the changes that quote it
struct NsdbVariable {
    UINT32 size;
    UString name;
};

// The variables by the offset their data starts at in the variable store
typedef std::map<UINT32, NsdbVariable> NsdbVariables;

// The changes of a record as a line each: the offset in the store, the new byte, and the variable whose data holds
// the offset
static UString changesText(const UByteArray & data, const NsdbVariables & variables)
{
    UString text;
    const ByteReader reader(data);
    UINT32 change = 0;
    for (UINT32 i = 0; reader.read(i, change); i += sizeof(change)) {
        const UINT32 offset = change & NSDB_CHANGE_OFFSET_MASK;
        text += UString("\n") + usprintf("%Xh: %02Xh", offset, change >> NSDB_CHANGE_VALUE_SHIFT);
        NsdbVariables::const_iterator variable = variables.upper_bound(offset);
        if (variable == variables.begin())
            continue;
        --variable;
        const UINT32 dataOffset = offset - variable->first;
        if (dataOffset < variable->second.size)
            text += UString(" (") + variable->second.name + usprintf(", offset %Xh)", dataOffset);
    }
    return text;
}

// Parses the variable store in the first record. The NVRAM parser takes its stores for ones at a fixed place, but
// this one is only a copy to start from, so the items above it can still move
static NsdbVariables parseVariables(ParserContext & context, const UModelIndex & recordIndex)
{
    const TreeModel* model = context.model;
    const std::vector<ParserContext::AncestorState> states = context.saveAncestorStates(recordIndex);
    context.parseNvramStores(recordIndex);
    context.restoreAncestorStates(states);

    NsdbVariables variables;
    const UModelIndex store = model->index(0, 0, recordIndex);
    for (int i = 0; store.isValid() && i < model->rowCount(store); i++) {
        const UModelIndex index = model->index(i, 0, store);
        if (model->type(index) != Types::VssEntry || model->text(index).isEmpty())
            continue;
        NsdbVariable variable = { model->bodySize(index), model->text(index) };
        if (variable.name.length() > NSDB_MAX_NAME_LENGTH)
            variable.name = variable.name.left(NSDB_MAX_NAME_LENGTH) + UString("...");
        variables[model->offset(index) + model->headerSize(index)] = variable;
    }
    return variables;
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
    return isFirst || areChanges ? record.DataSize : 0;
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
    const ItemFixedState fixed = fixedStateInRawArea(model, parent);
    const UModelIndex index = model->addItem(
        localOffset, Types::DirectoryTable, Subtypes::NsdbStore, UString("NSDB store"), UString(), info.toString(),
        data.left(sizeof(header)), data.mid(sizeof(header)), UByteArray(), fixed, parent);
    offsets.push_back(end);

    NsdbVariables variables;
    for (size_t i = 0; i + 1 < offsets.size(); i++) {
        const UINT32 offset = offsets[i];
        NSDB_RECORD_HEADER record;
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
            changes = changesText(body, variables);
        }
        const UModelIndex recordIndex = model->addItem(
            offset, Types::DirectoryTableEntry, Subtypes::NsdbStore, name, UString(), recordInfo.lines() + changes,
            data.mid(offset, sizeof(record)), body, UByteArray(), fixed, index);
        const UINT32 recordEnd = offset + record.DataSize;
        if (offsets[i + 1] > recordEnd)
            model->setAlignmentBytes(recordIndex, data.mid(recordEnd, offsets[i + 1] - recordEnd));
        if (i == 0)
            variables = parseVariables(context, recordIndex);
    }

    if (end < (UINT32)data.size()) {
        context.msgError(NsdbMessages::RecordInvalid, usprintf("NSDB record at %Xh is invalid", end), index);
        addPadding(model, end, data.mid(end), index);
    }
    return U_SUCCESS;
}
