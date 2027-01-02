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

#include <algorithm>
#include <cinttypes>
#include <cstring>
#include <sstream>
#include <string>
#include <utility>

#include "utility.h"

// Longer lines don't fit into the GUI's info window at its default width
static const int MAX_INFO_LINE_LENGTH = 60;

// The rows that one list shows, several times what the longest ones of real images need
static const UINT32 MAX_ROWS_OF_LIST = 10000;

static const char LABEL_END[] = ": ";
static const int DETAIL_INDENT = 2;

static UString hexNumber(const UINT64 value, const UINT32 digits)
{
    return usprintf("%0*" PRIX64 "h", (int)digits, value);
}

static UString joined(const std::vector<UString> & values)
{
    if (values.empty())
        return UString("none");
    UString line = values[0];
    for (size_t i = 1; i < values.size(); i++)
        line += UString(", ") + values[i];
    return line;
}

static bool fits(const char* label, const UString & value)
{
    return (int)strlen(label) + (int)strlen(LABEL_END) + (int)value.length() <= MAX_INFO_LINE_LENGTH;
}

// What stands in front of the lines that belong to a label
static UString detailIndent(const char* label)
{
    return urepeated(' ', (int)strspn(label, " ") + DETAIL_INDENT);
}

// A text from the image can hold line breaks. Its further lines are indented below the label, so that none of
// them passes for a line with a label of its own. Characters that control a terminal become question marks
static UString indentedLines(const char* label, const UString & value)
{
    UString lines = value;
    lines.replace(UString("\r\n"), UString("\n"));
    lines.replace(UString("\r"), UString("\n"));
    int length = (int)lines.length();
    while (length > 0 && lines[length - 1] == '\n')
        length--;
    lines = inPrintableLines(lines.left(length));
    lines.replace(UString("\n"), UString("\n") + detailIndent(label));
    return lines;
}

void ItemInfo::text(const char* label, const UString & value)
{
    info += UString(label) + UString(LABEL_END) + indentedLines(label, value) + UString("\n");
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
    UString oneLine = joined(values);
    if (!value.isEmpty())
        oneLine = value + UString(" (") + oneLine + UString(")");
    if (fits(label, oneLine)) {
        text(label, oneLine);
        return;
    }

    if (value.isEmpty())
        info += UString(label) + UString(":\n");
    else
        text(label, value);
    for (size_t i = 0; i < values.size(); i++)
        info += detailIndent(label) + indentedLines(label, values[i]) + UString("\n");
}

void ItemInfo::names(const char* label, const std::vector<UString> & values)
{
    list(label, UString(), values);
}

void ItemInfo::names(const char* label, const UINT64 value, const std::vector<UString> & values,
                     const UINT32 digits)
{
    list(label, hexNumber(value, digits), values);
}

// The numbers fill the lines below the label when one line doesn't hold them
void ItemInfo::numbers(const char* label, const std::vector<UString> & values)
{
    const UString oneLine = joined(values);
    if (fits(label, oneLine)) {
        text(label, oneLine);
        return;
    }

    info += UString(label) + UString(":");
    int length = MAX_INFO_LINE_LENGTH;
    for (size_t i = 0; i < values.size(); i++) {
        UString number = values[i];
        if (i + 1 < values.size())
            number += UString(",");
        length += 1 + (int)number.length();
        if (length > MAX_INFO_LINE_LENGTH) {
            number = detailIndent(label) + number;
            length = (int)number.length();
            info += UString("\n") + number;
        }
        else {
            info += UString(" ") + number;
        }
    }
    info += UString("\n");
}

void ItemInfo::phrases(const char* label, const UString & value)
{
    UString lines = value;
    if (!fits(label, value))
        lines.replace(UString(", "), UString("\n"));
    text(label, lines);
}

void ItemInfo::bits(const char* label, const UINT64 value, const std::vector<const char*> & bitNames,
                    const UINT32 digits)
{
    std::vector<BitName> named;
    for (size_t i = 0; i < bitNames.size(); i++) {
        const BitName bit = { 1ULL << i, bitNames[i] };
        if (bit.name)
            named.push_back(bit);
    }
    bitsByMask(label, value, named, digits);
}

