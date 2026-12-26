/* microcodelayout.h

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#ifndef MICROCODELAYOUT_H
#define MICROCODELAYOUT_H

#include <vector>

#include "basetypes.h"
#include "itemplaces.h"
#include "treemodel.h"
#include "ubytearray.h"
#include "volumelayout.h"

// Whether microcode updates have places of their own in an item, so that some can move in it. Formats that number
// their items or list their sizes need more than that
bool holdsMovableMicrocode(const TreeModel* model, const UModelIndex & holder);

// Unknown data with empty bytes in front of it, some of which updates take now
struct TakenRoom {
    size_t part;
    UINT32 room; // How many of them it had
    UINT32 taken;
};

// A new update, by its offset in the item
struct AddedPart {
    size_t part;
    UINT32 place;
    UModelIndex entry; // Of a FIT that leads there already, if any
};

struct MicrocodeLayout {
    UByteArray body;              // Empty when the updates don't fit
    std::vector<MovedPart> moved; // From the first to the last, by their offsets in the item
    std::vector<AddedPart> added; // In the same order
    std::vector<TakenRoom> taken;
    UINT32 missing;               // How many bytes are too few
    UModelIndex blockedBy;        // An item that stays and is in the way, or the entry of a FIT that leads to the
                                  // empty place there. Invalid for the end of the item
    bool isUpdateInTheWay;        // That item is an update which can't move
    bool isAtSwapBlock;           // An update would get into another one of the blocks that a top swap exchanges
};

// Puts microcode updates of other sizes into the body of the item around them, which can be larger than it was.
// Those behind a larger one move up to the next room, and all keep the alignment they have. Everything else stays.
// A part without an item is a new update, and an update without bytes goes. Those that follow it move into its
// place. A new one goes to an empty place that an entry of a FIT leads to, or else next to its neighbour
MicrocodeLayout layOutMicrocode(const TreeModel* model, ItemPlaces & places, const UModelIndex & holder,
                                const std::vector<VolumePart> & parts, const UINT32 bodySize);

// The largest size that fits for the one update which gets larger, by the steps in which sizes go. 0 if there are
// several, or if not even one of the old size fits
UINT32 largestMicrocodeThatFits(const TreeModel* model, ItemPlaces & places, const UModelIndex & holder,
                                const std::vector<VolumePart> & parts, const UINT32 bodySize);

#endif // MICROCODELAYOUT_H
