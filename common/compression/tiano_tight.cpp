/* tiano_tight.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Packing EFI 1.1 and Tiano data tighter than EDK2 does.
 */

#include "tiano_tight.h"

#include <algorithm>
#include <cstdlib>
#include <vector>

#include "../third-party/LZMA/SDK/C/LzFind.h"
#include "tiano.h"
#include "tiano_blocks.h"

using namespace TianoBlocks;

// So much data is packed at a time, with the matches of all its bytes in memory
static const size_t SEGMENT_SIZE = 0x40000;
// Blocks are joined from pieces of so many symbols
static const size_t PIECE_SIZE = 512;
static const size_t LARGEST_BLOCK = 0xFFFF;
// The codes decide which matches are worth it, and the matches decide on the codes. More rounds gain next to
// nothing
static const int ROUNDS = 5;
static const UINT32 SEARCH_DEPTH = 128;
static const UINT32 MATCH_HASH_BYTES = 3;
// What a symbol costs that the last round didn't use, in bits
static const UINT32 UNUSED_SYMBOL_BITS = 13;
static const UINT32 UNUSED_DISTANCE_BITS = 8;

static void* allocateForSearch(ISzAllocPtr, size_t size)
{
    return malloc(size);
}

static void freeForSearch(ISzAllocPtr, void* bytes)
{
    free(bytes);
}

static const ISzAlloc searchAllocator = { &allocateForSearch, &freeForSearch };

namespace {

// A match of the data at some place: the nearest one of its length
struct Match {
    UINT32 length;
    UINT32 distance;
};

// Finds the matches of each byte, one after the other
class MatchSearch {
public:
    MatchSearch(const UByteArray & data, const UINT32 windowSize);
    ~MatchSearch() { MatchFinder_Free(&finder, &searchAllocator); }
    bool isReady() const { return ready; }
    // Adds those of the next byte, from the shortest one on
    void addNext(std::vector<Match> & matches);

private:
    CMatchFinder finder;
    IMatchFinder2 functions;
    bool ready;
    std::vector<UInt32> found;

    MatchSearch(const MatchSearch &);
    MatchSearch & operator=(const MatchSearch &);
};

// What each symbol and distance costs in one block, in bits
struct Costs {
    std::vector<UINT32> symbols;
    std::vector<UINT32> distances; // By the number of their bits, these included
};

// Some symbols of a segment, and where their data ends in it
struct Block {
    explicit Block(const Format & format)
        : firstSymbol(0),
          symbolCount(0),
          dataEnd(0),
          bits(0),
          frequencies(format)
    { }
    size_t firstSymbol;
    size_t symbolCount;
    size_t dataEnd;
    UINT64 bits; // It takes with these frequencies
    Frequencies frequencies;
};

// The symbols of a segment in their blocks
struct Parse {
    std::vector<Symbol> symbols;
    std::vector<Block> blocks;
    UINT64 bits;
};

// Packs one segment after the other
class TightPacker {
public:
    TightPacker(const UByteArray & data, const Format & streamFormat);
    // Empty when there is too little memory
    UByteArray packed() const { return stream; }

private:
    const Format & format;
    const UINT8* bytes;
    std::vector<Match> matches;       // Of all bytes of the segment
    std::vector<size_t> firstMatches; // Of each byte, with the end of the last one behind them
    UByteArray stream;

    Costs firstCosts() const;
    Costs costsOf(const Block & block) const;
    std::vector<Symbol> findCheapest(const size_t size, const std::vector<Costs> & costs,
                                     const std::vector<size_t> & costEnds) const;
    UINT64 bitsOf(const Block & block) const;
    Block joined(const Block & left, const Block & right) const;
    std::vector<Block> split(const std::vector<Symbol> & symbols) const;
    Parse packSegment(const size_t size) const;
};

} // namespace

