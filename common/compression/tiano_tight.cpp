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
#include <vector>

#include "cheapest_way.h"
#include "tiano.h"
#include "tiano_blocks.h"

using namespace TianoBlocks;
using CheapestWay::Costs;
using LzSymbols::Usage;

static const size_t LARGEST_BLOCK = 0xFFFF;
// What a symbol costs that the last round didn't use, in bits
static const UINT32 UNUSED_SYMBOL_BITS = 13;
static const UINT32 UNUSED_DISTANCE_BITS = 8;

namespace {

// What the blocks of EFI 1.1 and Tiano cost. A distance is in the class of its number of bits
class TianoFormat : public CheapestWay::BlockFormat {
public:
    explicit TianoFormat(const Format & streamFormat) : format(streamFormat) { }
    UINT32 longestMatch() const override { return LONGEST_MATCH; }
    UINT32 farthestMatch() const override { return (1U << format.windowBits) - 1; }
    size_t largestBlock() const override { return LARGEST_BLOCK; }
    size_t distanceClasses() const override { return format.windowBits + 1; }
    size_t distanceClass(const UINT32 distance) const override { return bitCount(distance); }
    Costs firstCosts() const override;
    Costs costsOf(const Usage & usage) const override;
    UINT64 bitsOf(const Usage & usage, const size_t symbolCount, const size_t dataSize) const override;

private:
    const Format & format;
};

} // namespace

// A guess for the first round: symbols of the same length, and the bits each distance has anyway
Costs TianoFormat::firstCosts() const
{
    Costs costs;
    costs.symbols.assign(SYMBOL_COUNT, BYTE_BITS);
    costs.distances.assign(format.windowBits + 1, 0);
    for (UINT32 count = 0; count < costs.distances.size(); count++)
        costs.distances[count] = 4 + std::max(count, 1U) - 1;
    return costs;
}

Costs TianoFormat::costsOf(const Usage & usage) const
{
    const BlockCodes codes(usage);
    Costs costs;
    for (size_t symbol = 0; symbol < SYMBOL_COUNT; symbol++) {
        UINT32 bits = codes.symbols.length(symbol);
        if (usage.symbols[symbol] == 0)
            bits = UNUSED_SYMBOL_BITS;
        costs.symbols.push_back(bits);
    }
    for (UINT32 count = 0; count <= format.windowBits; count++) {
        UINT32 bits = codes.distances.length(count);
        if (usage.distances[count] == 0)
            bits = UNUSED_DISTANCE_BITS;
        costs.distances.push_back(bits + std::max(count, 1U) - 1);
    }
    return costs;
}

UINT64 TianoFormat::bitsOf(const Usage & usage, const size_t symbolCount, const size_t) const
{
    const BlockCodes codes(usage);
    BitWriter header;
    writeBlockHeader(header, format, codes, symbolCount);
    UINT64 bits = header.count();
    for (size_t i = 0; i < usage.symbols.size(); i++)
        bits += (UINT64)usage.symbols[i] * codes.symbols.length(i);
    for (size_t i = 0; i < usage.distances.size(); i++)
        bits += (UINT64)usage.distances[i] * (codes.distances.length(i) + std::max(i, (size_t)1) - 1);
    return bits;
}

UByteArray tianoCompressTight(const UByteArray & data, const UINT8 algorithm)
{
    if (data.isEmpty())
        return UByteArray();
    const Format & format = formatOf(algorithm);
    const TianoFormat blockFormat(format);
    CheapestWay::Search search(data, blockFormat);
    if (!search.isReady())
        return UByteArray();
    BitWriter bits;
    CheapestWay::Segment segment;
    while (search.next(segment)) {
        for (size_t i = 0; i < segment.blocks.size(); i++) {
            const CheapestWay::Block & block = segment.blocks[i];
            const BlockCodes codes(block.usage);
            writeBlockHeader(bits, format, codes, block.symbolCount);
            writeSymbols(bits, codes, &segment.symbols[block.firstSymbol], block.symbolCount);
        }
    }
    // As EDK2 ends a stream: the last byte is filled up, and one more follows
    bits.write(0, BYTE_BITS - 1);
    bits.write(0, BYTE_BITS);
    const UByteArray packed(bits.written().data(), (int)bits.written().size());
    const TIANO_STREAM_HEADER header = { (UINT32)packed.size(), (UINT32)data.size() };
    return UByteArray(reinterpret_cast<const char*>(&header), (int)sizeof(header)) + packed;
}
