/* iteminfo.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

  The info of a tree item, built line by line.
 */

#include "iteminfo.h"

#include <cinttypes>
#include <cstring>

#include "utility.h"

// Longer lines don't fit into the GUI's info window at its default width
static const int MAX_INFO_LINE_LENGTH = 60;

static const char LABEL_END[] = ": ";
static const int DETAIL_INDENT = 2;

static UString hexNumber(const UINT64 value, const UINT32 digits)
{
    return usprintf("%0*" PRIX64 "h", (int)digits, value);
}

// What stands in front of the lines that belong to a label
static UString detailIndent(const char* label)
{
    return urepeated(' ', (int)strspn(label, " ") + DETAIL_INDENT);
}

// A text from the image can hold line breaks. Its further lines are indented below the label, so that none of
// them passes for a line with a label of its own
void ItemInfo::text(const char* label, const UString & value)
{
    UString lines = value;
    lines.findreplace(UString("\r\n"), UString("\n"));
    lines.findreplace(UString("\r"), UString("\n"));
    while (lines.endsWith("\n"))
        lines = lines.left(lines.length() - 1);
    lines.findreplace(UString("\n"), UString("\n") + detailIndent(label));
    info += UString(label) + UString(LABEL_END) + lines + UString("\n");
}

void ItemInfo::number(const char* label, const UINT64 value)
{
    text(label, usprintf("%" PRIu64, value));
}

void ItemInfo::hex(const char* label, const UINT64 value, const UINT32 digits)
{
    text(label, hexNumber(value, digits));
}

void ItemInfo::size(const char* label, const UINT32 value)
{
    text(label, usprintf("%Xh (%u)", value, value));
}

void ItemInfo::yesNo(const char* label, const bool value)
{
    const char* word = value ? "Yes" : "No";
    text(label, UString(word));
}

void ItemInfo::checksum(const char* label, const UINT64 stored, const UINT64 computed, const UINT32 digits)
{
    UString result = hexNumber(stored, digits);
    if (stored == computed)
        result += UString(", valid");
    else
        result += UString(", invalid, should be ") + hexNumber(computed, digits);
    text(label, result);
}

void ItemInfo::hash(const char* label, const std::string & stored, const std::string & computed)
{
    if (stored == computed) {
        text(label, UString("valid"));
        return;
    }
    const UString indent = detailIndent(label);
    text(label, UString("invalid"));
    info += indent + UString("Stored hash: ") + hexBytes(stored) + UString("\n");
    info += indent + UString("Computed hash: ") + hexBytes(computed) + UString("\n");
}

void ItemInfo::names(const char* label, const std::vector<UString> & values)
{
    if (values.empty()) {
        text(label, UString("none"));
        return;
    }
    UString oneLine = values[0];
    for (size_t i = 1; i < values.size(); i++)
        oneLine += UString(", ") + values[i];
    const int length = (int)strlen(label) + (int)strlen(LABEL_END) + (int)oneLine.length();
    if (length <= MAX_INFO_LINE_LENGTH) {
        text(label, oneLine);
        return;
    }
    info += UString(label) + UString(":\n");
    for (size_t i = 0; i < values.size(); i++)
        info += detailIndent(label) + values[i] + UString("\n");
}
