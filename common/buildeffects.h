/* buildeffects.h

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#ifndef BUILDEFFECTS_H
#define BUILDEFFECTS_H

#include <vector>

#include "basetypes.h"
#include "messages.h"
#include "treemodel.h"
#include "ubytearray.h"
#include "ustring.h"

// What a change to an image does apart from changing the bytes it was made for
namespace BuildEffectKinds {
enum : UINT8 {
    BreaksHash = 1,   // A hash or signature that was right covers a change, is wrong now or isn't found
    MayBreakHash = 2, // The same for one that couldn't be verified, or one that can't be any more
    RecoveryPath = 3, // An item on a recovery path changed
    NewMessage = 4,   // The parser warns about something, or finds an error, that wasn't there
    OtherTree = 5,    // The parser finds other items than those that were there
    OtherTarget = 6,  // An address leads to an item of another kind now, or to another place in it
    WrongChecksum = 7 // A checksum doesn't fit its data any more, which only the info of an item says
};
}

struct BuildEffect {
    UINT8 kind;
    UModelIndex index; // In the tree from before the change, for the last and a new message in the one after it
    UINT32 group;      // Of the integrity records of the hash, 0 for an effect on none
    UINT32 message;    // The number of a new message, 0 for any other effect
    UString text;
};

// An image with what the parser made of it
struct ParsedImage {
    const UByteArray & bytes;
    const TreeModel & model;
    const std::vector<Message> & messages;
};

// An item that a change put into an image, and the one it takes the place of, invalid for an inserted one
struct ItemPair {
    UModelIndex before;
    UModelIndex after; // None for a file of a CBFS that an empty one replaced
};

// Compares an image with the one a change made of it. A message about an item with new data is only an old one if
// the item it replaces had it, and the same one about any other item doesn't hide it
std::vector<BuildEffect> effectsOf(const ParsedImage & before, const ParsedImage & after,
                                   const std::vector<ItemPair> & newItems = std::vector<ItemPair>());

#endif // BUILDEFFECTS_H
