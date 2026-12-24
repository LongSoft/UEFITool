/* cheapest_way.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Finding the bytes and matches that give data with the fewest bits.
 */

#include "cheapest_way.h"

#include <algorithm>
#include <cstdlib>

#include "../third-party/LZMA/SDK/C/LzFind.h"

using namespace LzSymbols;

namespace CheapestWay {

// So much data is packed at a time, with the matches of all its bytes in memory
static const size_t SEGMENT_SIZE = 0x40000;
// Blocks are joined from pieces of so many symbols
static const size_t PIECE_SIZE = 512;
// The codes decide which matches are worth it, and the matches decide on the codes. More rounds gain next to
// nothing
static const int ROUNDS = 5;
static const UINT32 SEARCH_DEPTH = 128;
static const UINT32 MATCH_HASH_BYTES = 3;

static void* allocateForSearch(ISzAllocPtr, size_t size)
{
    return malloc(size);
}

static void freeForSearch(ISzAllocPtr, void* bytes)
{
    free(bytes);
}

static const ISzAlloc searchAllocator = { &allocateForSearch, &freeForSearch };

// Finds the matches of each byte, one after the other
class MatchSearch {
public:
    MatchSearch(const UByteArray & data, const BlockFormat & format);
    ~MatchSearch() { MatchFinder_Free(&finder, &searchAllocator); }
    bool isReady() const { return ready; }
    // Pairs of the length and the distance of those of the next byte, from the shortest one on, up to the end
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

MatchSearch::MatchSearch(const UByteArray & data, const BlockFormat & format)
    : ready(false),
      found(2 * format.longestMatch() + 2)
{
    MatchFinder_Construct(&finder);
    finder.btMode = 1;
    finder.numHashBytes = MATCH_HASH_BYTES;
    finder.cutValue = SEARCH_DEPTH;
    finder.expectedDataSize = (UINT64)data.size();
    MatchFinder_SET_DIRECT_INPUT_BUF(&finder, reinterpret_cast<const Byte*>(data.constData()),
                                     (size_t)data.size());
    if (!MatchFinder_Create(&finder, format.farthestMatch(), 0, format.longestMatch(), 0, &searchAllocator))
        return;
    MatchFinder_CreateVTable(&finder, &functions);
    functions.Init(&finder);
    ready = true;
}

Search::Search(const UByteArray & data, const BlockFormat & blockFormat)
    : format(blockFormat),
      bytes(reinterpret_cast<const UINT8*>(data.constData())),
      bytesLeft((size_t)data.size()),
      matchSearch(new MatchSearch(data, blockFormat))
{ }

Search::~Search() { }

bool Search::isReady() const
{
    return matchSearch->isReady();
}

bool Search::next(Segment & segment)
{
    const size_t size = std::min(SEGMENT_SIZE, bytesLeft);
    if (size == 0 || !isReady())
        return false;
    findMatches(size);
    segment = packSegment(size);
    bytes += size;
    bytesLeft -= size;
    return true;
}

void Search::findMatches(const size_t size)
{
    matches.clear();
    firstMatches.clear();
    for (size_t i = 0; i < size; i++) {
        firstMatches.push_back(matches.size());
        const UInt32* end = NULL;
        for (const UInt32* pair = matchSearch->next(end); pair != end; pair += 2) {
            if (pair[0] < SHORTEST_MATCH)
                continue;
            const Match match = { pair[0], pair[1], (UINT32)format.distanceClass(pair[1]) };
            matches.push_back(match);
        }
    }
    firstMatches.push_back(matches.size());
}

namespace {

// The cheapest way to each place of a segment: its bits, and the symbol that ends there
struct CheapestWays {
    std::vector<UINT32> bitsTo;
    std::vector<Symbol> lastSymbols;

    explicit CheapestWays(const size_t size) : bitsTo(size + 1, UINT32_MAX), lastSymbols(size + 1)
    {
        bitsTo[0] = 0;
    }