MatchSearch::MatchSearch(const UByteArray & data, const UINT32 windowSize)
    : ready(false),
      found(2 * LONGEST_MATCH + 2)
{
    MatchFinder_Construct(&finder);
    finder.btMode = 1;
    finder.numHashBytes = MATCH_HASH_BYTES;
    finder.cutValue = SEARCH_DEPTH;
    finder.expectedDataSize = (UINT64)data.size();
    MatchFinder_SET_DIRECT_INPUT_BUF(&finder, reinterpret_cast<const Byte*>(data.constData()),
                                     (size_t)data.size()) if (!MatchFinder_Create(&finder, windowSize - 1, 0,
                                                                                  LONGEST_MATCH, 0,
                                                                                  &searchAllocator)) return;
    MatchFinder_CreateVTable(&finder, &functions);
    functions.Init(&finder);
    ready = true;
}

void MatchSearch::addNext(std::vector<Match> & matches)
{
    const UInt32* const end = functions.GetMatches(&finder, found.data());
    for (const UInt32* pair = found.data(); pair != end; pair += 2) {
        const Match match = { pair[0], pair[1] };
        if (match.length >= SHORTEST_MATCH)
            matches.push_back(match);
    }
}

TightPacker::TightPacker(const UByteArray & data, const Format & streamFormat)
    : format(streamFormat),
      bytes(reinterpret_cast<const UINT8*>(data.constData()))
{
    MatchSearch search(data, 1U << format.windowBits);
    if (!search.isReady())
        return;
    BitWriter bits;
    const size_t dataSize = (size_t)data.size();
    for (size_t start = 0; start < dataSize; start += SEGMENT_SIZE) {
        const size_t size = std::min(SEGMENT_SIZE, dataSize - start);
        matches.clear();
        firstMatches.clear();
        for (size_t i = 0; i < size; i++) {
            firstMatches.push_back(matches.size());
            search.addNext(matches);
        }
        firstMatches.push_back(matches.size());
        const Parse parse = packSegment(size);
        for (size_t i = 0; i < parse.blocks.size(); i++) {
            const Block & block = parse.blocks[i];
            const BlockCodes codes(block.frequencies);
            writeBlockHeader(bits, format, codes, block.symbolCount);
            writeSymbols(bits, codes, &parse.symbols[block.firstSymbol], block.symbolCount);
        }
        bytes += size;
    }
    // As EDK2 ends a stream: the last byte is filled up, and one more follows
    bits.write(0, BYTE_BITS - 1);
    bits.write(0, BYTE_BITS);
    stream = UByteArray(bits.written().data(), (int)bits.written().size());
}

// A guess for the first round: symbols of the same length, and the bits each distance has anyway
Costs TightPacker::firstCosts() const
{
    Costs costs;
    costs.symbols.assign(SYMBOL_COUNT, BYTE_BITS);
    costs.distances.assign(format.windowBits + 1, 0);
    for (UINT32 count = 0; count < costs.distances.size(); count++)
        costs.distances[count] = 4 + std::max(count, 1U) - 1;
    return costs;
}

Costs TightPacker::costsOf(const Block & block) const
{
    const BlockCodes codes(block.frequencies);
    Costs costs;
    for (size_t symbol = 0; symbol < SYMBOL_COUNT; symbol++) {
        UINT32 bits = codes.symbols.length(symbol);
        if (block.frequencies.symbols[symbol] == 0)
            bits = UNUSED_SYMBOL_BITS;
        costs.symbols.push_back(bits);
    }
    for (UINT32 count = 0; count <= format.windowBits; count++) {
        UINT32 bits = codes.distances.length(count);
        if (block.frequencies.distances[count] == 0)
            bits = UNUSED_DISTANCE_BITS;
        costs.distances.push_back(bits + std::max(count, 1U) - 1);
    }
    return costs;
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
std::vector<Symbol> TightPacker::findCheapest(const size_t size, const std::vector<Costs> & costs,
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
            const UINT32 bits = bitsToHere + here.distances[bitCount(match.distance)];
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
        end -= last.symbol < MATCH_SYMBOLS ? 1 : last.symbol - MATCH_SYMBOLS + SHORTEST_MATCH;
    }
    std::reverse(symbols.begin(), symbols.end());
    return symbols;
}

