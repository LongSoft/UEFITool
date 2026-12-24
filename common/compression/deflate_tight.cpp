/* deflate_tight.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Packing data as Deflate codes tighter than zlib does.
 */

#include "deflate_tight.h"

#include <algorithm>

using namespace LzSymbols;
using CheapestWay::Costs;

static const int SMALLEST_WINDOW_BITS = 9;
static const int LARGEST_WINDOW_BITS = 15;
// zlib's matches keep this distance from the end of the window
static const UINT32 WINDOW_RESERVE = 262;
static const UINT32 LONGEST_MATCH = 258;

// Behind the codes of the 256 bytes comes the one that ends a block, and then those for the lengths of matches
static const UINT32 END_OF_BLOCK = 256;
static const UINT32 FIRST_LENGTH_CODE = 257;
static const UINT32 SYMBOL_CODE_COUNT = 286;
static const UINT32 DISTANCE_CODE_COUNT = 30;
static const UINT32 LONGEST_CODE = 15;

// The code lengths are packed with a code of their own, whose last three values are runs
static const UINT32 LENGTH_VALUE_COUNT = 19;
static const UINT32 LONGEST_LENGTH_CODE = 7;
static const UINT32 REPEAT_LENGTH = 16; // The one in front of it, 3 to 6 times
static const UINT32 SHORT_UNUSED_RUN = 17;
static const UINT32 LONG_UNUSED_RUN = 18;
static const UINT32 SHORTEST_RUN = 3;
static const UINT32 LONGEST_REPEAT = 6;
static const UINT32 SHORTEST_LONG_RUN = 11;
static const UINT32 LONGEST_LONG_RUN = 138;

// The fields in front of a block
static const UINT32 BLOCK_KIND_BITS = 3; // With the bit for the last block
static const UINT32 LAST_BLOCK = 1;
static const UINT32 STORED_BLOCK = 0 << 1;
static const UINT32 STANDARD_CODES_BLOCK = 1 << 1;
static const UINT32 OWN_CODES_BLOCK = 2 << 1;
static const UINT32 COUNT_BITS = 5; // How many codes there are for symbols, and how many for distances
static const UINT32 LENGTH_COUNT_BITS = 4;
static const UINT32 FEWEST_LENGTH_VALUES = 4;
static const UINT32 LENGTH_CODE_BITS = 3;
static const UINT32 STORED_SIZE_BITS = 16;
static const UINT32 LARGEST_STORED = 0xFFFF;
static const UINT32 STANDARD_END_BITS = 7; // Of the code that ends a block with standard codes, all of them 0

static const UINT32 BYTE_BITS = 8;
// What a symbol costs that the last round didn't use, in bits
static const UINT32 UNUSED_SYMBOL_BITS = 13;
static const UINT32 UNUSED_DISTANCE_BITS = 8;
static const UINT32 FIRST_SYMBOL_BITS = 8;
static const UINT32 FIRST_DISTANCE_BITS = 4;

namespace {

// Writes bits from the least significant one on
class BitWriter {
public:
    BitWriter() : pending(0), pendingBits(0) { }
    void write(const UINT32 value, const UINT32 count)
    {
        pending |= (UINT64)value << pendingBits;
        pendingBits += count;
        while (pendingBits >= BYTE_BITS) {
            bytes.push_back((char)(UINT8)pending);
            pending >>= BYTE_BITS;
            pendingBits -= BYTE_BITS;
        }
    }
    // Fills the last byte up
    void finishByte()
    {
        if (pendingBits > 0)
            write(0, BYTE_BITS - pendingBits);
    }
    // Only at the start of a byte
    void append(const char* const data, const size_t size) { bytes.insert(bytes.end(), data, data + size); }
    const std::vector<char> & written() const { return bytes; }

private:
    UINT64 pending;
    UINT32 pendingBits;
    std::vector<char> bytes;
};

// A code, and the bits behind it that say more
struct CodedValue {
    UINT32 code;
    UINT32 extraBits;
    UINT32 extra;
};

// Values that share a code are 2^n in a row, and with each n there are as many codes as the steps between two
// powers of two
CodedValue codedValue(const UINT32 value, const UINT32 stepBits)
{
    UINT32 top = 0;
    while (value >> top > 1)
        top++;
    CodedValue coded = { value, 0, 0 };
    if (top <= stepBits)
        return coded;
    coded.extraBits = top - stepBits;
    coded.code = (coded.extraBits << stepBits) + (value >> coded.extraBits);
    coded.extra = value & ((1U << coded.extraBits) - 1);
    return coded;
}

// The longest match has a code of its own
CodedValue codedLength(const UINT32 length)
{
    static const UINT32 STEP_BITS = 2;
    if (length == LONGEST_MATCH) {
        const CodedValue longest = { SYMBOL_CODE_COUNT - 1, 0, 0 };
        return longest;
    }
    CodedValue coded = codedValue(length - SHORTEST_MATCH, STEP_BITS);
    coded.code += FIRST_LENGTH_CODE;
    return coded;
}

CodedValue codedDistance(const UINT32 distance)
{
    static const UINT32 STEP_BITS = 1;
    return codedValue(distance, STEP_BITS);
}

// A set of codes for symbols with these counts
struct CodeSet {
    CodeSet(const std::vector<UINT32> & counts, const UINT32 longest);
    void write(BitWriter & bits, const UINT32 symbol) const { bits.write(codes[symbol], lengths[symbol]); }
    // How many lengths there are up to the last symbol with a code
    UINT32 usedLengths() const;
    UINT64 bitsFor(const std::vector<UINT32> & counts) const;

