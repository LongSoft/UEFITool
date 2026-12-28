/* places.h

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#ifndef PLACES_H
#define PLACES_H

#include <string>
#include <vector>

#include "../basetypes.h"
#include "../treemodel.h"

// Where an item lies, in a way that holds for every version of the program: the first range is in the image, and
// each further one in the data unpacked or joined from the item that the ranges before it name

struct PlaceRange {
    UINT64 at;
    UINT64 size;
    bool operator==(const PlaceRange & other) const { return at == other.at && size == other.size; }
};

typedef std::vector<PlaceRange> ItemPlace;

// Whether the data of an item goes on at another place of the image, and it has all of them joined
bool hasJoinedData(const TreeModel & model, const UModelIndex & index);

// Whether an item lies in data that another one has besides its bytes: in unpacked or in joined data
bool isInOwnData(const TreeModel & model, const UModelIndex & index);

// Whether the items below an item lie in data of their own and not in its bytes: in what it is unpacked to, or in
// all of its data if that lies at two places of the image. A place can't tell two places in unpacked data, so such
// an item has only the items there that lie in its first part
bool holdsOwnData(const TreeModel & model, const UModelIndex & index);

ItemPlace placeOf(const TreeModel & model, const UModelIndex & index);

// Whether an item is all there is in the one around it, and of the same type, such as a padding in a padding. No
// place can tell the two, so for the format they are one item, which is the outer one
bool fillsSameType(const TreeModel & model, const UModelIndex & index);

// The rows that lead to an item, without those that lead only from one of two such items to the other
std::string rowsTo(const TreeModel & model, const UModelIndex & index);

// The GUID of a file, of a volume with an extended header, of a GUID-defined section, or the subtype GUID of a
// freeform section. Returns false for every other item
bool guidOfItem(const TreeModel & model, const UModelIndex & index, EFI_GUID & guid);

// The CPU ID that the header of a microcode update names, in the short form for AMD's, as the tree shows it.
// Returns false for any other item
bool microcodeCpuIdOf(const TreeModel & model, const UModelIndex & index, UINT32 & cpuId);

// What a line that points to an item says about it
struct ItemPointer {
    ItemPlace place;
    UINT8 type;
    bool hasGuid;
    EFI_GUID guid;

    ItemPointer() : type(0), hasGuid(false), guid() { }
};

ItemPointer pointerTo(const TreeModel & model, const UModelIndex & index);

// The item with this very place, type and GUID, or an invalid index
UModelIndex itemAtPlace(const TreeModel & model, const ItemPointer & pointer);

// The smallest item around the place, which is followed as far as the tree goes. An invalid index if not even its
// first range lies in an item
UModelIndex itemAround(const TreeModel & model, const ItemPlace & place);

#endif // PLACES_H
