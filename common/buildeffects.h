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
    BreaksHash = 1,   // A hash or signature that was right covers bytes that changed, or its stored value did
    MayBreakHash = 2, // One that can't be verified does, or it can't be told whether one does
    RecoveryPath = 3, // An item on a recovery path changed
    NewMessage = 4,   // The parser warns about something, or finds an error, that wasn't there
    OtherTree = 5     // The parser finds other items than those that were there
};
}

struct BuildEffect {
    UINT8 kind;
    UModelIndex index; // In the tree from before the change, for a new message in the one from after it
    UString text;
};

// An image with what the parser made of it
struct ParsedImage {
    const UByteArray & bytes;
    const TreeModel & model;
    const std::vector<Message> & messages;
};

// Compares an image with the one a change made of it
std::vector<BuildEffect> effectsOf(const ParsedImage & before, const ParsedImage & after);

#endif // BUILDEFFECTS_H