    void offer(const size_t end, const UINT32 bits, const Symbol & symbol)
    {
        if (bits >= bitsTo[end])
            return;
        bitsTo[end] = bits;
        lastSymbols[end] = symbol;
    }
};

} // namespace

// The symbols that give the segment with the fewest bits, if each costs what the block around its place says
std::vector<Symbol> Search::findCheapest(const size_t size, const std::vector<Costs> & costs,
                                         const std::vector<size_t> & costEnds) const
{
    CheapestWays ways(size);
    size_t block = 0;
    for (size_t i = 0; i < size; i++) {
        while (i >= costEnds[block])
            block++;
        const Costs & here = costs[block];
        const UINT32 bitsToHere = ways.bitsTo[i];
        const Symbol byte = { bytes[i], 0 };
        ways.offer(i + 1, bitsToHere + here.symbols[byte.symbol], byte);
        UINT32 length = SHORTEST_MATCH;
        for (size_t k = firstMatches[i]; k < firstMatches[i + 1]; k++) {
            const Match & match = matches[k];
            const UINT32 bits = bitsToHere + here.distances[match.distanceClass];
            const UINT32 longest = (UINT32)std::min((size_t)match.length, size - i);
            for (; length <= longest; length++) {
                const Symbol symbol = { MATCH_SYMBOLS + length - SHORTEST_MATCH, match.distance };
                ways.offer(i + length, bits + here.symbols[symbol.symbol], symbol);
            }
        }
    }
    std::vector<Symbol> symbols;
    for (size_t end = size; end > 0;) {
        const Symbol & last = ways.lastSymbols[end];
        symbols.push_back(last);
        end -= sizeOf(last);
    }
    std::reverse(symbols.begin(), symbols.end());
    return symbols;
}

Block Search::joined(const Block & left, const Block & right) const
{
    Block both = left;
    both.symbolCount += right.symbolCount;
    both.dataEnd = right.dataEnd;
    both.usage.add(right.usage);
    both.bits = format.bitsOf(both.usage, both.symbolCount, both.dataEnd - both.dataStart);
    return both;
}

// Cuts the symbols into pieces, and joins those two neighbours that save the most bits together, while any do
std::vector<Block> Search::split(const std::vector<Symbol> & symbols) const
{
    const size_t symbolCount = MATCH_SYMBOLS + format.longestMatch() - SHORTEST_MATCH + 1;
    std::vector<Block> blocks;
    size_t dataEnd = 0;
    for (size_t i = 0; i < symbols.size(); i++) {
        if (i % PIECE_SIZE == 0) {
            const Block block = { i, 0, dataEnd, dataEnd, 0, Usage(symbolCount, format.distanceClasses()) };
            blocks.push_back(block);
        }
        Block & block = blocks.back();
        dataEnd += sizeOf(symbols[i]);
        block.symbolCount++;
        block.dataEnd = dataEnd;
        block.usage.symbols[symbols[i].symbol]++;
        if (symbols[i].symbol >= MATCH_SYMBOLS) {
            const UINT32 distanceClass = format.distanceClass(symbols[i].distance);
            block.usage.distances[distanceClass]++;
        }
    }
    for (size_t i = 0; i < blocks.size(); i++) {
        Block & block = blocks[i];
        block.bits = format.bitsOf(block.usage, block.symbolCount, block.dataEnd - block.dataStart);
    }

    std::vector<Block> pairs;
    for (size_t i = 0; i + 1 < blocks.size(); i++)
        pairs.push_back(joined(blocks[i], blocks[i + 1]));
    for (;;) {
        size_t best = pairs.size();
        UINT64 mostSaved = 0;
        for (size_t i = 0; i < pairs.size(); i++) {
            const UINT64 apart = blocks[i].bits + blocks[i + 1].bits;
            if (pairs[i].symbolCount <= format.largestBlock()
                && pairs[i].bits < apart
                && apart - pairs[i].bits > mostSaved) {
                mostSaved = apart - pairs[i].bits;
                best = i;
            }
        }
        if (best == pairs.size())
            return blocks;
        blocks[best] = pairs[best];
        blocks.erase(blocks.begin() + (std::ptrdiff_t)best + 1);
        pairs.erase(pairs.begin() + (std::ptrdiff_t)best);
        if (best < pairs.size())
            pairs[best] = joined(blocks[best], blocks[best + 1]);
        if (best > 0)
            pairs[best - 1] = joined(blocks[best - 1], blocks[best]);
    }
}

Segment Search::packSegment(const size_t size) const
{
    Segment best;
    best.bits = UINT64_MAX;
    std::vector<Costs> costs(1, format.firstCosts());
    std::vector<size_t> costEnds(1, size);
    for (int round = 0; round < ROUNDS; round++) {
        Segment segment;
        segment.symbols = findCheapest(size, costs, costEnds);
        segment.blocks = split(segment.symbols);
        segment.bits = 0;
        costs.clear();
        costEnds.clear();
        for (size_t i = 0; i < segment.blocks.size(); i++) {
            segment.bits += segment.blocks[i].bits;
            costs.push_back(format.costsOf(segment.blocks[i].usage));
            costEnds.push_back(segment.blocks[i].dataEnd);
        }
        if (segment.bits < best.bits)
            best = segment;
    }
    return best;
}

} // namespace CheapestWay
