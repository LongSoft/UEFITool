/* outcomewriter.cpp

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#include "outcomewriter.h"

#include <algorithm>
#include <string>

#include "../utility.h"
#include "json.h"

// The names stand in the order of the numbers, which begin with 1
template <size_t count> static const char* nameAt(const char* const (&names)[count], const UINT8 number)
{
    return number >= 1 && number <= count ? names[number - 1] : NULL;
}

const char* utefResultName(const UINT8 result)
{
    static const char* const names[] = {
        "changed", "not-packed", "copied",    "kept",      "right-now", "replaced",     "packed",
        "moved",   "grown",      "linked",    "inserted",  "removed",   "not-linked",   "unaligned",
        "renewed", "passed",     "reordered", "widened",   "shrunk",    "other-header", "new-version",
        "stays",   "tried",      "failed",    "unchanged",
    };
    return nameAt(names, result);
}

const char* utefReasonName(const UINT8 kind)
{
    static const char* const names[] = { "build",      "not-parsed", "other-tree", "new-message",
                                         "not-linked", "container",  "pfr-capsule" };
    return nameAt(names, kind);
}

const char* utefErrorName(const UINT8 error)
{
    static const char* const names[] = {
        "no-such-item",        "other-size",        "overlapping",     "items-dont-fill",
        "not-packable",        "no-room",           "size-too-large",  "places-change",
        "not-placeable",       "has-to-stay",       "linked-two-ways", "other-boot-block",
        "other-unpacked-size", "overwrites-itself", "unusable-stream", "needs-newer-version",
    };
    return nameAt(names, error);
}

static std::vector<JsonObject> pointersTo(const TreeModel & model, const std::vector<UModelIndex> & items)
{
    std::vector<JsonObject> pointers;
    for (const UModelIndex & index : items) {
        if (index.isValid())
            pointers.push_back(utefPointer(model, index));
    }
    return utefListForLine(pointers);
}

// An item, what is said about it, or both
static JsonObject lineToObject(const TreeModel & model, const OutcomeLine & line)
{
    JsonObject object;
    if (line.index.isValid())
        object.object("item", utefPointer(model, line.index));
    return object.text("text", uToUtf8(line.text));
}

static bool isEmpty(const OutcomeLine & line)
{
    return !line.index.isValid() && line.text.isEmpty();
}

void writeUtefRemarks(UtefLines & lines, const TreeModel & model, const std::vector<ListRemark> & remarks,
                      const bool areMistakes)
{
    const char* const level = areMistakes ? "error" : "info";
    for (const ListRemark & remark : remarks) {
        JsonObject object;
        object.text("kind", "remark").text("level", level);
        if (remark.line > 0)
            object.number("line", remark.line);
        object.text("text", uToUtf8(remark.text)).list("items", pointersTo(model, remark.matches));
        lines.add(object);
    }
}

void writeUtefResolved(UtefLines & lines, const TreeModel & model, const std::vector<ResolvedLine> & resolved)
{
    for (const ResolvedLine & line : resolved) {
        JsonObject object;
        object.text("kind", "resolved").number("line", line.line).list("items", pointersTo(model, line.items));
        lines.add(object);
    }
}

static void writeRefusal(UtefLines & lines, const TreeModel & model, const BuildRefusal & refusal)
{
    JsonObject object;
    object.text("kind", "refusal").text("reason", utefReasonName(refusal.kind));
    if (refusal.error != ReplaceErrors::None)
        object.text("error", utefErrorName(refusal.error));
    // Only these two can have it in a stream. The texts of others say it
    const bool lacksRoom = refusal.error == ReplaceErrors::NoRoom || refusal.error == ReplaceErrors::SizeTooLarge;
    if (lacksRoom && refusal.missing > 0)
        object.number("missing", refusal.missing);
    if (!isEmpty(refusal.tried))
        object.object("tried", lineToObject(model, refusal.tried));
    if (!isEmpty(refusal.inTheWay))
        object.object("in_the_way", lineToObject(model, refusal.inTheWay));
    lines.add(object.text("ways_out", uToUtf8(refusal.waysOut)), true);
}

static void writeNote(UtefLines & lines, const TreeModel & model, const OutcomeLine & note,
                      const std::string & text)
{
    JsonObject object;
    object.text("kind", "note").text("text", text);
    if (note.index.isValid())
        object.object("item", utefPointer(model, note.index));
    lines.add(object);
}

void writeUtefOutcome(UtefLines & lines, const TreeModel & model, const BuildOutcome & outcome,
                      const std::vector<UINT8> & allowed)
{
    // A stream has one refusal at most, and no open question beside it. Notes say the rest
    const bool isRefused = !outcome.refusals.empty();
    if (isRefused)
        writeRefusal(lines, model, outcome.refusals[0]);
    for (size_t i = 1; i < outcome.refusals.size(); i++) {
        const OutcomeLine & tried = outcome.refusals[i].tried;
        writeNote(lines, model, tried, "Refused too: " + uToUtf8(tried.text));
    }
    for (const BuildQuestion & question : outcome.questions) {
        const std::string risk = uToUtf8(riskName(question.risk));
        const bool isAllowed = std::find(allowed.begin(), allowed.end(), question.risk) != allowed.end();
        if (isRefused && !isAllowed) {
            writeNote(lines, model, OutcomeLine(), "Open too: " + uToUtf8(question.text) + " (" + risk + ")");
            continue;
        }
        std::vector<JsonObject> items;
        for (const OutcomeLine & line : question.items) {
            if (!isEmpty(line))
                items.push_back(lineToObject(model, line));
        }
        JsonObject object;
        object.text("kind", "question").text("risk", risk).boolean("allowed", isAllowed);
        lines.add(object.text("text", uToUtf8(question.text)).list("items", utefListForLine(items)), true);
    }
    for (const OutcomeLine & note : outcome.notes)
        writeNote(lines, model, note, uToUtf8(note.text));
}

void writeUtefLog(UtefLines & lines, const TreeModel & model, const std::vector<BuildLogEntry> & log,
                  const bool isSaved)
{
    for (const BuildLogEntry & entry : log) {
        JsonObject object;
        object.text("kind", "log").text("result", utefResultName(entry.result));
        if (entry.index.isValid())
            object.object("item", utefPointer(model, entry.index));
        object.text("text", uToUtf8(entry.text)).list("causes", pointersTo(model, entry.causes));
        std::vector<JsonObject> written;
        for (const std::pair<UINT64, UINT64> & range : entry.written) // By their start and end
            written.push_back(utefRange(range.first, range.second - range.first));
        if (isSaved)
            object.list("written", utefListForLine(written));
        if (entry.packedSize > 0)
            object.number("packed_size", entry.packedSize);
        lines.add(object);
    }
}
