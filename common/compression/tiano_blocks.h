/* tiano_blocks.h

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

#ifndef TIANO_BLOCKS_H
#define TIANO_BLOCKS_H

#include <utility>
#include <vector>

#include "../basetypes.h"

// See tiano.md
namespace TianoBlocks {

// A symbol is a byte of the data or, from MATCH_SYMBOLS on, the length of a match
const UINT32 MATCH_SYMBOLS = 256;
const UINT32 SHORTEST_MATCH = 3;
const UINT32 LONGEST_MATCH = 256;
const UINT32 SYMBOL_COUNT = MATCH_SYMBOLS + LONGEST_MATCH - SHORTEST_MATCH + 1;

// The code lengths of the symbols are packed with a code of their own. Its values from LENGTH_VALUES on are the
// lengths from 1 on, the ones before it are runs of symbols that aren't used.
const UINT32 LENGTH_VALUE_COUNT = 19;
const UINT32 UNUSED_ONE = 0;
const UINT32 UNUSED_SHORT_RUN = 1;
const UINT32 UNUSED_LONG_RUN = 2;
const UINT32 LENGTH_VALUES = 2;
const UINT32 SHORT_RUN_BITS = 4;
const UINT32 SHORTEST_SHORT_RUN = 3;
const UINT32 LONGEST_SHORT_RUN = 18;
const UINT32 SHORTEST_LONG_RUN = 20;

const UINT32 LONGEST_CODE = 16;
// So many bytes hold the longest code, wherever in the first of them it begins
const UINT32 PEEKED_BYTES = 3;
const UINT32 BYTE_BITS = 8;
const UINT32 COMPLETE_CODE = 1U << LONGEST_CODE;

// The widths of the fields in front of a block
const UINT32 BLOCK_SIZE_BITS = 16;
const UINT32 LENGTH_VALUE_COUNT_BITS = 5;
const UINT32 SYMBOL_COUNT_BITS = 9;

// A code length has 3 bits, from 7 on a further bit set for each one more. After the third length of the length
// values stands how many of the next ones aren't used.
const UINT32 CODE_LENGTH_BITS = 3;
const UINT32 LONG_CODE_LENGTH = 7;
const UINT32 GAP_INDEX = 3;
const UINT32 GAP_BITS = 2;
const UINT32 LONGEST_GAP = 3;
const UINT32 NO_GAP = 0xFFFFFFFF;

// What tells the two formats apart. Only the width of the field matters for unpacking.
struct Format {
    UINT32 distanceCountBits; // Width of the field with the number of code lengths for distances
    UINT32 windowBits;        // How far back a match can begin
    UINT32 matchBufferSize;   // Bytes a match takes in the packer's buffer, which decides where a block ends
    UINT32 shortMatchReach;   // How far back a match of the shortest length is still worth it
};

const Format & formatOf(UINT8 algorithm);

// Writes bits from the most significant one on
class BitWriter {
public:
    BitWriter() : pending(0), pendingBits(0) { }
    void write(UINT32 value, UINT32 count)
    {
        pending = (pending << count) | value;
        pendingBits += count;
        while (pendingBits >= 8) {
            pendingBits -= 8;
            bytes.push_back((char)(UINT8)(pending >> pendingBits));
        }
    }
    const std::vector<char> & written() const { return bytes; }
    UINT64 count() const { return (UINT64)bytes.size() * BYTE_BITS + pendingBits; }

private:
    UINT64 pending;
    UINT32 pendingBits;
    std::vector<char> bytes;
};

// A symbol of a block, with the distance if it is a match
struct Symbol {
    UINT32 symbol;
    UINT32 distance;
};

// How many bits a distance has, which is what its code stands for
UINT32 bitCount(UINT32 value);

// A Huffman code for symbols with these frequencies. The order in which equally frequent symbols get their codes
// is the one of EDK2's tools, because any other order gives other bytes.
class HuffmanWriter {
public:
    explicit HuffmanWriter(const std::vector<UINT32> & frequencies);

    bool usesOneSymbol() const { return hasOnlySymbol; }
    UINT32 theOnlySymbol() const { return onlySymbol; }
    UINT32 length(size_t symbol) const { return lengths[symbol]; }
    // How many lengths there are up to the last symbol that is used
    UINT32 usedLengths() const;
    void write(BitWriter & bits, UINT32 symbol) const { bits.write(codes[symbol], lengths[symbol]); }

private:
    UINT32 onlySymbol;
    bool hasOnlySymbol;
    std::vector<UINT8> lengths;
    std::vector<UINT16> codes;
    std::vector<UINT32> weights;                     // Of the symbols, then of the inner nodes of the tree
    std::vector<UINT32> heap;                        // Nodes with the lightest one first, index 0 isn't used
    std::vector<UINT32> leaves;                      // Symbols from the lightest one on
    std::vector<std::pair<UINT32, UINT32>> children; // Of the inner nodes

    void siftDown(size_t index);
    void buildTree();
    void addLeaf(UINT32 node);
    void setCodes();
    std::vector<UINT32> lengthCounts() const;
};

// How often a block uses each symbol, and each number of bits a distance has
struct Frequencies {
    explicit Frequencies(const Format & format);
    void add(const Symbol & added);
    void add(const Frequencies & others);

    std::vector<UINT32> symbols;
    std::vector<UINT32> distances;
};

// The codes of a block with these frequencies
struct BlockCodes {
    explicit BlockCodes(const Frequencies & frequencies);

    HuffmanWriter symbols;
    HuffmanWriter distances;
};

// Writes the size and the codes of a block, and then its symbols
void writeBlockHeader(BitWriter & bits, const Format & format, const BlockCodes & codes, size_t symbolCount);
void writeSymbols(BitWriter & bits, const BlockCodes & codes, const Symbol* symbols, size_t symbolCount);

} // namespace TianoBlocks

#endif // TIANO_BLOCKS_H
