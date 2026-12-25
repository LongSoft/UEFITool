/* volumelayout.h

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#ifndef VOLUMELAYOUT_H
#define VOLUMELAYOUT_H

#include <vector>

#include "basetypes.h"
#include "fileorder.h"
#include "itemplaces.h"
#include "treemodel.h"
#include "ubytearray.h"

// An item of a volume with the bytes it was built with. A new one has no item in the tree
struct VolumePart {
    UModelIndex index;
    UByteArray bytes;
    size_t newItem;        // The number of a new one
    UModelIndex neighbour; // The item that a new one goes next to, invalid for one that goes into the volume
};

// An item that isn't where it was
struct MovedPart {
    size_t part;
    UINT32 from;
    UINT32 to;
};

// An item that is on the other side of one that has to stay than before, or of several, and the last it passed
struct PassedPart {
    size_t part;
    size_t stayingPart;
    bool isBehind;
};

// What the items of a volume may do beyond moving up and down, when it lacks room
struct LayoutFreedom {
    bool canPass;     // Those that have to stay
    UINT8 order;      // Of its drivers, one of FileOrders
    UINT8 ffsVersion; // That the volume gets, 0 for the one it has
    LayoutFreedom() : canPass(false), order(FileOrders::Old), ffsVersion(0) { }
};

// An item that has to stay, and why
struct StayingPart {
    size_t part;
    StayReason reason;
};

// Why an item that ends with its volume can't have its new size, as its start moves with it
namespace EndProblems {
enum : UINT8 {
    None = 0,
    BetweenPlaces = 1, // Its start would lie between two places of files
    Unaligned = 2,     // Its data would lose the alignment it asks for
    Pinned = 3         // Its start would move, and the parser pinned it
};
}

struct VolumeLayout {
    UByteArray body;              // Empty when the items don't fit
    UINT32 usedSpace;             // Where the free space begins, counted from the start of the volume
    std::vector<MovedPart> moved; // From the first to the last
    std::vector<PassedPart> passed;
    size_t reordered;    // How many files changed places at least, when the drivers may get another order
    UINT32 missing;      // How many bytes are too few
    UINT32 missingAtEnd; // The same at the end of a volume whose items may pass others, 0 if they can't get there
    UModelIndex blockedBy; // The item that stays and is in the way, invalid for the end of the volume
    UModelIndex keepsSize; // One that has to end with the volume, and can't with its new size
    UINT8 endProblem;      // Why not
    std::vector<StayingPart> staying;
    std::vector<MovedPart> shortened; // Empty pad files that begin further up now, as something points into them
    UINT32 oldRoom;                   // What the empty pad files of the volume took, and what the new ones do
    UINT32 newRoom;
};

// Puts the items of a volume into a body of a size. Empty pad files give room and fill what is left of it, and
// free space ends the volume. The items that have to stay do so, and what stands at the end. What a freedom allows
// is only done where the items fit in no other way
VolumeLayout layOutVolume(const TreeModel* model, ItemPlaces & places, const UModelIndex & volume,
                          const std::vector<VolumePart> & parts, const UINT32 bodySize,
                          const LayoutFreedom & freedom = LayoutFreedom());

#endif // VOLUMELAYOUT_H