UINT64 TightPacker::bitsOf(const Block & block) const
{
    const BlockCodes codes(block.frequencies);
    BitWriter header;
    writeBlockHeader(header, format, codes, block.symbolCount);
    UINT64 bits = header.count();
    for (size_t i = 0; i < block.frequencies.symbols.size(); i++)
        bits += (UINT64)block.frequencies.symbols[i] * codes.symbols.length(i);
    for (size_t i = 0; i < block.frequencies.distances.size(); i++)
        bits += (UINT64)block.frequencies.distances[i] * (codes.distances.length(i) + std::max(i, (size_t)1) - 1);
    return bits;
}

Block TightPacker::joined(const Block & left, const Block & right) const
{
    Block both = left;
    both.symbolCount += right.symbolCount;
    both.dataEnd = right.dataEnd;
    both.frequencies.add(right.frequencies);
    both.bits = bitsOf(both);
    return both;
}

// Cuts the symbols into pieces, and joins those two neighbours that save the most bits together, while any do
std::vector<Block> TightPacker::split(const std::vector<Symbol> & symbols) const
{
    std::vector<Block> blocks;
    size_t dataEnd = 0;
    for (size_t i = 0; i < symbols.size(); i++) {
        if (i % PIECE_SIZE == 0) {
            blocks.push_back(Block(format));
            blocks.back().firstSymbol = i;
        }
        Block & block = blocks.back();
        dataEnd += symbols[i].symbol < MATCH_SYMBOLS ? 1 : symbols[i].symbol - MATCH_SYMBOLS + SHORTEST_MATCH;
        block.symbolCount++;
        block.dataEnd = dataEnd;
        block.frequencies.add(symbols[i]);
    }
    for (size_t i = 0; i < blocks.size(); i++)
        blocks[i].bits = bitsOf(blocks[i]);

    std::vector<Block> pairs;
    for (size_t i = 0; i + 1 < blocks.size(); i++)
        pairs.push_back(joined(blocks[i], blocks[i + 1]));
    for (;;) {
        size_t best = pairs.size();
        UINT64 mostSaved = 0;
        for (size_t i = 0; i < pairs.size(); i++) {
            const UINT64 apart = blocks[i].bits + blocks[i + 1].bits;
            if (pairs[i].symbolCount <= LARGEST_BLOCK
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

Parse TightPacker::packSegment(const size_t size) const
{
    Parse best;
    best.bits = UINT64_MAX;
    std::vector<Costs> costs(1, firstCosts());
    std::vector<size_t> costEnds(1, size);
    for (int round = 0; round < ROUNDS; round++) {
        Parse parse;
        parse.symbols = findCheapest(size, costs, costEnds);
        parse.blocks = split(parse.symbols);
        parse.bits = 0;
        costs.clear();
        costEnds.clear();
        for (size_t i = 0; i < parse.blocks.size(); i++) {
            parse.bits += parse.blocks[i].bits;
            costs.push_back(costsOf(parse.blocks[i]));
            costEnds.push_back(parse.blocks[i].dataEnd);
        }
        if (parse.bits < best.bits)
            best = parse;
    }
    return best;
}

UByteArray tianoCompressTight(const UByteArray & data, const UINT8 algorithm)
{
    if (data.isEmpty())
        return UByteArray();
    const UByteArray packed = TightPacker(data, formatOf(algorithm)).packed();
    if (packed.isEmpty())
        return UByteArray();
    const TIANO_STREAM_HEADER header = { (UINT32)packed.size(), (UINT32)data.size() };
    return UByteArray(reinterpret_cast<const char*>(&header), (int)sizeof(header)) + packed;
}
