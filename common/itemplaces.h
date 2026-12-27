/* itemplaces.h

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#ifndef ITEMPLACES_H
#define ITEMPLACES_H

#include <map>
#include <set>
#include <vector>

#include "basetypes.h"
#include "treemodel.h"
#include "ustring.h"

// What the addresses in a PE32 or TE image follow when items move
namespace LinkScopes {
enum : UINT8 {
    Nothing = 0, // Firmware relocates it wherever it loads it
    Volume = 1,  // Its place in its volume, which is copied or unpacked to an address the tree doesn't tell
    Image = 2    // Its place in the image
};
}

// What the images of a volume that run in place are linked for
struct VolumeLink {
    UINT8 scope;
    UINT32 distance; // From the place of an image in the tree to the address of its first byte, modulo 4 GB
    // TE images state that address as their base, not the one of the bytes taken off in front of it
    bool statesPlace;
    UModelIndex otherWay; // An image there that is linked in another way, so the link is only a guess
};

// Why an item has to stay where it is
namespace StayReasons {
enum : UINT8 {
    None = 0,
    Core = 1,           // Some firmware keeps the addresses of the SEC core and the PEI core where nobody looks
    SplitData = 2,      // Its data goes on elsewhere, and both parts are found by their places
    Pinned = 3,         // The parser says so
    NotLinkable = 4,    // Code that runs in place, with addresses in it that nothing lists
    UnknownAddress = 5, // A volume with code in it that runs in place or where it is copied to, nobody knows
    Referenced = 6,     // Something points at it
    KeptByUser = 7      // Whoever changes the image wants it so
};
}

struct StayReason {
    UINT8 reason;
    UModelIndex item;   // The one that has to stay, or one in it
    UModelIndex source; // What points at it

    StayReason() : reason(StayReasons::None) { }
};

// A place in the image that a microcode entry of a FIT leads to, but where no update begins
struct EmptyMicrocodePlace {
    UINT32 base;
    UModelIndex entry;
};

// Finds the code that is linked for where it lies, and the items that have to stay for that or another reason. The
// parser pins such code only where it knows the addresses. In all other volumes the images give it away: their
// link addresses lie as far from each other as they do
class ItemPlaces {
public:
    explicit ItemPlaces(const TreeModel* treeModel) : model(treeModel), hasReferences(false) { }

    UINT8 scopeOf(const UModelIndex & index);

    // What a new image has to be linked for in a volume: the same as the one it replaces, or as most images there.
    // The scope is Nothing where no image shows it
    VolumeLink linkIn(const UModelIndex & volume, const UModelIndex & replaced = UModelIndex());

    // Whether an item is code that runs in place, and all its addresses are known
    bool canBeLinked(const UModelIndex & index);

    // Whether the parser pinned the item itself, for another reason than code in it
    bool isPinned(const UModelIndex & index) const;

    // Why an item has to stay where it is, for itself or for one in it
    StayReason stayReason(const UModelIndex & index);

    // The same for the item alone, without those in it. What moves with it is the item given or one around it
    StayReason ownStayReason(const UModelIndex & index, const UModelIndex & moved);

    // The reason in words, for the log of a build
    UString stayReasonToUString(const StayReason & reason) const;

    // Whether the parser recorded the reason, or only the rules here found it
    bool isKnownToParser(const StayReason & reason) const;

    // Whether a microcode update can move without the item around it: entries of a FIT lead to its start, which
    // can be corrected, and nothing else counts on its place
    bool canMoveAlone(const UModelIndex & update);

    // Whether a microcode entry of a FIT leads to the start of an update, whatever else does
    bool isNamedByEntry(const UModelIndex & update);

    // The microcode entries of FITs that lead to the start of an update, whatever else does
    std::vector<UModelIndex> entriesLeadingTo(const UModelIndex & update);

    // How many bytes at the start of a padding updates can move into if they are empty: up to the first one that
    // something other than a microcode entry of a FIT leads to
    UINT32 roomForMicrocode(const UModelIndex & padding);

    // The offset of the first byte of an item that something points at, or its size if nothing does. The source is
    // what points there
    UINT32 firstReferencedByte(const UModelIndex & index, UModelIndex* source = NULL);

    // The places without an update that microcode entries of a FIT lead to, mostly room for one
    const std::vector<EmptyMicrocodePlace> & emptyMicrocodePlaces();

    // The addresses at which the two blocks begin that a top swap exchanges. The FIT pointer of the second one,
    // which the processor reads after a swap, shows their size. There are none without such a pointer
    const std::vector<UINT64> & swapBlocks();

    // Items that have to stay whatever is known of them, until everything is cleared
    void keep(const std::vector<UModelIndex> & indexes);
    bool isKept(const UModelIndex & index) const;

    void clear();

private:
    // How many images of a volume are linked at each distance from their place
    typedef std::map<UINT32, UINT32> ImageCounts;

    // The other end of a reference
    struct Relation {
        UModelIndex other;
        UINT32 offset;         // In the item
        UModelIndex origin;    // It stays right when this moves along. There is none for an address
        bool isMicrocodeEntry; // Of a FIT, and leads to the start of the item
    };

    const TreeModel* model;
    std::map<const void*, ImageCounts> volumes;
    std::map<const void*, std::vector<Relation>> relations;
    std::map<const void*, StayReason> knownReasons; // Of items that were asked for
    std::vector<EmptyMicrocodePlace> emptyPlaces;
    std::vector<UINT64> swapBlockStarts;
    bool hasReferences; // Whether they were collected
    std::set<const void*> keptItems;

    std::vector<UINT32> distancesOf(const UModelIndex & index) const;
    void countImages(const UModelIndex & index, ImageCounts & counts) const;
    const ImageCounts & countsOf(const UModelIndex & volume);
    void countStatedBases(const UModelIndex & index, const UINT32 distance, int & stated, int & adjusted) const;
    UModelIndex findLinkedImage(const UModelIndex & index);
    UModelIndex findOtherWay(const UModelIndex & index, const VolumeLink & link, const bool isAnyDistance);
    std::vector<UINT32> commonDistances(const UModelIndex & volume, const UModelIndex & replaced);
    bool isLinkedInVolume(const UModelIndex & index);
    bool holdsLinkedCode(const UModelIndex & index);
    void addSwapBlocks(const UModelIndex & index, const UINT32 field);
    void collectReferences(const UModelIndex & index);
    void collectAllReferences();
    bool isOnlyLedToByEntries(const UModelIndex & index);
    bool hasOwnReason(const UModelIndex & index, const UModelIndex & moved, StayReason & reason);
    bool hasToStay(const UModelIndex & index, const UModelIndex & moved, StayReason & reason);
    bool isReferenced(const UModelIndex & index, const UModelIndex & moved, StayReason & reason);
};

// Finds how far the address of an item is from its place in the tree, modulo 4 GB
bool findAddress(const TreeModel* model, const UModelIndex & index, UINT32 & distance);

// Whether an item is an entry of a FIT that is for a microcode update
bool isMicrocodeEntry(const TreeModel* model, const UModelIndex & index);

// The volume in whose own bytes an item lies, invalid for one in packed data of the volume
UModelIndex volumeWithBytesOf(const TreeModel* model, const UModelIndex & index);

// Whether the items in an item come out of packed data
bool isPacked(const TreeModel* model, const UModelIndex & index);

#endif // ITEMPLACES_H
