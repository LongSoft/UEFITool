/* buildsession.cpp

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#include "buildsession.h"

#include <cstddef>

#include "ffsparser.h"
#include "formats/uefi/uefi_file.h"
#include "utility.h"

static UINT8 placeOf(const UINT8 kind)
{
    switch (kind) {
        case ChangeKinds::InsertBefore: return InsertPlaces::Before;
        case ChangeKinds::InsertBehind: return InsertPlaces::Behind;
    }
    return InsertPlaces::Into;
}

ItemChanges itemChangesOf(const std::vector<ImageChange> & changes)
{
    ItemChanges sorted;
    for (size_t i = 0; i < changes.size(); i++) {
        const ImageChange & change = changes[i];
        switch (change.kind) {
            case ChangeKinds::Replace:
            case ChangeKinds::ReplaceBody: {
                const ItemReplacement replacement = { change.index, change.bytes,
                                                      change.kind == ChangeKinds::ReplaceBody };
                sorted.replacements.push_back(replacement);
                break;
            }
            case ChangeKinds::InsertBefore:
            case ChangeKinds::InsertBehind:
            case ChangeKinds::InsertInto:   {
                const ItemInsertion insertion = { change.index, placeOf(change.kind), change.bytes };
                sorted.insertions.push_back(insertion);
                break;
            }
            case ChangeKinds::Remove: sorted.removals.push_back(change.index); break;
            case ChangeKinds::Keep:   sorted.kept.push_back(change.index); break;
        }
    }
    return sorted;
}

BuildOutcome tryChanges(const ParsedImage & image, const std::vector<ImageChange> & changes)
{
    BuildOutcome outcome;
    const ItemChanges sorted = itemChangesOf(changes);
    outcome.refusals = refusalsBefore(image.model, sorted);
    if (!outcome.refusals.empty())
        return outcome;

    FfsBuilder builder(&image.model);
    UByteArray bytes;
    const ReplaceResult result = builder.build(image.model.index(0, 0), sorted, bytes);
    outcome.log = builder.log();
    if (result.error != ReplaceErrors::None) {
        outcome.refusals.push_back(refusalOf(image.model, sorted, result, outcome.log));
        return outcome;
    }
    outcome.image = bytes;
    if (bytes == image.bytes) // It has the tree and the messages it had
        return outcome;

    TreeModel model;
    FfsParser parser(&model);
    const USTATUS status = parser.parse(bytes);
    if (status != U_SUCCESS) {
        const UString text = UString("Reading the changed image fails with the error \"")
            + errorCodeToUString(status)
            + UString("\"");
        const OutcomeLine tried = { image.model.index(0, 0), text };
        const BuildRefusal refusal = { RefusalKinds::NotParsed, ReplaceErrors::None, tried, OutcomeLine(),
                                       UString("Take back the change that the image can't be read with") };
        outcome.isChanged = true;
        outcome.refusals.push_back(refusal);
        return outcome;
    }
    const std::vector<Message> messages = parser.getMessages();
    const ParsedImage changed = { bytes, model, messages };
    return judgeBuild(image, changed, sorted, outcome.log);
}

// What a change does to its item, to go on after its name
static UString deedOf(const UINT8 kind)
{
    switch (kind) {
        case ChangeKinds::Replace:
        case ChangeKinds::ReplaceBody: return UString("replaced");
        case ChangeKinds::Remove:      return UString("removed");
        case ChangeKinds::Keep:        return UString("kept in place");
    }
    return UString();
}

static bool isInsertion(const UINT8 kind)
{
    return deedOf(kind).isEmpty();
}

// What is wrong with a change by itself
static UString faultOf(const TreeModel & model, const ImageChange & change, const UINT8 error)
{
    if (error == ReplaceErrors::NoSuchItem)
        return nameOf(model, change.index) + UString(" isn't in the image, or not in the part that is built");
    if (!isInsertion(change.kind))
        return nameOf(model, change.index)
            + UString(" can't be ")
            + deedOf(change.kind)
            + UString(", as only files of volumes and sections can");
    ImageChange larger = change;
    larger.bytes = UByteArray((int)sizeof(EFI_FFS_FILE_HEADER), '\0');
    const ItemChanges changes = itemChangesOf(std::vector<ImageChange>(1, larger));
    if (FfsBuilder(&model).check(model.index(0, 0), changes).error == ReplaceErrors::None)
        return UString("The new data is too small for a file or section");
    return UString("Nothing can be inserted at ")
        + nameOf(model, change.index)
        + UString(", as only volumes take files, and only files and sections with sections in them take sections");
}

// Why a change can't be together with one that is in the list
static UString conflictOf(const TreeModel & model, const ImageChange & change, const ImageChange & other)
{
    UString first = nameOf(model, change.index) + UString(" can't be ") + deedOf(change.kind);
    if (isInsertion(change.kind))
        first = UString("Nothing can be inserted at ") + nameOf(model, change.index);
    UString second = nameOf(model, other.index) + UString(" is ") + deedOf(other.kind);
    if (isInsertion(other.kind))
        second = UString("something is inserted at ") + nameOf(model, other.index);
    return first + UString(", as ") + second + UString(" already");
}

UString BuildSession::problemWith(const ImageChange & change) const
{
    if (change.kind < ChangeKinds::Replace || change.kind > ChangeKinds::Keep)
        return UString("This kind of change isn't known");
    const UModelIndex root = model->index(0, 0);
    FfsBuilder builder(model);
    std::vector<ImageChange> together(1, change);
    const UINT8 fault = builder.check(root, itemChangesOf(together)).error;
    if (fault != ReplaceErrors::None)
        return faultOf(*model, change, fault);
    // All at once first, as each check goes through the whole tree
    together = changes();
    together.push_back(change);
    if (builder.check(root, itemChangesOf(together)).error == ReplaceErrors::None)
        return UString();
    for (size_t i = 0; i < entries.size(); i++) {
        together.assign(1, entries[i].change);
        together.push_back(change);
        if (builder.check(root, itemChangesOf(together)).error != ReplaceErrors::None)
            return conflictOf(*model, change, entries[i].change);
    }
    return nameOf(*model, change.index) + UString(" can't be changed together with the others in the list");
}

UINT32 BuildSession::add(const ImageChange & change, UString & problem)
{
    problem = problemWith(change);
    if (!problem.isEmpty())
        return 0;
    lastNumber++;
    const NumberedChange entry = { lastNumber, change };
    entries.push_back(entry);
    return lastNumber;
}

bool BuildSession::takeBack(const UINT32 number)
{
    for (size_t i = 0; i < entries.size(); i++) {
        if (entries[i].number != number)
            continue;
        entries.erase(entries.begin() + (std::ptrdiff_t)i);
        return true;
    }
    return false;
}

bool BuildSession::takeBackLast()
{
    if (entries.empty())
        return false;
    entries.pop_back();
    return true;
}

std::vector<ImageChange> BuildSession::changes() const
{
    std::vector<ImageChange> list;
    for (size_t i = 0; i < entries.size(); i++)
        list.push_back(entries[i].change);
    return list;
}
