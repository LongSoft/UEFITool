/* cheapest_way.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Finding the bytes and matches that give data with the fewest bits, for each format whose blocks have codes of
 their own.
 */

#ifndef CHEAPEST_WAY_H
#define CHEAPEST_WAY_H

#include <memory>
#include <vector>

#include "../basetypes.h"
#include "../ubytearray.h"
#include "lzsymbols.h"

namespace CheapestWay {

// What each symbol and each class of distances costs in one block, in bits. Those that say more than the class
// are included
struct Costs {
    std::vector<UINT32> symbols;
    std::vector<UINT32> distances;
};

// What the search has to know of a format
class BlockFormat {
public:
    virtual ~BlockFormat() { }
    virtual UINT32 longestMatch() const = 0;
    virtual UINT32 farthestMatch() const = 0; // How many bytes back one can begin
    virtual size_t largestBlock() const = 0;  // In symbols
    virtual size_t distanceClasses() const = 0;
    virtual size_t distanceClass(const UINT32 distance) const = 0;
    // A guess for the first round, which knows nothing about the data yet
    virtual Costs firstCosts() const = 0;
    virtual Costs costsOf(const LzSymbols::Usage & usage) const = 0;
    // How many bits a block takes, with all that stands in front of its symbols
    virtual UINT64 bitsOf(const LzSymbols::Usage & usage, const size_t symbolCount,
                          const size_t dataSize) const = 0;
};

// Some symbols of a segment, and the bytes of it they stand for
struct Block {
    size_t firstSymbol;
    size_t symbolCount;
    size_t dataStart;
    size_t dataEnd;
    UINT64 bits;
    LzSymbols::Usage usage;
};

// A part of the data. The matches of all its bytes are in memory at a time
struct Segment {
    std::vector<LzSymbols::Symbol> symbols;
    std::vector<Block> blocks;
    UINT64 bits;
};

class MatchSearch;

// Goes over the data from segment to segment. Its matches can begin in the ones before
class Search {
public:
    Search(const UByteArray & data, const BlockFormat & blockFormat);
    ~Search();
    // Whether there was enough memory
    bool isReady() const;
    // The next segment, or false behind the last one
    bool next(Segment & segment);

private:
    // A match of the data at some place: the nearest one of its length
    struct Match {
        UINT32 length;
        UINT32 distance;
        UINT32 distanceClass;
    };

    const BlockFormat & format;
    const UINT8* bytes;
    size_t bytesLeft;
    std::unique_ptr<MatchSearch> matchSearch;
    std::vector<Match> matches;       // Of all bytes of the segment
    std::vector<size_t> firstMatches; // Of each byte, with the end of the last one behind them

    void findMatches(const size_t size);
    std::vector<LzSymbols::Symbol> findCheapest(const size_t size, const std::vector<Costs> & costs,
                                                const std::vector<size_t> & costEnds) const;
    Block joined(const Block & left, const Block & right) const;
    std::vector<Block> split(const std::vector<LzSymbols::Symbol> & symbols) const;
    Segment packSegment(const size_t size) const;

    Search(const Search &);
    Search & operator=(const Search &);
};

} // namespace CheapestWay

#endif // CHEAPEST_WAY_H
