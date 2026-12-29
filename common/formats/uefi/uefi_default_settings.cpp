/* uefi_default_settings.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of default settings for several boards.
 */

#include "uefi_default_settings.h"

#include "../../bytereader.h"
#include "../../iteminfo.h"
#include "../../parsercontext.h"
#include "../../types.h"
#include "../../utility.h"
#include "uefi_nsdb.h"
#include "uefi_section.h"

extern const UByteArray
    DEFAULT_SETTINGS_FILE_GUID("\x76\x28\xE4\x1A\x8F\x00\x61\x41\xB2\xB7\x1C\x0D\x15\xC5\xEF\x43", 16);
extern const UByteArray
    SHORT_DEFAULT_SETTINGS_FILE_GUID("\x41\x7B\x3E\x00\xA2\x98\xE2\x4B\xB2\x7A\x6C\x30\xC7\x65\x52\x25", 16);

// The number of IDs in the header, or 0 if there is no valid one
static UINT32 idCount(const ByteReader & reader)
{
    UINT16 headerSize = 0;
    if (!reader.read(0, headerSize) || headerSize < sizeof(DEFAULT_SETTINGS_HEADER) || !reader.fits(0, headerSize))
        return 0;
    const UINT32 idsSize = headerSize - sizeof(headerSize);
    return idsSize % sizeof(DEFAULT_SETTINGS_ID) == 0 ? idsSize / sizeof(DEFAULT_SETTINGS_ID) : 0;
}

static DEFAULT_SETTINGS_ID idAt(const ByteReader & reader, const UINT32 number)
{
    DEFAULT_SETTINGS_ID id = { };
    (void)reader.read(sizeof(UINT16) + (UINT64)number * sizeof(id), id);
    return id;
}

// The changes as a line each, with the variables of the first section in the file
static UString changesText(ParserContext & context, const UModelIndex & section, const UByteArray & changes)
{
    const TreeModel* model = context.model;
    const UModelIndex file = model->findParentOfType(section, Types::File);
    const UModelIndex settings = model->index(0, 0, model->index(0, 0, file));
    const bool hasStore = settings.isValid() && model->type(settings) == Types::DefaultSettings;
    const UModelIndex store = hasStore ? model->index(0, 0, settings) : UModelIndex();

    UString text;
    const ByteReader reader(changes);
    DEFAULT_SETTINGS_CHANGE change;
    RowLimit rows(context.rowBudget);
    for (UINT32 i = 0; reader.read(i, change); i += sizeof(change)) {
        if (rows.take())
            text += UString("\n") + settingsChangeText(model, store, change.Offset, change.Value);
    }
    return text + restOfChanges(rows);
}

// The sections with the changes follow in the file, or in this section behind the store. They are aligned to 4
// bytes from the start of the file
static void parseRest(ParserContext & context, const UModelIndex & section, const UModelIndex & settings,
                      const UINT32 end)
{
    TreeModel* model = context.model;
    const UByteArray body = model->body(section);
    const UINT32 bodyOffset = model->offset(section) + model->headerSize(section);
    const UINT32 start = ALIGN4(bodyOffset + end) - bodyOffset;
    if (start < (UINT32)body.size()
        && parseSections(context, body.mid(start), section, true, start) == U_SUCCESS) {
        model->setAlignmentBytes(settings, body.mid(end, start - end));
        (void)parseSections(context, body.mid(start), section, false, start);
        return;
    }
    addPadding(model, model->headerSize(section) + end, body.mid(end), section);
}

USTATUS parseDefaultSettings(ParserContext & context, const UModelIndex & section)
{
    TreeModel* model = context.model;
    const UByteArray body = model->body(section);
    const ByteReader reader(body);
    const UINT32 count = idCount(reader);
    if (count == 0)
        return U_INVALID_STORE;
    const UINT32 headerSize = sizeof(UINT16) + count * sizeof(DEFAULT_SETTINGS_ID);
    const UINT32 storeSize = settingsStoreSize(reader, headerSize);
    const UINT32 dataSize = storeSize != 0 ? storeSize : (UINT32)body.size() - headerSize;
    if (storeSize == 0 && dataSize % sizeof(DEFAULT_SETTINGS_CHANGE) != 0)
        return U_INVALID_STORE;

    const DEFAULT_SETTINGS_ID firstId = idAt(reader, 0);
    UString name = usprintf("Board %Xh, default %Xh", firstId.BoardId, firstId.DefaultId);
    if (count > 1)
        name += usprintf(" and %u more", count - 1);
    ItemInfo boards;
    RowLimit rows(context.rowBudget);
    for (UINT32 i = 0; i < count; i++) {
        const DEFAULT_SETTINGS_ID id = idAt(reader, i);
        if (rows.take())
            boards.text("Board ID", usprintf("%Xh, default %Xh", id.BoardId, id.DefaultId));
    }
    const UByteArray data = body.mid(headerSize, dataSize);
    ItemInfo info;
    UString changes;
    if (storeSize == 0) {
        info.number("Changes", dataSize / sizeof(DEFAULT_SETTINGS_CHANGE));
        changes = changesText(context, section, data);
    }
    const UModelIndex settings =
        model->addItem(model->headerSize(section), Types::DefaultSettings, 0, name, UString(),
                       boards.lines() + restOfChanges(rows) + info.below() + changes, body.left(headerSize), data,
                       UByteArray(), section);
    if (storeSize == 0)
        return U_SUCCESS;
    (void)parseSettingsStore(context, settings);
    const UINT32 end = headerSize + storeSize;
    if (end < (UINT32)body.size())
        parseRest(context, section, settings, end);
    return U_SUCCESS;
}
