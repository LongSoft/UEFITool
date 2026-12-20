/* tiano_blocks.cpp

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
Copyright (c) 2004 - 2018, Intel Corporation. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

The blocks of EFI 1.1 and Tiano streams, and how they are written.
*/

#include "tiano_blocks.h"

#include <algorithm>

namespace TianoBlocks {

const Format & formatOf(UINT8 algorithm)
{
    static const Format efi11 = { 4, 13, 3, 1U << 13 };
    static const Format tiano = { 5, 19, 5, 1U << 11 };
    return algorithm == COMPRESSION_ALGORITHM_EFI11 ? efi11 : tiano;
}

UINT32 bitCount(UINT32 value)
{
    UINT32 count = 0;
    for (; value != 0; value >>= 1)
        count++;
    return count;
}

HuffmanWriter::HuffmanWriter(const std::vector<UINT32> & frequencies)
    : onlySymbol(0),
      hasOnlySymbol(true),
      lengths(frequencies.size(), 0),
      codes(frequencies.size(), 0),
      weights(frequencies),
      heap(1, 0)
{
    for (size_t symbol = 0; symbol < frequencies.size(); symbol++) {
        if (frequencies[symbol] != 0)
            heap.push_back((UINT32)symbol);
    }
    if (heap.size() <= 2) {
        onlySymbol = heap.size() == 2 ? heap[1] : 0;
        return;
    }
    hasOnlySymbol = false;
    buildTree();
    setCodes();
}

UINT32 HuffmanWriter::usedLengths() const
{
    size_t used = lengths.size();
    while (used > 0 && lengths[used - 1] == 0)
        used--;
    return (UINT32)used;
}

void HuffmanWriter::siftDown(size_t index)
{
    const UINT32 node = heap[index];
    for (size_t child = 2 * index; child < heap.size(); child = 2 * index) {
        if (child + 1 < heap.size() && weights[heap[child]] > weights[heap[child + 1]])
            child++;
        if (weights[node] <= weights[heap[child]])
            break;
        heap[index] = heap[child];
        index = child;
    }
    heap[index] = node;
}

// Takes the two lightest nodes off and puts one with both of them back, until only the root is left
void HuffmanWriter::buildTree()
{
    for (size_t index = (heap.size() - 1) / 2; index >= 1; index--)
        siftDown(index);
    while (heap.size() > 2) {
        const UINT32 first = heap[1];
        heap[1] = heap.back();
        heap.pop_back();
        siftDown(1);
        const UINT32 second = heap[1];
        addLeaf(first);
        addLeaf(second);
        weights.push_back(weights[first] + weights[second]);
        children.push_back(std::make_pair(first, second));
        heap[1] = (UINT32)weights.size() - 1;
        siftDown(1);
    }
}

void HuffmanWriter::addLeaf(UINT32 node)
{
    if (node < lengths.size())
        leaves.push_back(node);
}

void HuffmanWriter::setCodes()
{
    std::vector<UINT32> counts = lengthCounts();
    size_t leaf = 0;
    for (UINT32 length = LONGEST_CODE; length > 0; length--) {
        for (UINT32 i = 0; i < counts[length]; i++) {
            lengths[leaves[leaf]] = (UINT8)length;
            leaf++;
        }
    }
    UINT32 next[LONGEST_CODE + 1] = { };
    for (UINT32 length = 1; length < LONGEST_CODE; length++)
        next[length + 1] = (next[length] + counts[length]) << 1;
    for (size_t symbol = 0; symbol < lengths.size(); symbol++) {
        if (lengths[symbol] == 0)
            continue;
        codes[symbol] = (UINT16)next[lengths[symbol]];
        next[lengths[symbol]]++;
    }
}

// How many codes of each length there are. The tree can be deeper than the longest code, so the deepest
// symbols move up and shorter codes are split until the code is complete again.
std::vector<UINT32> HuffmanWriter::lengthCounts() const
{
    std::vector<UINT32> depths(weights.size(), 0);
    std::vector<UINT32> counts(LONGEST_CODE + 1, 0);
    for (size_t node = weights.size() - 1; node >= lengths.size(); node--) {
        const std::pair<UINT32, UINT32> & both = children[node - lengths.size()];
        depths[both.first] = depths[node] + 1;
        depths[both.second] = depths[node] + 1;
    }
    UINT32 space = 0;
    for (size_t i = 0; i < leaves.size(); i++) {
        const UINT32 length = std::min(depths[leaves[i]], LONGEST_CODE);
        counts[length]++;
        space += COMPLETE_CODE >> length;
    }
    for (; space > COMPLETE_CODE; space--) {
        UINT32 length = LONGEST_CODE - 1;
        while (counts[length] == 0)
            length--;
        counts[LONGEST_CODE]--;
        counts[length]--;
        counts[length + 1] += 2;
    }
    return counts;
}

// A length value, with the bits that follow its code
struct LengthValue {
    UINT32 value;
    UINT32 extra;
    UINT32 extraBits;
};

static void addRun(std::vector<LengthValue> & values, UINT32 run)
{
    const LengthValue one = { UNUSED_ONE, 0, 0 };
    if (run >= SHORTEST_LONG_RUN) {
        const LengthValue value = { UNUSED_LONG_RUN, run - SHORTEST_LONG_RUN, SYMBOL_COUNT_BITS };
        values.push_back(value);
        return;
    }
    // A run between the short and the long ones takes one on its own in front
    if (run > LONGEST_SHORT_RUN) {
        values.push_back(one);
        run--;
    }
    if (run >= SHORTEST_SHORT_RUN) {
        const LengthValue value = { UNUSED_SHORT_RUN, run - SHORTEST_SHORT_RUN, SHORT_RUN_BITS };
        values.push_back(value);
        return;
    }
    values.insert(values.end(), run, one);
}

static std::vector<LengthValue> lengthValuesOf(const HuffmanWriter & code)
{
    std::vector<LengthValue> values;
    const UINT32 used = code.usedLengths();
    UINT32 index = 0;
    while (index < used) {
        const UINT32 length = code.length(index);
        index++;
        if (length != 0) {
            const LengthValue value = { length + LENGTH_VALUES, 0, 0 };
            values.push_back(value);
            continue;
        }
        UINT32 run = 1;
        for (; index < used && code.length(index) == 0; index++)
            run++;
        addRun(values, run);
    }
    return values;
}

static void writeOnlySymbol(BitWriter & bits, UINT32 symbol, UINT32 countBits)
{
    bits.write(0, countBits);
    bits.write(symbol, countBits);
}

static void writeLengths(BitWriter & bits, const HuffmanWriter & code, UINT32 countBits, UINT32 gapIndex)
{
    if (code.usesOneSymbol()) {
        writeOnlySymbol(bits, code.theOnlySymbol(), countBits);
        return;
    }
    const UINT32 used = code.usedLengths();
    bits.write(used, countBits);
    UINT32 index = 0;
    while (index < used) {
        const UINT32 length = code.length(index);
        if (length < LONG_CODE_LENGTH)
            bits.write(length, CODE_LENGTH_BITS);
        else // All bits set but the last one
            bits.write((1U << (length - CODE_LENGTH_BITS)) - 2, length - CODE_LENGTH_BITS);
        index++;
        if (index == gapIndex) {
            while (index < gapIndex + LONGEST_GAP && code.length(index) == 0)
                index++;
            bits.write(index - gapIndex, GAP_BITS);
        }
    }
}

static void writeSymbolLengths(BitWriter & bits, const HuffmanWriter & code)
{
    if (code.usesOneSymbol()) {
        writeOnlySymbol(bits, 0, LENGTH_VALUE_COUNT_BITS);
        writeOnlySymbol(bits, code.theOnlySymbol(), SYMBOL_COUNT_BITS);
        return;
    }
    const std::vector<LengthValue> values = lengthValuesOf(code);
    std::vector<UINT32> frequencies(LENGTH_VALUE_COUNT, 0);
    for (size_t i = 0; i < values.size(); i++)
        frequencies[values[i].value]++;
    const HuffmanWriter valueCode(frequencies);
    writeLengths(bits, valueCode, LENGTH_VALUE_COUNT_BITS, GAP_INDEX);
    bits.write(code.usedLengths(), SYMBOL_COUNT_BITS);
    for (size_t i = 0; i < values.size(); i++) {
        valueCode.write(bits, values[i].value);
        bits.write(values[i].extra, values[i].extraBits);
    }
}

Frequencies::Frequencies(const Format & format) : symbols(SYMBOL_COUNT, 0), distances(format.windowBits + 1, 0) { }

void Frequencies::add(const Symbol & added)
{
    symbols[added.symbol]++;
    if (added.symbol < MATCH_SYMBOLS)
        return;
    const UINT32 count = bitCount(added.distance);
    distances[count]++;
}

void Frequencies::add(const Frequencies & others)
{
    for (size_t i = 0; i < symbols.size(); i++)
        symbols[i] += others.symbols[i];
    for (size_t i = 0; i < distances.size(); i++)
        distances[i] += others.distances[i];
}

BlockCodes::BlockCodes(const Frequencies & frequencies)
    : symbols(frequencies.symbols),
      distances(frequencies.distances)
{ }

void writeBlockHeader(BitWriter & bits, const Format & format, const BlockCodes & codes, size_t symbolCount)
{
    bits.write((UINT32)symbolCount, BLOCK_SIZE_BITS);
    writeSymbolLengths(bits, codes.symbols);
    writeLengths(bits, codes.distances, format.distanceCountBits, NO_GAP);
}

void writeSymbols(BitWriter & bits, const BlockCodes & codes, const Symbol* symbols, size_t symbolCount)
{
    for (size_t i = 0; i < symbolCount; i++) {
        codes.symbols.write(bits, symbols[i].symbol);
        if (symbols[i].symbol < MATCH_SYMBOLS)
            continue;
        const UINT32 count = bitCount(symbols[i].distance);
        codes.distances.write(bits, count);
        if (count > 1)
            bits.write(symbols[i].distance & ((1U << (count - 1)) - 1), count - 1);
    }
}

} // namespace TianoBlocks
