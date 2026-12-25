/* match_search.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Finding the repetitions in data, for each packer of ours.
 */

#ifndef MATCH_SEARCH_H
#define MATCH_SEARCH_H

#include <vector>

#include "../basetypes.h"
#include "../third-party/LZMA/SDK/C/LzFind.h"
#include "../ubytearray.h"

struct MatchSearchSettings {
    UINT32 longestMatch;
    UINT32 farthestMatch; // How many bytes back one can begin
    UINT32 hashBytes;     // Shorter matches are only found near by
    UINT32 depth;         // How many places are compared
};

// Finds the matches of each byte, one after the other
class MatchSearch {
public:
    // The data have to stay where they are
    MatchSearch(const UByteArray & data, const MatchSearchSettings & settings);
    ~MatchSearch();
    // Whether there was enough memory
    bool isReady() const { return ready; }
    // Pairs of the length and the distance of those of the next byte, from the shortest one on, up to the end. The
    // distance is 1 less than the number of bytes back
    const UInt32* next(const UInt32*& end)
    {
        end = functions.GetMatches(&finder, found.data());
        return found.data();
    }

private:
    CMatchFinder finder;
    IMatchFinder2 functions;
    bool ready;
    std::vector<UInt32> found;

    MatchSearch(const MatchSearch &);
    MatchSearch & operator=(const MatchSearch &);
};

#endif // MATCH_SEARCH_H
