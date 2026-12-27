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
#include "lines.h"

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
        "other-unpacked-size", "overwrites-itself", "unusable-stream", "needs-version3",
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
    return pointers;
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

void writeUtefRemarks(std::ostream & out, const TreeModel & model, const std::vector<ListRemark> & remarks,
                      const bool areMistakes)
{
    const char* const level = areMistakes ? "error" : "info";
    for (const ListRemark & remark : remarks) {
        JsonObject object;
        object.text("kind", "remark").text("level", level);
        if (remark.line > 0)
            object.number("line", remark.line);
        object.text("text", uToUtf8(remark.text)).list("items", pointersTo(model, remark.matches));
        out << object.str() << "\n";
    }
}

void writeUtefResolved(std::ostream & out, const TreeModel & model, const std::vector<ResolvedLine> & lines)
{
    for (const ResolvedLine & line : lines) {
        JsonObject object;
        object.text("kind", "resolved").number("line", line.line).list("items", pointersTo(model, line.items));
        out << object.str() << "\n";
    }
}

static void writeRefusal(std::ostream & out, const TreeModel & model, const BuildRefusal & refusal)
{
    JsonObject object;
    object.text("kind", "refusal").text("reason", utefReasonName(refusal.kind));
    if (refusal.error != ReplaceErrors::None)
        object.text("error", utefErrorName(refusal.error));
    if (refusal.missing > 0)
        object.number("missing", refusal.missing);
    if (!isEmpty(refusal.tried))
        object.object("tried", lineToObject(model, refusal.tried));
    if (!isEmpty(refusal.inTheWay))
        object.object("in_the_way", lineToObject(model, refusal.inTheWay));
    out << object.text("ways_out", uToUtf8(refusal.waysOut)).str() << "\n";
}

void writeUtefOutcome(std::ostream & out, const TreeModel & model, const BuildOutcome & outcome,
                      const std::vector<UINT8> & allowed)
{
    for (const BuildRefusal & refusal : outcome.refusals)
        writeRefusal(out, model, refusal);
    for (const BuildQuestion & question : outcome.questions) {
        std::vector<JsonObject> items;
        for (const OutcomeLine & line : question.items) {
            if (!isEmpty(line))
                items.push_back(lineToObject(model, line));
        }
        JsonObject object;
        object.text("kind", "question").text("risk", uToUtf8(riskName(question.risk)));
        object.boolean("allowed", std::find(allowed.begin(), allowed.end(), question.risk) != allowed.end());
        out << object.text("text", uToUtf8(question.text)).list("items", items).str() << "\n";
    }
    for (const OutcomeLine & note : outcome.notes) {
        JsonObject object;
        object.text("kind", "note").text("text", uToUtf8(note.text));
        if (note.index.isValid())
            object.object("item", utefPointer(model, note.index));
        out << object.str() << "\n";
    }
}

void writeUtefLog(std::ostream & out, const TreeModel & model, const std::vector<BuildLogEntry> & log)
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
        object.list("written", written);
        if (entry.packedSize > 0)
            object.number("packed_size", entry.packedSize);
        out << object.str() << "\n";
    }
}
