/* patternfinder.cpp

Copyright (c) 2016, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/
#include "patternfinder.h"
#include "../common/formats/uefi/uefi_section.h"
#include "../common/records.h"
#include "../common/types.h"
#include "../common/utility.h"
#include "ffsdumper.h"

#include <algorithm>

void PatternFinder::find(const SearchPattern & pattern, const Scope scope, const bool sections)
{
    withSections = sections;
    found.clear();
    places.clear();
    findIn(model->index(0, 0), pattern, scope);
}

void PatternFinder::findIn(const UModelIndex & index, const SearchPattern & pattern, const Scope scope)
{
    for (int i = 0; i < model->rowCount(index); i++)
        findIn(model->index(i, 0, index), pattern, scope);

    const std::vector<BytePattern> & forms = pattern.all();
    for (size_t i = 0; i < forms.size(); i++) {
        if (isInOwnData(index, forms[i], scope)) {
            add(index);
            return;
        }
    }
}

// Whether the header of an item is one of UEFI PI, or of what holds a volume. The headers of all other items, such
// as ACPI tables and NVRAM variables, are data of the file or area they are in, and count as its body
static bool hasFirmwareHeader(const UINT8 type)
{
    switch (type) {
        case Types::Capsule:
        case Types::Image:
        case Types::Region:
        case Types::Volume:
        case Types::File:
        case Types::Section: return true;
        default:             return false;
    }
}

// Whether a match is in the item, but not in one of its children, which are searched on their own
bool PatternFinder::isInOwnData(const UModelIndex & index, const BytePattern & pattern, const Scope scope) const
{
    const UByteArray header = model->header(index);
    const bool isHeader = hasFirmwareHeader(model->type(index));
    if ((scope == All || isHeader == (scope == Header)) && pattern.isIn(header))
        return true;
    if (scope == Header)
        return false;

    const UByteArray body = model->body(index);
    // A match that begins in the header and ends in the body
    if ((scope == All || !isHeader)
        && pattern.isIn(header.right(pattern.size() - 1) + body.left(pattern.size() - 1)))
        return true;

    const UByteArray unpacked = model->uncompressedData(index);
    if (model->rowCount(index) == 0)
        return pattern.isIn(body) || pattern.isIn(unpacked);
    // The children lie in the body, or in the data that was made from it
    if (unpacked.isEmpty())
        return isBetweenChildren(index, body, pattern);
    return pattern.isIn(body) || isBetweenChildren(index, unpacked, pattern);
}

// Whether a match in the data of the children is in none of them, as it begins in one and ends in the next, or is
// in bytes that are part of no child's header or body, such as those that align it
bool PatternFinder::isBetweenChildren(const UModelIndex & index, const UByteArray & data,
                                      const BytePattern & pattern) const
{
    const INT64 end = data.size();
    INT64 from = 0; // Matches that begin before it were looked for already, or are in a child
    for (int i = 0; i < model->rowCount(index); i++) {
        const UModelIndex child = model->index(i, 0, index);
        const INT64 childStart = (INT64)model->offset(child) - model->headerSize(index);
        const INT64 childEnd = childStart + model->headerSize(child) + model->bodySize(child);
        const INT64 to = std::min(end, childStart + pattern.size() - 1);
        if (from < childStart && pattern.isIn(data, (int)from, (int)to))
            return true;
        from = std::max(from, childEnd - pattern.size() + 1);
    }
    return from < end && pattern.isIn(data, (int)from, (int)end);
}

void PatternFinder::add(const UModelIndex & index)
{
    const UINT8 type = model->type(index);
    const UModelIndex file = type == Types::File ? index : model->findParentOfType(index, Types::File);
    UModelIndex section;
    if (type == Types::Section)
        section = index;
    else if (type != Types::File)
        section = model->findParentOfType(index, Types::Section);
    // A file in a volume in a section is not in a section itself
    const bool isInFile = section.isValid() && model->findParentOfType(section, Types::File) == file;
    if (!isInFile || (!withSections && model->subtype(section) != EFI_SECTION_FREEFORM_SUBTYPE_GUID))
        section = UModelIndex();

    const std::pair<UModelIndex, UModelIndex> key(file, section);
    if (places.insert(std::make_pair(key, found.size())).second) {
        Found result;
        result.file = file;
        result.section = section;
        found.push_back(result);
    }
    found[places[key]].items.push_back(index);
}

UString PatternFinder::lines() const
{
    UString text;
    for (size_t i = 0; i < found.size(); i++) {
        FILE_RECORD fileRecord = { };
        (void)model->record(found[i].file, fileRecord);
        // Scripts read the GUID, so it is never the name that the database has for it
        text += guidToUString(fileRecord.guid, false);
        const UModelIndex & section = found[i].section;
        if (withSections) {
            // The number that option -t takes for any section
            UINT8 sectionType = FfsDumper::IgnoreSectionType;
            if (section.isValid())
                sectionType = model->subtype(section);
            text += usprintf(" %02X", sectionType);
        }
        else if (section.isValid()) {
            FREEFORM_GUIDED_SECTION_RECORD sectionRecord = { };
            (void)model->record(section, sectionRecord);
            text += UString(" ") + guidToUString(sectionRecord.guid, false);
        }
        text += UString("\n");
    }
    return text;
}

std::vector<UModelIndex> PatternFinder::namedItems() const
{
    std::vector<UModelIndex> items;
    for (size_t i = 0; i < found.size(); i++) {
        if (found[i].section.isValid())
            items.push_back(found[i].section);
        else if (found[i].file.isValid())
            items.push_back(found[i].file);
        else
            items.insert(items.end(), found[i].items.begin(), found[i].items.end());
    }
    return items;
}