    std::vector<UINT8> lengths;
    std::vector<UINT32> codes; // With the first bit as the lowest one
};

// A code length, or a run of them
struct LengthValue {
    UINT32 value;
    UINT32 extraBits;
    UINT32 extra;
};

// The codes of a block with this usage
struct BlockCodes {
    explicit BlockCodes(const Usage & usage);
    // With everything in front of the symbols and the end of the block
    UINT64 bits() const;
    // With one length more than needed if it is asked for and there can be one. Returns whether there is
    bool writeHeader(BitWriter & bits, const bool hasSpareLength) const;

    std::vector<UINT32> symbolCounts;
    std::vector<UINT32> distanceCounts;
    CodeSet symbols;
    CodeSet distances;
    std::vector<LengthValue> lengthValues;
    UINT64 extraBits; // Of all lengths and distances
};

// What the blocks of Deflate cost. A distance is in the class of its code
class DeflateFormat : public CheapestWay::BlockFormat {
public:
    explicit DeflateFormat(const int windowBits) : farthest((1U << windowBits) - WINDOW_RESERVE) { }
    UINT32 longestMatch() const override { return LONGEST_MATCH; }
    UINT32 farthestMatch() const override { return farthest; }
    size_t largestBlock() const override { return SIZE_MAX; }
    size_t distanceClasses() const override { return DISTANCE_CODE_COUNT; }
    size_t distanceClass(const UINT32 distance) const override { return codedDistance(distance).code; }
    Costs firstCosts() const override;
    Costs costsOf(const Usage & usage) const override;
    UINT64 bitsOf(const Usage & usage, const size_t symbolCount, const size_t dataSize) const override;

private:
    UINT32 farthest;
};

// A symbol or a package of two, and what it adds up to
struct Package {
    UINT64 weight;
    bool isSymbol;
};

} // namespace

// Each symbol is as many coins as its code has bits, one of each value from 1/2 on, and the cheapest coins worth
// one less than there are symbols give the best code. Two coins of a value make a package worth one of the next
std::vector<UINT8> limitedCodeLengths(const std::vector<UINT32> & counts, const UINT32 longest)
{
    std::vector<UINT8> lengths(counts.size(), 0);
    std::vector<size_t> used;
    for (size_t i = 0; i < counts.size(); i++) {
        if (counts[i] != 0)
            used.push_back(i);
    }
    for (size_t i = 0; used.size() < 2; i++) {
        if (used.empty() || used[0] != i)
            used.push_back(i);
    }
    std::stable_sort(used.begin(), used.end(),
                     [&counts](const size_t left, const size_t right) { return counts[left] < counts[right]; });

    const size_t mostTaken = 2 * used.size() - 2;
    std::vector<std::vector<Package>> levels(longest);
    for (size_t level = 0; level < longest; level++) {
        std::vector<Package> & packages = levels[level];
        size_t symbol = 0;
        size_t pair = 0;
        const std::vector<Package> none;
        const std::vector<Package> & below = level > 0 ? levels[level - 1] : none;
        while (packages.size() < mostTaken && (symbol < used.size() || pair + 1 < below.size())) {
            UINT64 weight = UINT64_MAX;
            if (pair + 1 < below.size())
                weight = below[pair].weight + below[pair + 1].weight;
            const bool isSymbol = symbol < used.size() && counts[used[symbol]] <= weight;
            if (isSymbol)
                weight = counts[used[symbol]];
            const Package package = { weight, isSymbol };
            packages.push_back(package);
            if (isSymbol)
                symbol++;
            else
                pair += 2;
        }
    }
    size_t taken = mostTaken;
    for (size_t level = longest; level > 0 && taken > 0; level--) {
        size_t symbols = 0;
        for (size_t i = 0; i < taken; i++)
            symbols += levels[level - 1][i].isSymbol ? 1 : 0;
        for (size_t i = 0; i < symbols; i++)
            lengths[used[i]]++;
        taken = (taken - symbols) * 2;
    }
    return lengths;
}

