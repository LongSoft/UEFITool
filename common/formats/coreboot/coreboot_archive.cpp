/* coreboot_archive.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of coreboot archives, called through the table of formats.
 */

#include "coreboot_archive.h"

#include <string>
#include <vector>

#include "../../bytereader.h"
#include "../../iteminfo.h"
#include "../../parsercontext.h"
#include "../../rawarea.h"
#include "../../types.h"
#include "../../utility.h"
#include "../formats.h"

// The name up to its zero, or an empty string if it isn't printable or has no end
static std::string entryName(const COREBOOT_ARCHIVE_ENTRY & entry)
{
    std::string name;
    for (size_t i = 0; i < sizeof(entry.Name) && entry.Name[i] != 0; i++) {
        if (entry.Name[i] < ' ' || entry.Name[i] > '~')
            return std::string();
        name += entry.Name[i];
    }
    return name.size() < sizeof(entry.Name) ? name : std::string();
}

// The files have to fill the archive behind the entries without gaps, as they do in every real one. The entries
// are read one by one up to the first wrong one, because the search tries this at every signature
static bool readArchive(const ByteReader & reader, const UINT32 offset, COREBOOT_ARCHIVE_HEADER & header,
                        std::vector<COREBOOT_ARCHIVE_ENTRY> & entries)
{
    if (!reader.read(offset, header)
        || header.Signature != COREBOOT_ARCHIVE_SIGNATURE
        || header.Version != COREBOOT_ARCHIVE_VERSION)
        return false;
    if (header.FileCount == 0 || !reader.fits(offset, header.Size))
        return false;
    UINT64 end = sizeof(header) + (UINT64)header.FileCount * sizeof(COREBOOT_ARCHIVE_ENTRY);
    if (end > header.Size)
        return false;
    UINT64 entryOffset = (UINT64)offset + sizeof(header);
    COREBOOT_ARCHIVE_ENTRY entry;
    for (UINT32 i = 0; i < header.FileCount; i++) {
        if (!reader.read(entryOffset, entry) || entry.Offset != end || entryName(entry).empty())
            return false;
        entries.push_back(entry);
        entryOffset += sizeof(entry);
        end += entry.Size;
    }
    return end == header.Size;
}

UINT32 corebootArchiveSize(RawAreaSearch & search, const UINT32 offset)
{
    COREBOOT_ARCHIVE_HEADER header;
    std::vector<COREBOOT_ARCHIVE_ENTRY> entries;
    return readArchive(search.reader, offset, header, entries) ? (UINT32)header.Size : 0;
}

USTATUS parseCorebootArchive(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                             const UModelIndex & parent)
{
    TreeModel* model = context.model;
    COREBOOT_ARCHIVE_HEADER header;
    std::vector<COREBOOT_ARCHIVE_ENTRY> entries;
    if (!readArchive(ByteReader(data), 0, header, entries))
        return U_INVALID_PARAMETER;

    ItemInfo info;
    info.hex("Version", header.Version);
    info.number("File count", entries.size());
    const ItemFixedState fixed = fixedStateInRawArea(model, parent);
    const UINT32 headerSize = entries[0].Offset;
    const UModelIndex index = model->addItem(localOffset, Types::CorebootArchive, 0, UString("Coreboot archive"),
                                             UString(), info.toString(), data.left((int)headerSize),
                                             data.mid((int)headerSize), UByteArray(), fixed, parent);
    for (size_t i = 0; i < entries.size(); i++) {
        if (entries[i].Size == 0)
            continue;
        const UString name(entryName(entries[i]).c_str());
        ItemInfo fileInfo;
        fileInfo.text("File name", name);
        const UModelIndex file = model->addItem(
            entries[i].Offset, Types::CorebootArchiveFile, 0, UString("Archive file"), name, fileInfo.toString(),
            UByteArray(), data.mid((int)entries[i].Offset, (int)entries[i].Size), UByteArray(), fixed, index);
        (void)parseRawArea(context, file);
    }
    return U_SUCCESS;
}
