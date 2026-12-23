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

#include "files.h"
#include "formats/uefi/uefi_image_descriptor.h"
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

UString actionWord(const ImageChange & change)
{
    switch (change.kind) {
        case ChangeKinds::ReplaceBody:
            if (change.source.isEmpty()) // Patches have no file
                return UString("Patch");
            return UString("Replace");
        case ChangeKinds::Replace: return UString("Replace");
        case ChangeKinds::Remove:  return UString("Remove");
        case ChangeKinds::Keep:    return UString("Keep");
    }
    return UString("Insert");
}

// What follows the word: the item, its new data, and where it is
static UString restOfChange(const TreeModel & model, const ImageChange & change)
{
    const UString name = nameOf(model, change.index);
    const UString & source = change.source;
    UString text = name;
    switch (change.kind) {
        case ChangeKinds::Replace: text += UString(" with ") + source; break;
        case ChangeKinds::ReplaceBody:
            if (!source.isEmpty())
                text = UString("the body of ") + name + UString(" with ") + source;
            break;
        case ChangeKinds::InsertBefore: text = source + UString(" before ") + name; break;
        case ChangeKinds::InsertBehind: text = source + UString(" after ") + name; break;
        case ChangeKinds::InsertInto:   text = source + UString(" into ") + name; break;
        case ChangeKinds::Keep:         text += UString(" in place"); break;
    }
    return inOneLine(text + UString(" (") + positionOf(model, change.index) + UString(")"));
}

UString changeToText(const TreeModel & model, const ImageChange & change)
{
    return actionWord(change) + UString(" ") + restOfChange(model, change);
}

std::vector<UString> remarkToText(const TreeModel & model, const ListRemark & remark, const bool hasNumber)
{
    std::vector<UString> lines(1, inOneLine(remark.text));
    if (remark.line != 0 && hasNumber)
        lines[0] = usprintf("Line %u: ", remark.line) + lines[0];
    const std::vector<UModelIndex> & matches = remark.matches;
    for (size_t i = 0; i < matches.size(); i++)
        lines.push_back(usprintf("  %u/%u  ", (UINT32)i + 1, (UINT32)matches.size())
                        + inOneLine(nameOf(model, matches[i]))
                        + UString(" (")
                        + positionOf(model, matches[i])
                        + UString(")"));
    return lines;
}

// A volume or a picture can be in an image any number of times, and a question has to stay on the screen
static const size_t maxPlacesListed = 10;

static void addPlaces(const TreeModel & model, const std::vector<UModelIndex> & items,
                      std::vector<UString> & lines)
{
    for (size_t i = 0; i < items.size() && i < maxPlacesListed; i++)
        lines.push_back(UString("  ") + positionOf(model, items[i]));
    if (items.size() > maxPlacesListed)
        lines.push_back(usprintf("  and %u more", (UINT32)(items.size() - maxPlacesListed)));
}

std::vector<UString> copiesToText(const TreeModel & model, const UModelIndex & index, const ItemCopies & copies)
{
    std::vector<UModelIndex> places(1, index);
    places.insert(places.end(), copies.same.begin(), copies.same.end());
    std::vector<UString> lines;
    lines.push_back(inOneLine(nameOf(model, index))
                    + usprintf(" is in the image %u times with the same contents:", (UINT32)places.size()));
    addPlaces(model, places, lines);
    lines[1] += UString(" (the one you chose)");
    if (copies.others.size() == 1)
        lines.push_back(UString("1 file with the same GUID has other contents and stays as it is:"));
    else if (!copies.others.empty())
        lines.push_back(usprintf("%u files with the same GUID have other contents and stay as they are:",
                                 (UINT32)copies.others.size()));
    addPlaces(model, copies.others, lines);
    return lines;
}

