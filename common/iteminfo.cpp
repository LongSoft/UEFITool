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

void ItemInfo::range(const char* label, const UINT32 first, const UINT32 last)
{
    text(label, usprintf("%08Xh-%08Xh", first, last));
}

void ItemInfo::yesNo(const char* label, const bool value)
{
    const char* word = value ? "Yes" : "No";
    text(label, UString(word));
}

void ItemInfo::named(const char* label, const UINT64 value, const UString & name, const UINT32 digits)
{
    text(label, hexNumber(value, digits) + UString(" (") + name + UString(")"));
}

// The names go behind the value in parentheses, or alone when there is no value to show. When they don't fit on
// that line, each gets one of its own below the label
void ItemInfo::list(const char* label, const UString & value, const std::vector<UString> & values)
{
    UString oneLine("none");
    if (!values.empty())
        oneLine = values[0];
    for (size_t i = 1; i < values.size(); i++)
        oneLine += UString(", ") + values[i];
    if (!value.isEmpty())
        oneLine = value + UString(" (") + oneLine + UString(")");
    const int length = (int)strlen(label) + (int)strlen(LABEL_END) + (int)oneLine.length();
    if (length <= MAX_INFO_LINE_LENGTH) {
        text(label, oneLine);
        return;
    }

    if (value.isEmpty())
        info += UString(label) + UString(":\n");
    else
        text(label, value);
    for (size_t i = 0; i < values.size(); i++)
        info += detailIndent(label) + values[i] + UString("\n");
}

void ItemInfo::names(const char* label, const std::vector<UString> & values)
{
    list(label, UString(), values);
}

void ItemInfo::bits(const char* label, const UINT64 value, const std::vector<const char*> & bitNames,
                    const UINT32 digits)
{
    UINT64 unknown = value;
    std::vector<UString> values;
    for (size_t i = 0; i < bitNames.size(); i++) {
        const UINT64 bit = 1ULL << i;
        if ((value & bit) == 0 || bitNames[i] == NULL)
            continue;
        values.push_back(UString(bitNames[i]));
        unknown &= ~bit;
    }
    if (unknown != 0)
        values.push_back(UString("unknown ") + hexNumber(unknown, 0));
    list(label, hexNumber(value, digits), values);
}

void ItemInfo::result(const char* label, const bool valid)
{
    const char* word = valid ? "valid" : "invalid";
    text(label, UString(word));
}

void ItemInfo::notVerified(const char* label, const char* reason)
{
    text(label, UString("not verified, ") + UString(reason));
}

void ItemInfo::checksum(const char* label, const UINT64 stored, const UINT64 computed, const UINT32 digits)
{
    UString value = hexNumber(stored, digits);
    if (stored == computed)
        value += UString(", valid");
    else
        value += UString(", invalid, should be ") + hexNumber(computed, digits);
    text(label, value);
}

void ItemInfo::hash(const char* label, const std::string & stored, const std::string & computed)
{
    result(label, stored == computed);
    if (stored == computed)
        return;
    const UString indent = detailIndent(label);
    info += indent + UString("Stored hash: ") + hexBytes(stored) + UString("\n");
    info += indent + UString("Computed hash: ") + hexBytes(computed) + UString("\n");
}