CodeSet::CodeSet(const std::vector<UINT32> & counts, const UINT32 longest)
    : lengths(limitedCodeLengths(counts, longest)),
      codes(counts.size(), 0)
{
    UINT32 next = 0;
    for (UINT32 length = 1; length <= longest; length++) {
        next <<= 1;
        for (size_t symbol = 0; symbol < lengths.size(); symbol++) {
            if (lengths[symbol] != length)
                continue;
            for (UINT32 bit = 0; bit < length; bit++)
                codes[symbol] |= (next >> bit & 1) << (length - 1 - bit);
            next++;
        }
    }
}

UINT32 CodeSet::usedLengths() const
{
    size_t used = lengths.size();
    while (lengths[used - 1] == 0)
        used--;
    return (UINT32)used;
}

UINT64 CodeSet::bitsFor(const std::vector<UINT32> & counts) const
{
    UINT64 bits = 0;
    for (size_t i = 0; i < counts.size(); i++)
        bits += (UINT64)counts[i] * lengths[i];
    return bits;
}

static void addRun(std::vector<LengthValue> & values, const UINT32 length, UINT32 count)
{
    static const UINT32 LONG_RUN_BITS = 7;
    static const UINT32 SHORT_RUN_BITS = 3;
    static const UINT32 REPEAT_BITS = 2;
    const LengthValue single = { length, 0, 0 };
    if (length != 0) {
        values.push_back(single);
        count--;
    }
    while (count >= SHORTEST_RUN) {
        LengthValue run = { REPEAT_LENGTH, REPEAT_BITS, 0 };
        UINT32 size = std::min(count, LONGEST_REPEAT);
        UINT32 shortest = SHORTEST_RUN;
        if (length == 0) {
            size = std::min(count, LONGEST_LONG_RUN);
            const bool isLong = size >= SHORTEST_LONG_RUN;
            shortest = isLong ? SHORTEST_LONG_RUN : SHORTEST_RUN;
            run.value = isLong ? LONG_UNUSED_RUN : SHORT_UNUSED_RUN;
            run.extraBits = isLong ? LONG_RUN_BITS : SHORT_RUN_BITS;
        }
        run.extra = size - shortest;
        values.push_back(run);
        count -= size;
    }
    values.insert(values.end(), count, single);
}

// The lengths of one set. A run never goes on in the next set, as it could but never does in zlib's streams
static void addLengths(std::vector<LengthValue> & values, const CodeSet & codes)
{
    const UINT32 used = codes.usedLengths();
    for (UINT32 i = 0; i < used;) {
        const UINT32 start = i;
        while (i < used && codes.lengths[i] == codes.lengths[start])
            i++;
        addRun(values, codes.lengths[start], i - start);
    }
}

// The order in which the lengths of the codes for code lengths stand, as the last ones can be left out
static const UINT8 lengthOrder[LENGTH_VALUE_COUNT] = { 16, 17, 18, 0, 8,  7, 9,  6, 10, 5,
                                                       11, 4,  12, 3, 13, 2, 14, 1, 15 };

static std::vector<UINT32> countsOf(const std::vector<LengthValue> & values)
{
    std::vector<UINT32> counts(LENGTH_VALUE_COUNT, 0);
    for (size_t i = 0; i < values.size(); i++)
        counts[values[i].value]++;
    return counts;
}

static UINT32 usedLengthValues(const CodeSet & codes)
{
    UINT32 used = LENGTH_VALUE_COUNT;
    while (used > FEWEST_LENGTH_VALUES && codes.lengths[lengthOrder[used - 1]] == 0)
        used--;
    return used;
}

