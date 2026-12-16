/* bruteforce.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The brute-force search: after the normal parse, it searches the data no parser explained for the structures the
 parsers know, and parses what it finds with them.
 */

#ifndef BRUTEFORCE_H
#define BRUTEFORCE_H

#include <set>
#include <utility>
#include <vector>

#include "basetypes.h"
#include "parsercontext.h"
#include "treemodel.h"
#include "ustring.h"

// Tells the program how many bytes of the data queued so far were searched, and returns whether to go on
typedef bool (*BruteForceProgress)(void* owner, const UINT64 done, const UINT64 total);

// The state of the search in one parse, and what it found, which the programs read afterwards
struct BruteForceState {
    BruteForceState()
        : found(0),
          searched(0),
          queued(0),
          stopped(false),
          imageBodiesTried(0),
          progress(NULL),
          progressOwner(NULL)
    { }

    // The items the finds bring, the finds and everything parsed inside them
    UINT32 found;
    // The items the search found, in the order it found them
    std::vector<UModelIndex> finds;
    // For each detector, the most work it did in one leaf, in hundredths of the leaf's size
    std::vector<UINT32> work;
    // Bytes of the leaves searched and of those queued so far, as finds add leaves while the search goes on
    UINT64 searched;
    UINT64 queued;
    bool stopped;
    // The paddings the search adds between its finds hold nothing it knows, so they aren't searched again
    std::set<const void*> gaps;
    // How many of the raw bodies the normal parse saw the search tried as images
    size_t imageBodiesTried;
    // Set only when the program asked for progress
    BruteForceProgress progress;
    void* progressOwner;
};

// Searches the leaves below the root that no parser explained, and parses what it finds there. The state and text
// of the image stay what the two passes found
USTATUS performBruteForcePass(ParserContext & context, BruteForceState & bruteForceState,
                              const UModelIndex & root);
// For each detector, its name and the most work it did in one leaf, in hundredths of the leaf's size
std::vector<std::pair<UString, UINT32>> bruteForceWorkByDetector(const BruteForceState & bruteForceState);

#endif // BRUTEFORCE_H
