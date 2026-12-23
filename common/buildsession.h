/* buildsession.h

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#ifndef BUILDSESSION_H
#define BUILDSESSION_H

#include <vector>

#include "basetypes.h"
#include "buildeffects.h"
#include "buildoutcome.h"
#include "ffsbuilder.h"
#include "treemodel.h"
#include "ubytearray.h"
#include "ustring.h"

// What a user can do with an item of an opened image
namespace ChangeKinds {
enum : UINT8 {
    Replace = 1,
    ReplaceBody = 2,
    InsertBefore = 3,
    InsertBehind = 4,
    InsertInto = 5,
    Remove = 6,
    Keep = 7 // In its place, whatever moves around it
};
}

struct ImageChange {
    UINT8 kind;
    UModelIndex index;
    UByteArray bytes; // Empty for an item that is removed or kept
    UString source;   // The name of the file they came from, for a list of changes
};

struct NumberedChange {
    UINT32 number;
    ImageChange change;
};

// The changes in the order the builder takes them
ItemChanges itemChangesOf(const std::vector<ImageChange> & changes);

// Builds the image with all changes, parses it, and says what they lead to. Nothing it is given is changed, so it
// can run in a thread of its own as long as nobody changes the tree
BuildOutcome tryChanges(const ParsedImage & image, const std::vector<ImageChange> & changes);

// The list of changes to an opened image. The tree stays as it is
class BuildSession {
public:
    explicit BuildSession(const TreeModel* treeModel) : model(treeModel), lastNumber(0) { }

    // Whether an item takes a kind of change at all, whatever else is in the list. Looks only at the item and at
    // those around it, as a window asks for each item that is selected
    bool allows(const UModelIndex & index, const UINT8 kind) const;
    // Returns the number of the change, which stays its own, or 0 and why it can't be one
    UINT32 add(const ImageChange & change, UString & problem);
    // Adds changes in their order, up to the first one that can't be one. Returns how many it added, why the next
    // one can't be, and the number of the change in the list that it can't be together with, or 0
    size_t addFitting(const std::vector<ImageChange> & changes, UString & problem, UINT32 & other);
    // Adds changes that belong together, all or none. Returns the number of the first one, or 0 and why not
    UINT32 addAll(const std::vector<ImageChange> & changes, UString & problem);
    bool takeBack(const UINT32 number);
    // Takes back the last change, with those that were added together with it
    bool takeBackLast();
    std::vector<NumberedChange> list() const;
    std::vector<ImageChange> changes() const;

private:
    struct Entry {
        NumberedChange numbered;
        UINT32 step; // The number of the first change that was added together with it
    };
    const TreeModel* model;
    std::vector<Entry> entries;
    UINT32 lastNumber;

    UString problemWith(const ImageChange & change, UINT32 & other) const;
};

#endif // BUILDSESSION_H