// Matches of some lengths share a code
static std::vector<UINT32> symbolCountsOf(const Usage & usage)
{
    std::vector<UINT32> counts(SYMBOL_CODE_COUNT, 0);
    std::copy(usage.symbols.begin(), usage.symbols.begin() + MATCH_SYMBOLS, counts.begin());
    counts[END_OF_BLOCK] = 1;
    for (size_t i = MATCH_SYMBOLS; i < usage.symbols.size(); i++)
        counts[codedLength((UINT32)i - MATCH_SYMBOLS + SHORTEST_MATCH).code] += usage.symbols[i];
    return counts;
}

static UINT32 extraBitsOfDistance(const UINT32 code)
{
    return code < 4 ? 0 : code / 2 - 1;
}

BlockCodes::BlockCodes(const Usage & usage)
    : symbolCounts(symbolCountsOf(usage)),
      distanceCounts(usage.distances),
      symbols(symbolCounts, LONGEST_CODE),
      distances(distanceCounts, LONGEST_CODE),
      extraBits(0)
{
    addLengths(lengthValues, symbols);
    addLengths(lengthValues, distances);
    for (size_t i = MATCH_SYMBOLS; i < usage.symbols.size(); i++)
        extraBits += (UINT64)usage.symbols[i] * codedLength((UINT32)i - MATCH_SYMBOLS + SHORTEST_MATCH).extraBits;
    for (UINT32 code = 0; code < DISTANCE_CODE_COUNT; code++)
        extraBits += (UINT64)usage.distances[code] * extraBitsOfDistance(code);
}

UINT64 BlockCodes::bits() const
{
    const std::vector<UINT32> valueCounts = countsOf(lengthValues);
    const CodeSet valueCodes(valueCounts, LONGEST_LENGTH_CODE);
    UINT64 bits = BLOCK_KIND_BITS + 2 * COUNT_BITS + LENGTH_COUNT_BITS;
    bits += (UINT64)usedLengthValues(valueCodes) * LENGTH_CODE_BITS + valueCodes.bitsFor(valueCounts);
    for (size_t i = 0; i < lengthValues.size(); i++)
        bits += lengthValues[i].extraBits;
    return bits + symbols.bitsFor(symbolCounts) + distances.bitsFor(distanceCounts) + extraBits;
}

bool BlockCodes::writeHeader(BitWriter & bits, const bool hasSpareLength) const
{
    const CodeSet valueCodes(countsOf(lengthValues), LONGEST_LENGTH_CODE);
    UINT32 used = usedLengthValues(valueCodes);
    const bool addsLength = hasSpareLength && used < LENGTH_VALUE_COUNT;
    if (addsLength)
        used++;
    bits.write(symbols.usedLengths() - FIRST_LENGTH_CODE, COUNT_BITS);
    bits.write(distances.usedLengths() - 1, COUNT_BITS);
    bits.write(used - FEWEST_LENGTH_VALUES, LENGTH_COUNT_BITS);
    for (UINT32 i = 0; i < used; i++)
        bits.write(valueCodes.lengths[lengthOrder[i]], LENGTH_CODE_BITS);
    for (size_t i = 0; i < lengthValues.size(); i++) {
        valueCodes.write(bits, lengthValues[i].value);
        bits.write(lengthValues[i].extra, lengthValues[i].extraBits);
    }
    return addsLength;
}

// As many as the bytes need, each up to the next whole byte. Only the first one doesn't begin at one
static UINT64 storedBits(const size_t dataSize)
{
    const UINT64 blocks = ((UINT64)dataSize + LARGEST_STORED - 1) / LARGEST_STORED;
    const UINT64 header = BYTE_BITS + 2 * STORED_SIZE_BITS;
    return blocks * header + BLOCK_KIND_BITS - 1 + (UINT64)dataSize * BYTE_BITS;
}

// A guess for the first round, with the bits that each length and distance has anyway
Costs DeflateFormat::firstCosts() const
{
    Costs costs;
    costs.symbols.assign(MATCH_SYMBOLS, FIRST_SYMBOL_BITS);
    for (UINT32 length = SHORTEST_MATCH; length <= LONGEST_MATCH; length++)
        costs.symbols.push_back(FIRST_SYMBOL_BITS + codedLength(length).extraBits);
    for (UINT32 code = 0; code < DISTANCE_CODE_COUNT; code++)
        costs.distances.push_back(FIRST_DISTANCE_BITS + extraBitsOfDistance(code));
    return costs;
}

