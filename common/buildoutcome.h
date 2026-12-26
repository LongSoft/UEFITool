/* buildoutcome.h

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#ifndef BUILDOUTCOME_H
#define BUILDOUTCOME_H

#include <vector>

#include "basetypes.h"
#include "buildeffects.h"
#include "ffsbuilder.h"
#include "treemodel.h"
#include "ubytearray.h"
#include "ustring.h"

// What only whoever changes an image can decide. Each asks one question about all it concerns
namespace RiskKinds {
enum : UINT8 {
    BrokenHash = 1,     // A hash or signature that is right breaks
    UnverifiedHash = 2, // One that can't be verified covers a change
    Recovery = 3,       // Something firmware needs to start or to recover changes
    MovedTarget = 4,    // An address leads to something else
    WrongChecksum = 5,  // A checksum that the builder doesn't correct is wrong now
    OwnFile = 6,        // The parser warns about new data
    StartOrder = 7,     // Firmware starts drivers in another order
    VolumeVersion = 8,  // A volume becomes one of version 3 of the file system
    LargerWindow = 9,   // An unpacker has to look further back in its data than before
    Last = LargerWindow
};
}

// The name of a risk that a user can allow it by
UString riskName(const UINT8 risk);

// Why a changed image can't be saved
namespace RefusalKinds {
enum : UINT8 {
    Build = 1,      // It can't be built
    NotParsed = 2,  // The parser can't read it
    OtherTree = 3,  // It has items that no change explains, or lacks some
    NewMessage = 4, // The parser warns about something that it didn't before
    NotLinked = 5,  // New code can't run at its place
    Container = 6,  // The image only holds a flash image, which has to be changed itself
    PfrCapsule = 7  // The change lies in an update capsule that is signed as a whole
};
}

// An item of the image as it was before the changes, and what is said about it
struct OutcomeLine {
    UModelIndex index;
    UString text;
};

struct BuildRefusal {
    UINT8 kind;
    UINT8 error; // One of ReplaceErrors for a build that failed
    OutcomeLine tried;
    OutcomeLine inTheWay;
    UString waysOut; // Empty if there are none
};

struct BuildQuestion {
    UINT8 risk;
    UString text;
    std::vector<OutcomeLine> items;
};

// What a list of changes leads to
struct BuildOutcome {
    UByteArray image; // Empty if it can't be built
    bool isChanged;   // Whether it is another image than before
    std::vector<BuildRefusal> refusals;
    std::vector<BuildQuestion> questions; // One for a risk at most, in their order
    std::vector<OutcomeLine> notes;
    std::vector<BuildLogEntry> log;

    BuildOutcome() : isChanged(false) { }
    bool canBeSaved() const { return refusals.empty() && isChanged; }
};

// An item in words. A file goes by the name its section gives it, and a section by its file
UString nameOf(const TreeModel & model, const UModelIndex & index);

// Where an item is: its rows in the tree, such as 0.0.1, alone and with its offset if it isn't in packed data
UString pathOf(const UModelIndex & index);
UString positionOf(const TreeModel & model, const UModelIndex & index);

// The CPU ID that the header of a microcode update names, in the short form for AMD's, as the tree shows it.
// Returns false for any other item
bool microcodeCpuIdOf(const TreeModel & model, const UModelIndex & index, UINT32 & cpuId);

// Whether a change puts something next to a microcode update of Intel, where only another one can go
bool isBesideUpdate(const TreeModel & model, const ItemInsertion & insertion);

// What is wrong with data that is to become such an update, empty if nothing is
UString faultOfUpdate(const UByteArray & bytes);

// What stands against changes before any build
std::vector<BuildRefusal> refusalsBefore(const TreeModel & model, const ItemChanges & changes);

// What stands against changes whose build failed
BuildRefusal refusalOf(const TreeModel & model, const ItemChanges & changes, const ReplaceResult & result,
                       const std::vector<BuildLogEntry> & log);

// Volumes of version 2 that got new data with a section of 16 MB or more. Its header is one of version 3, so it
// reads wrong there. The builder finds those outside of packed data itself
std::vector<UModelIndex> volumesOfLargeData(const ParsedImage & before, const ParsedImage & after,
                                            const ItemChanges & changes, const std::vector<BuildLogEntry> & log);

// Sorts all that a build did into refusals, questions and notes. Nothing in the outcome needs the new tree
BuildOutcome judgeBuild(const ParsedImage & before, const ParsedImage & after, const ItemChanges & changes,
                        const std::vector<BuildLogEntry> & log);

#endif // BUILDOUTCOME_H
