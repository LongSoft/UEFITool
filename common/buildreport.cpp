/* buildreport.cpp

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#include "buildreport.h"

#include <algorithm>

#include "utility.h"

UString inOneLine(const UString & text)
{
    static const UINT8 DELETE_CHARACTER = 0x7F;
    // In UTF-8, C2h with one of 80h to 9Fh behind it is a control character too
    static const UINT8 SECOND_SET = 0xC2;
    static const UINT8 SECOND_SET_LAST = 0x9F;
    const std::string bytes = uToUtf8(text);
    std::string line;
    for (size_t i = 0; i < bytes.size(); i++) {
        const UINT8 byte = (UINT8)bytes[i];
        const UINT8 next = i + 1 < bytes.size() ? (UINT8)bytes[i + 1] : 0;
        const bool isInSecondSet = byte == SECOND_SET && next >= 0x80 && next <= SECOND_SET_LAST;
        if (isInSecondSet)
            i++;
        const bool isControl = byte < ' ' || byte == DELETE_CHARACTER || isInSecondSet;
        line += isControl ? '?' : bytes[i];
    }
    return uFromUtf8(line);
}

static std::vector<UString> eachInOneLine(const std::vector<UString> & texts)
{
    std::vector<UString> lines;
    for (size_t i = 0; i < texts.size(); i++)
        lines.push_back(inOneLine(texts[i]));
    return lines;
}

static UString pathOf(const UModelIndex & index)
{
    UString rows;
    for (UModelIndex item = index; item.isValid(); item = item.parent()) {
        const UString row = usprintf("%u", (UINT32)item.row());
        if (rows.isEmpty())
            rows = row;
        else
            rows = row + UString(".") + rows;
    }
    return rows;
}

UString positionOf(const TreeModel & model, const UModelIndex & index)
{
    if (!model.inImage(index))
        return pathOf(index) + UString(" in packed data");
    return pathOf(index) + usprintf(" at %Xh", model.base(index));
}

UString changeToText(const TreeModel & model, const ImageChange & change)
{
    const UString name = nameOf(model, change.index);
    const UString & source = change.source;
    UString text;
    switch (change.kind) {
        case ChangeKinds::Replace: text = UString("Replace ") + name + UString(" with ") + source; break;
        case ChangeKinds::ReplaceBody:
            text = UString("Replace the body of ") + name + UString(" with ") + source;
            if (source.isEmpty()) // Patches have no file
                text = UString("Patch ") + name;
            break;
        case ChangeKinds::InsertBefore: text = UString("Insert ") + source + UString(" before ") + name; break;
        case ChangeKinds::InsertBehind: text = UString("Insert ") + source + UString(" after ") + name; break;
        case ChangeKinds::InsertInto:   text = UString("Insert ") + source + UString(" into ") + name; break;
        case ChangeKinds::Remove:       text = UString("Remove ") + name; break;
        case ChangeKinds::Keep:         text = UString("Keep ") + name + UString(" in place"); break;
    }
    return inOneLine(text + UString(" (") + positionOf(model, change.index) + UString(")"));
}

std::vector<UString> outcomeToText(const BuildOutcome & outcome, const std::vector<UINT8> & allowed)
{
    std::vector<UString> lines;
    for (size_t i = 0; i < outcome.refusals.size(); i++) {
        const BuildRefusal & refusal = outcome.refusals[i];
        lines.push_back(UString("Refused: ") + refusal.tried.text);
        if (!refusal.inTheWay.text.isEmpty())
            lines.push_back(UString("  In the way: ") + refusal.inTheWay.text);
        if (!refusal.waysOut.isEmpty())
            lines.push_back(UString("  Way out: ") + refusal.waysOut);
    }
    for (size_t i = 0; i < outcome.questions.size(); i++) {
        const BuildQuestion & question = outcome.questions[i];
        UString word("Question ");
        if (std::find(allowed.begin(), allowed.end(), question.risk) != allowed.end())
            word = UString("Allowed ");
        lines.push_back(word + riskName(question.risk) + UString(": ") + question.text);
        for (size_t k = 0; k < question.items.size(); k++)
            lines.push_back(UString("  ") + question.items[k].text);
    }
    for (size_t i = 0; i < outcome.notes.size(); i++)
        lines.push_back(UString("Note: ") + outcome.notes[i].text);
    return eachInOneLine(lines);
}

UString causesToText(const BuildLogEntry & entry)
{
    if (entry.causes.empty())
        return UString();
    UString items = UString("[") + pathOf(entry.causes[0]) + UString("]");
    for (size_t i = 1; i < entry.causes.size(); i++)
        items += UString(", [") + pathOf(entry.causes[i]) + UString("]");
    if (entry.result == BuildResults::Kept || entry.result == BuildResults::Copied)
        return UString(", covered by ") + items;
    if (isDecision(entry.result))
        return UString(": ") + items;
    return UString(", as ") + items + UString(" changed");
}

std::vector<UString> buildLogToText(const TreeModel & model, const std::vector<BuildLogEntry> & log)
{
    std::vector<UString> lines;
    for (size_t i = 0; i < log.size(); i++) {
        const BuildLogEntry & entry = log[i];
        UString item = nameOf(model, entry.index);
        if (entry.index.isValid())
            item = UString("[") + pathOf(entry.index) + UString("] ") + item;
        lines.push_back(item + UString(": ") + entry.text + causesToText(entry));
    }
    return eachInOneLine(lines);
}
