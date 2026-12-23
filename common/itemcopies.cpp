/* itemcopies.cpp

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#include "itemcopies.h"

#include <algorithm>
#include <cstring>

#include "bytereader.h"
#include "formats/uefi/uefi_file.h"
#include "formats/uefi/uefi_section.h"
#include "rebaseimage.h"
#include "records.h"
#include "types.h"

// Whether two images are the same code linked for different addresses
static bool isRelinked(const UByteArray & first, const UByteArray & second)
{
    UINT64 firstBase = 0;
    UINT64 secondBase = 0;
    if (first.size() != second.size() || !imageBaseOf(first, firstBase) || !imageBaseOf(second, secondBase))
        return false;
    UByteArray moved = first;
    return rebaseImage(moved, (UINT32)(secondBase - firstBase)) && moved == second;
}

// Whether two items hold the same, packed or not, with the code in them linked for any address
static bool areSame(const TreeModel & model, const UModelIndex & first, const UModelIndex & second)
{
    if (model.type(first) != model.type(second) || model.subtype(first) != model.subtype(second))
        return false;
    const UByteArray body = model.body(first);
    if (body == model.body(second))
        return true;
    const int count = model.rowCount(first);
    if (count != model.rowCount(second))
        return false;
    if (count == 0) {
        const UINT8 subtype = model.subtype(first);
        const bool isCode = model.type(first) == Types::Section
            && (subtype == EFI_SECTION_PE32 || subtype == EFI_SECTION_TE || subtype == EFI_SECTION_PIC);
        return isCode && isRelinked(body, model.body(second));
    }
    for (int i = 0; i < count; i++) {
        if (!areSame(model, model.index(i, 0, first), model.index(i, 0, second)))
            return false;
    }
    return true;
}

bool fileGuidOf(const TreeModel & model, const UModelIndex & file, EFI_GUID & guid)
{
    FILE_RECORD fileRecord = { };
    if (model.type(file) != Types::File || !model.record(file, fileRecord))
        return false;
    guid = fileRecord.guid;
    return true;
}

// Whether two items are files with one GUID, and not for padding
static bool haveOneGuid(const TreeModel & model, const UModelIndex & first, const UModelIndex & second)
{
    EFI_GUID firstGuid = { };
    EFI_GUID secondGuid = { };
    return fileGuidOf(model, first, firstGuid)
        && fileGuidOf(model, second, secondGuid)
        && memcmp(&firstGuid, &secondGuid, sizeof(firstGuid)) == 0
        && model.subtype(second) != EFI_FV_FILETYPE_PAD;
}

// Finds the files with the GUID of one and sorts them by whether they hold the same
static void findFileCopies(const TreeModel & model, const UModelIndex & file, const UModelIndex & index,
                           ItemCopies & copies)
{
    if (model.action(index) == Actions::Remove)
        return;
    if (index != file && haveOneGuid(model, file, index)) {
        if (areSame(model, file, index))
            copies.same.push_back(index);
        else
            copies.others.push_back(index);
    }
    for (int i = 0; i < model.rowCount(index); i++)
        findFileCopies(model, file, model.index(i, 0, index), copies);
}

static ItemCopies copiesOfFile(const TreeModel & model, const UModelIndex & file)
{
    ItemCopies copies;
    if (file.isValid() && model.subtype(file) != EFI_FV_FILETYPE_PAD)
        findFileCopies(model, file, model.index(0, 0), copies);
    return copies;
}

static ItemCopies copiesOfVolume(const TreeModel & model, const UModelIndex & volume)
{
    ItemCopies copies;
    const std::vector<ItemRecord> records = model.records(volume, RecordKinds::VolumeCopy);
    for (size_t i = 0; i < records.size(); i++) {
        VOLUME_COPY_RECORD copyRecord = { };
        if (!ByteReader(records[i].data).read(0, copyRecord))
            continue;
        UModelIndex copy = model.findByBase(copyRecord.base);
        while (copy.isValid() && model.type(copy) != Types::Volume)
            copy = model.parent(copy);
        if (copy.isValid())
            copies.same.push_back(copy);
    }
    return copies;
}

// Where a section is in its file, from the innermost item outwards
static std::vector<int> rowsInFile(const TreeModel & model, const UModelIndex & section, const UModelIndex & file)
{
    std::vector<int> rows;
    for (UModelIndex index = section; index.isValid() && index != file; index = model.parent(index))
        rows.push_back(index.row());
    return rows;
}

// The section at the same place in each copy of the file
static ItemCopies copiesOfSection(const TreeModel & model, const UModelIndex & section)
{
    const UModelIndex file = model.findParentOfType(section, Types::File);
    const std::vector<int> rows = rowsInFile(model, section, file);
    ItemCopies copies = copiesOfFile(model, file);
    for (size_t i = 0; i < copies.same.size(); i++) {
        for (size_t k = rows.size(); k > 0; k--)
            copies.same[i] = model.index(rows[k - 1], 0, copies.same[i]);
    }
    return copies;
}

ItemCopies copiesOf(const TreeModel & model, const UModelIndex & index)
{
    switch (model.type(index)) {
        case Types::File:    return copiesOfFile(model, index);
        case Types::Section: return copiesOfSection(model, index);
        case Types::Volume:  return copiesOfVolume(model, index);
    }
    return ItemCopies();
}

bool areCopies(const TreeModel & model, const UModelIndex & first, const UModelIndex & second)
{
    const UINT8 type = model.type(first);
    if (type != model.type(second))
        return false;
    if (type == Types::Volume) {
        const std::vector<UModelIndex> same = copiesOfVolume(model, first).same;
        return std::find(same.begin(), same.end(), second) != same.end();
    }
    UModelIndex firstFile = first;
    UModelIndex secondFile = second;
    if (type == Types::Section) {
        firstFile = model.findParentOfType(first, Types::File);
        secondFile = model.findParentOfType(second, Types::File);
        if (rowsInFile(model, first, firstFile) != rowsInFile(model, second, secondFile))
            return false;
    }
    return firstFile != secondFile
        && model.subtype(firstFile) != EFI_FV_FILETYPE_PAD
        && haveOneGuid(model, firstFile, secondFile)
        && areSame(model, firstFile, secondFile);
}