Costs DeflateFormat::costsOf(const Usage & usage) const
{
    const BlockCodes codes(usage);
    Costs costs;
    for (UINT32 symbol = 0; symbol < usage.symbols.size(); symbol++) {
        CodedValue coded = { symbol, 0, 0 };
        if (symbol >= MATCH_SYMBOLS)
            coded = codedLength(symbol - MATCH_SYMBOLS + SHORTEST_MATCH);
        const UINT32 bits =
            codes.symbolCounts[coded.code] != 0 ? codes.symbols.lengths[coded.code] : UNUSED_SYMBOL_BITS;
        costs.symbols.push_back(bits + coded.extraBits);
    }
    for (UINT32 code = 0; code < DISTANCE_CODE_COUNT; code++) {
        const UINT32 bits = usage.distances[code] != 0 ? codes.distances.lengths[code] : UNUSED_DISTANCE_BITS;
        costs.distances.push_back(bits + extraBitsOfDistance(code));
    }
    return costs;
}

UINT64 DeflateFormat::bitsOf(const Usage & usage, const size_t, const size_t dataSize) const
{
    return std::min(BlockCodes(usage).bits(), storedBits(dataSize));
}

TightDeflate::TightDeflate(const UByteArray & data, const int windowBits) : original(data)
{
    if (windowBits < SMALLEST_WINDOW_BITS || windowBits > LARGEST_WINDOW_BITS)
        return;
    const DeflateFormat format(windowBits);
    CheapestWay::Search search(original, format);
    CheapestWay::Segment segment;
    while (search.next(segment))
        segments.push_back(segment);
}

static void writeBlockKind(BitWriter & bits, const UINT32 kind, const bool isLast)
{
    UINT32 value = kind;
    if (isLast)
        value |= LAST_BLOCK;
    bits.write(value, BLOCK_KIND_BITS);
}

static void writeStored(BitWriter & bits, const char* data, size_t size, const bool isLast)
{
    while (size > 0) {
        const UINT32 part = (UINT32)std::min(size, (size_t)LARGEST_STORED);
        writeBlockKind(bits, STORED_BLOCK, isLast && part == size);
        bits.finishByte();
        bits.write(part, STORED_SIZE_BITS);
        bits.write(part ^ LARGEST_STORED, STORED_SIZE_BITS);
        bits.append(data, part);
        data += part;
        size -= part;
    }
}

static void writeSymbols(BitWriter & bits, const BlockCodes & codes, const Symbol* symbols, const size_t count)
{
    for (size_t i = 0; i < count; i++) {
        if (symbols[i].symbol < MATCH_SYMBOLS) {
            codes.symbols.write(bits, symbols[i].symbol);
            continue;
        }
        const CodedValue length = codedLength(sizeOf(symbols[i]));
        const CodedValue distance = codedDistance(symbols[i].distance);
        codes.symbols.write(bits, length.code);
        bits.write(length.extra, length.extraBits);
        codes.distances.write(bits, distance.code);
        bits.write(distance.extra, distance.extraBits);
    }
    codes.symbols.write(bits, END_OF_BLOCK);
}

UByteArray TightDeflate::codes(const int emptyBlocksInFront, const bool hasSpareLength) const
{
    if (segments.empty())
        return UByteArray();
    BitWriter bits;
    for (int i = 0; i < emptyBlocksInFront; i++) {
        bits.write(STANDARD_CODES_BLOCK, BLOCK_KIND_BITS);
        bits.write(0, STANDARD_END_BITS);
    }
    const char* data = original.constData();
    bool needsSpareLength = hasSpareLength;
    for (size_t i = 0; i < segments.size(); i++) {
        const CheapestWay::Segment & segment = segments[i];
        for (size_t k = 0; k < segment.blocks.size(); k++) {
            const CheapestWay::Block & block = segment.blocks[k];
            const bool isLast = i + 1 == segments.size() && k + 1 == segment.blocks.size();
            const size_t size = block.dataEnd - block.dataStart;
            const BlockCodes codes(block.usage);
            if (codes.bits() >= storedBits(size)) {
                writeStored(bits, data, size, isLast);
            }
            else {
                writeBlockKind(bits, OWN_CODES_BLOCK, isLast);
                if (codes.writeHeader(bits, needsSpareLength))
                    needsSpareLength = false;
                writeSymbols(bits, codes, &segment.symbols[block.firstSymbol], block.symbolCount);
            }
            data += size;
        }
    }
    bits.finishByte();
    return UByteArray(bits.written().data(), (int)bits.written().size());
}