std::vector<UString> firstLines(const std::vector<UString> & lines, const size_t limit)
{
    if (lines.size() <= limit)
        return lines;
    std::vector<UString> first(lines.begin(), lines.begin() + (limit - 1));
    first.push_back(usprintf("and %u more lines", (UINT32)(lines.size() - first.size())));
    return first;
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

std::string partText(const std::string & heading, const std::vector<UString> & lines)
{
    if (lines.empty())
        return std::string();
    std::string text = heading + "\n";
    for (size_t i = 0; i < lines.size(); i++)
        text += "  " + uToUtf8(lines[i]) + "\n";
    return text;
}

static ImageChange withoutFolder(const ImageChange & change)
{
    ImageChange changed = change;
    changed.source = uFromUtf8(nameAlone(uToUtf8(change.source)));
    return changed;
}

std::string changesPart(const TreeModel & model, const std::vector<ImageChange> & changes, const bool hasFolders)
{
    std::vector<UString> lines;
    for (size_t i = 0; i < changes.size(); i++) {
        const ImageChange change = hasFolders ? changes[i] : withoutFolder(changes[i]);
        lines.push_back(changeToText(model, change));
    }
    return partText("Changes", lines);
}

std::string effectsPart(const BuildOutcome & outcome, const std::vector<UINT8> & allowed)
{
    return partText("What they lead to", outcomeToText(outcome, allowed));
}

std::string donePart(const TreeModel & model, const std::vector<BuildLogEntry> & log)
{
    return partText("What was done", buildLogToText(model, log));
}

std::string sha256Text(const UByteArray & bytes)
{
    const UByteArray digits = hashOf(TCG_HASH_ALGORITHM_ID_SHA256, bytes).toHex();
    return std::string(digits.constData(), (size_t)digits.size());
}

std::string logFileText(const std::string & program, const ParsedImage & image,
                        const std::vector<ImageChange> & changes, const BuildOutcome & outcome,
                        const std::vector<UINT8> & allowed, const std::vector<UString> & notApplied)
{
    std::string newImage = "New image: none\n";
    if (outcome.refusals.empty())
        newImage = "New image SHA-256: " + sha256Text(outcome.image) + "\n";
    std::string text = program + "\n";
    text += "Image SHA-256: " + sha256Text(image.bytes) + "\n";
    text += newImage;
    text += "\n";
    text += partText("Not applied", notApplied);
    text += changesPart(image.model, changes, false);
    text += effectsPart(outcome, allowed);
    text += donePart(image.model, outcome.log);
    return text;
}

UString verdictOf(const BuildOutcome & outcome)
{
    if (!outcome.refusals.empty()) {
        const UString reason = inOneLine(outcome.refusals[0].tried.text);
        const UString verdict = UString("Can't be saved") + UString(": ") + reason;
        if (outcome.refusals.size() == 1)
            return verdict;
        return verdict + usprintf(" (and %u more)", (UINT32)outcome.refusals.size() - 1);
    }
    if (!outcome.isChanged)
        return UString("Nothing to save, as the changes leave the image as it was");
    if (outcome.questions.empty())
        return UString("Can be saved");
    if (outcome.questions.size() == 1)
        return UString("Can be saved after 1 question");
    return usprintf("Can be saved after %u questions", (UINT32)outcome.questions.size());
}

namespace {

enum : UINT8 { HeadingLevel = 0, MainLevel = 1, DetailLevel = 2 };

// Puts lines below headings, which are only there if something is below them
class ReportWriter {
public:
    void beginPart(const char* const partHeading) { heading = UString(partHeading); }
    void add(const UINT8 level, const char* const word, const OutcomeLine & about, const UINT32 change = 0)
    {
        if (!heading.isEmpty()) {
            const ReportLine line = { HeadingLevel, heading, UString(), UModelIndex(), 0 };
            lines.push_back(line);
            heading = UString();
        }
        const ReportLine line = { level, UString(word), inOneLine(about.text), about.index, change };
        lines.push_back(line);
    }
    std::vector<ReportLine> lines;

private:
    UString heading;
};

} // namespace

static void addRefusal(ReportWriter & report, const BuildRefusal & refusal)
{
    report.add(MainLevel, "Refused", refusal.tried);
    if (!refusal.inTheWay.text.isEmpty())
        report.add(DetailLevel, "In the way", refusal.inTheWay);
    const OutcomeLine wayOut = { UModelIndex(), refusal.waysOut };
    if (!refusal.waysOut.isEmpty())
        report.add(DetailLevel, "Way out", wayOut);
}

std::vector<ReportLine> reportOf(const TreeModel & model, const std::vector<NumberedChange> & changes,
                                 const BuildOutcome & outcome)
{
    ReportWriter report;
    report.beginPart("What is in the way");
    for (size_t i = 0; i < outcome.refusals.size(); i++)
        addRefusal(report, outcome.refusals[i]);
    report.beginPart("Changes");
    for (size_t i = 0; i < changes.size(); i++) {
        const ImageChange change = withoutFolder(changes[i].change);
        const OutcomeLine about = { change.index, restOfChange(model, change) };
        report.add(MainLevel, uToUtf8(actionWord(change)).c_str(), about, changes[i].number);
    }
    report.beginPart("What this leads to");
    for (size_t i = 0; i < outcome.questions.size(); i++) {
        const OutcomeLine asked = { UModelIndex(), outcome.questions[i].text };
        report.add(MainLevel, "Asks on saving", asked);
        for (size_t k = 0; k < outcome.questions[i].items.size(); k++)
            report.add(DetailLevel, "", outcome.questions[i].items[k]);
    }
    for (size_t i = 0; i < outcome.notes.size(); i++)
        report.add(MainLevel, "Note", outcome.notes[i]);
    return report.lines;
}
