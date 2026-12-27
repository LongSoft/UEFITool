/* listresolver.h

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#ifndef LISTRESOLVER_H
#define LISTRESOLVER_H

#include <vector>

#include "buildeffects.h"
#include "buildsession.h"
#include "changelist.h"
#include "treemodel.h"
#include "ubytearray.h"

// The items that a line of a list means. A line that means none isn't there
struct ResolvedLine {
    UINT32 line;
    std::vector<UModelIndex> items;
};

// The changes a list means in an image
struct ResolvedList {
    std::vector<ImageChange> changes; // None if there is any problem
    std::vector<ListRemark> problems; // One about the list as a whole has the line 0
    std::vector<ListRemark> notes;
    std::vector<ResolvedLine> lines;
    bool changesNothing; // The only problem is that no line changes anything

    ResolvedList() : changesNothing(false) { }
};

// The items of an image that a line can mean, in the order of the tree, without those that aren't built
std::vector<UModelIndex> matchesOf(const TreeModel & model, const ItemSpec & item);

// Finds the items of all lines and applies the patches. The files are what those the lines name hold, one for each
// line and empty for a line without one
ResolvedList resolveChangeList(const ParsedImage & image, const ChangeList & list,
                               const std::vector<UByteArray> & files);

// A list that means these changes in this image. It names the image only if an item has nothing to go by but its
// place, and changes that do the same to all items of a name are one line. A change without a source gets no name
// for its file, which its line needs before it can be read again
ChangeList changeListOf(const ParsedImage & image, const std::vector<ImageChange> & changes);

#endif // LISTRESOLVER_H