void ItemInfo::bitsByMask(const char* label, const UINT64 value, const std::vector<BitName> & bitNames,
                          const UINT32 digits)
{
    UINT64 unknown = value;
    std::vector<UString> values;
    for (size_t i = 0; i < bitNames.size(); i++) {
        if ((value & bitNames[i].mask) == 0)
            continue;
        values.push_back(UString(bitNames[i].name));
        unknown &= ~bitNames[i].mask;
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
    phrases(label, UString("not verified, ") + UString(reason));
}

bool ItemInfo::checksum(const char* label, const UINT64 stored, const UINT64 computed, const UINT32 digits)
{
    const bool isValid = stored == computed;
    UString value = hexNumber(stored, digits);
    if (isValid)
        value += UString(", valid");
    else
        value += UString(", invalid, should be ") + hexNumber(computed, digits);
    phrases(label, value);
    return isValid;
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

void ItemInfo::rows(const char* heading, const std::vector<UString> & rows)
{
    info += UString(heading) + UString(":\n");
    for (size_t i = 0; i < rows.size(); i++)
        info += rows[i] + UString("\n");
}

bool RowLimit::take()
{
    if (shown == MAX_ROWS_OF_LIST || budget == 0) {
        leftOut++;
        return false;
    }
    shown++;
    budget--;
    return true;
}

UString RowLimit::rest() const
{
    return leftOut == 0 ? UString() : usprintf("and %u more", leftOut);
}

UString ItemInfo::lines() const
{
    if (info.isEmpty())
        return UString();
    return info.left(info.length() - 1);
}

UString ItemInfo::below() const
{
    if (info.isEmpty())
        return UString();
    return UString("\n") + lines();
}

static std::string withoutIndent(const std::string & line)
{
    return line.substr(std::min(line.find_first_not_of(' '), line.size()));
}

std::vector<InfoLine> wrongChecksums(const UString & info)
{
    std::vector<InfoLine> found;
    if (!info.contains(UString("hecksum")) || !info.contains(UString("invalid")))
        return found;
    // A value that doesn't fit on the line of its label goes on below it, without a label of its own
    std::vector<std::pair<std::string, std::string>> lines;
    std::istringstream stream(uToUtf8(info));
    std::string line;
    while (std::getline(stream, line)) {
        const size_t end = line.find(LABEL_END);
        if (end != std::string::npos)
            lines.push_back(
                std::make_pair(withoutIndent(line.substr(0, end)), line.substr(end + strlen(LABEL_END))));
        else if (!lines.empty())
            lines.back().second += ", " + withoutIndent(line);
    }
    for (size_t i = 0; i < lines.size(); i++) {
        const std::string & value = lines[i].second;
        const bool isWrong = value == "invalid" || value.find(", invalid, should be ") != std::string::npos;
        if (!isWrong || lines[i].first.find("hecksum") == std::string::npos)
            continue;
        const InfoLine wrong = { uFromUtf8(lines[i].first), uFromUtf8(value) };
        found.push_back(wrong);
    }
    return found;
}

static bool endsWith(const std::string & text, const std::string & end)
{
    return text.size() >= end.size() && text.compare(text.size() - end.size(), end.size(), end) == 0;
}

UString withoutWrongResults(const UString & info)
{
    static const std::string wrong = "invalid";
    static const std::string unverified = "not verified";
    static const std::string expected = "should be ";
    static const std::string computed = "Computed hash: ";
    std::string lines;
    std::istringstream stream(uToUtf8(info));
    std::string line;
    while (std::getline(stream, line)) {
        // What was computed says nothing either
        const std::string text = withoutIndent(line);
        if (text.compare(0, expected.size(), expected) == 0 || text.compare(0, computed.size(), computed) == 0)
            continue;
        const size_t sum = line.find(", " + wrong + ", " + expected);
        if (sum != std::string::npos)
            line = line.substr(0, sum) + ", " + unverified;
        if (text == wrong || endsWith(line, LABEL_END + wrong) || endsWith(line, ", " + wrong))
            line = line.substr(0, line.size() - wrong.size()) + unverified;
        lines += line + "\n";
    }
    if (!info.isEmpty() && !info.endsWith("\n"))
        lines.erase(lines.size() - 1);
    return uFromUtf8(lines);
}
