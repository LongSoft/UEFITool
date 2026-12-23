/* itemcopies.h

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#ifndef ITEMCOPIES_H
#define ITEMCOPIES_H

#include <vector>

#include "treemodel.h"

// The GUID of a file as the parser found it, as older Phoenix firmware has it at another place of the header.
// Returns false for any other item
bool fileGuidOf(const TreeModel & model, const UModelIndex & file, EFI_GUID & guid);

// The other places of an image that hold the same as an item. A change to one of them mostly has to be made to all
struct ItemCopies {
    std::vector<UModelIndex> same;   // With the same bytes, or with the same code linked for another address
    std::vector<UModelIndex> others; // Files with the same GUID that hold something else
};

// The copies of a file, a section or a volume, in the order of the tree and without the item itself. Those in
// packed data are found too. Pad files, and items of all other types, have no copies
ItemCopies copiesOf(const TreeModel & model, const UModelIndex & index);

// Whether two items hold the same, as copiesOf tells it, without a search of the whole tree. Neither of them may
// be one that isn't built
bool areCopies(const TreeModel & model, const UModelIndex & first, const UModelIndex & second);

#endif // ITEMCOPIES_H
