/* layout.h

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#ifndef LAYOUT_H
#define LAYOUT_H

#include <cstddef>
#include <set>
#include <utility>
#include <vector>

#include "basetypes.h"

// An item that gets a place in its container. Empty pad files aren't items: they are the room between these
struct LayoutItem {
    UINT32 size;
    UINT32 alignment;     // Of the byte at alignedOffset, a power of two
    UINT32 alignedOffset; // Where the data of a file begins, which is what the alignment is about
    UINT32 offset;        // Where it was, aligned or not. A new item has UINT32_MAX
    bool isFixed;         // It has to stay where it was
    bool needsRoom;       // Room has to be in front of it, as much as a pad file takes, as for data behind the
                          // free space of a volume, where the parser has to find that free space first
};

// The container's own rules
struct LayoutRules {
    UINT32 start;
    UINT32 end;
    UINT32 granularity; // Every item begins at a multiple of it
    UINT32 smallestPad; // Room between items has to hold a pad file. 0 when nothing can fill it, as in files,
                        // so that the items follow each other
};

struct Layout {
    std::vector<UINT32> offsets; // Of the items in their order, empty when they don't fit
    UINT32 missing;              // How many bytes are too few then
    size_t blockedBy;            // The fixed item that is in the way, or the number of items for the end
    UINT32
    missingAtEnd; // When items may pass fixed ones: the same for the end, or for what no item may pass there
};

// Pairs of an item and a fixed one that it can't pass, by their numbers
typedef std::set<std::pair<size_t, size_t>> Barriers;
// The most pairs of both kinds that a search goes through
static const size_t MOST_PAIRS_TO_PASS = 0x10000;

// Gives each item a place, in the same order. As few items as possible move: those behind a larger one up to the
// next room, and if a fixed item comes first, those in front of it
Layout placeItems(const std::vector<LayoutItem> & items, const LayoutRules & rules);

// The same, but where that is impossible, items may also lie on the other side of fixed ones. They keep their
// order among themselves, and so do the fixed ones
Layout placeItemsPastFixed(const std::vector<LayoutItem> & items, const LayoutRules & rules,
                           const Barriers & barriers);

#endif // LAYOUT_H
