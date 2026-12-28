/* lines.cpp

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#include "lines.h"

#include "../types.h"
#include "../utility.h"
#include "limits.h"
#include "names.h"

std::string utefTypeText(const UINT8 type)
{
    const char* const name = utefTypeName(type);
    return name ? name : "unknown";
}

std::string utefHex(const UINT64 number)
{
    static const char digits[] = "0123456789abcdef";
    static const UINT64 base = sizeof(digits) - 1;
    std::string text;
    for (UINT64 rest = number; rest != 0 || text.empty(); rest /= base)
        text.insert(text.begin(), digits[rest % base]);
    return "0x" + text;
}

JsonObject utefRange(const UINT64 at, const UINT64 size)
{
    JsonObject range;
    range.number("at", at).number("size", size);
    return range;
}

std::vector<JsonObject> utefRanges(const ItemPlace & place)
{
    std::vector<JsonObject> ranges;
    for (const PlaceRange & range : place)
        ranges.push_back(utefRange(range.at, range.size));
    return ranges;
}

JsonObject utefPointer(const ItemPointer & pointer, const std::string & path)
{
    JsonObject item;
    item.list("place", utefRanges(pointer.place)).text("type", utefTypeText(pointer.type));
    if (pointer.hasGuid)
        item.text("guid", uToUtf8(guidToUString(pointer.guid, false)));
    return item.text("path", path);
}

JsonObject utefPointer(const TreeModel & model, const UModelIndex & index)
{
    return utefPointer(pointerTo(model, index), rowsTo(model, index));
}

std::string utefVersion(const std::string & programVersion)
{
    return programVersion.substr(0, programVersion.find(' '));
}

JsonObject utefFile(const UByteArray & bytes)
{
    const UByteArray digits = hashOf(TCG_HASH_ALGORITHM_ID_SHA256, bytes).toHex();
    JsonObject file;
    file.text("sha256", std::string(digits.constData(), (size_t)digits.size()));
    file.number("size", (UINT64)bytes.size());
    return file;
}

std::vector<JsonObject> UtefLines::listForLine(const std::vector<JsonObject> & values)
{
    static const size_t mostBytes = UtefLimits::LineSize / 4; // Another quarter is for the other list
    size_t size = 0;
    size_t fitting = 0;
    while (fitting < values.size() && size + values[fitting].str().size() < mostBytes) {
        size += values[fitting].str().size() + 1; // The comma
        fitting++;
    }
    leftOutOfLists += values.size() - fitting;
    return std::vector<JsonObject>(values.begin(), values.begin() + (std::ptrdiff_t)fitting);
}

bool UtefLines::add(const JsonObject & line, const bool isNeeded)
{
    static const UINT64 keptLines = 1000; // For those that are needed
    static const UINT64 keptBytes = 8 * UtefLimits::LineSize;
    const std::string added = line.str() + "\n";
    // The first and the last line of the stream have their place in any case
    UINT64 mostLines = UtefLimits::Lines - 2;
    UINT64 mostBytes = UtefLimits::StreamSize - 2 * UtefLimits::LineSize;
    if (!isNeeded) {
        mostLines -= keptLines;
        mostBytes -= keptBytes;
    }
    const bool hasRoom = count < mostLines && text.size() + added.size() <= mostBytes;
    if (!hasRoom || added.size() > UtefLimits::LineSize + 1) {
        leftOut++;
        return false;
    }
    text += added;
    count++;
    return true;
}

void UtefLines::tellLeftOut()
{
    if (leftOut == 0 && leftOutOfLists == 0)
        return;
    std::string missing = leftOut == 1 ? "1 line" : std::to_string(leftOut) + " lines";
    if (leftOutOfLists > 0) {
        const std::string before = leftOut > 0 ? missing + " and " : std::string();
        missing = before + std::to_string(leftOutOfLists) + " of what lines list";
    }
    const std::string verb = leftOut + leftOutOfLists == 1 ? " has" : " have";
    (void)add(utefLeftOut(missing + verb + " no room here"), true);
}

JsonObject utefLeftOut(const std::string & text)
{
    JsonObject line;
    line.text("kind", "message").text("level", "warning").text("code", "items-left-out").text("text", text);
    return line;
}

JsonObject utefStart(const std::string & content, const std::string & program, const std::string & version)
{
    JsonObject line;
    line.text("kind", "start").text("format", "utef").number("version", 1).text("content", content);
    line.text("program", program).text("program_version", version);
    return line;
}

JsonObject utefProblem(const std::string & text)
{
    JsonObject line;
    line.text("kind", "problem").text("text", text);
    return line;
}

JsonObject utefEnd(const std::string & exit, const UINT64 exitCode)
{
    JsonObject line;
    line.text("kind", "end").text("exit", exit).number("exit_code", exitCode);
    return line;
}
