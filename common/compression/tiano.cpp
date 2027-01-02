/* tiano.cpp

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
Copyright (c) 2004 - 2018, Intel Corporation. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#include "tiano.h"

#include <algorithm>
#include <utility>
#include <vector>

#include "../bytereader.h"
#include "tiano_blocks.h"

using namespace TianoBlocks;

namespace {

// --- Unpacking ---

// Reads bits from the most significant one on, zeros behind the end of the data
class BitReader {
public:
    BitReader(const UByteArray & stream)
        : bytes(reinterpret_cast<const UINT8*>(stream.constData())),
          size((size_t)stream.size()),
          bit(0)
    { }
    // The next bits without passing them, at most 16
    UINT32 peek(UINT32 count) const
    {
        UINT32 value = 0;
        const size_t first = (size_t)(bit / BYTE_BITS);
        for (size_t i = first; i < first + PEEKED_BYTES; i++) {
            const UINT32 next = i < size ? bytes[i] : 0;
            value = (value << BYTE_BITS) | next;
        }
        return (value >> (PEEKED_BYTES * BYTE_BITS - bit % BYTE_BITS - count)) & ((1U << count) - 1);
    }
    void skip(UINT32 count) { bit += count; }
    UINT32 read(UINT32 count)
    {
        if (count > 16) {
            const UINT32 high = read(count - 16);
            return (high << 16) | read(16);
        }
        const UINT32 value = peek(count);
        skip(count);
        return value;
    }
    bool isPastEnd() const { return bit > (UINT64)size * 8; }
    UINT64 bitsLeft() const { return isPastEnd() ? 0 : (UINT64)size * 8 - bit; }
    bool hasOnlyZerosLeft() const
    {
        size_t next = (size_t)(bit / BYTE_BITS);
        if (next < size && (UINT8)(bytes[next] << bit % BYTE_BITS) != 0)
            return false;
        for (next++; next < size; next++) {
            if (bytes[next] != 0)
                return false;
        }
        return true;
    }

private:
    const UINT8* bytes;
    size_t size;
    UINT64 bit;
};

// Reads the symbols of one Huffman code, whose codes are in the order of their lengths, then of their symbols
class HuffmanReader {
public:
    HuffmanReader() : onlySymbol(0), hasOnlySymbol(true) { }

    // The code of a block that uses one symbol, it takes no bits
    void setOnlySymbol(UINT32 symbol)
    {
        onlySymbol = symbol;
        hasOnlySymbol = true;
    }
    // Returns false if the code doesn't give every sequence of bits a meaning, as any real one does
    bool setLengths(const std::vector<UINT8> & codeLengths)
    {
        hasOnlySymbol = false;
        lengths = codeLengths;
        UINT32 counts[LONGEST_CODE + 1] = { };
        for (size_t i = 0; i < lengths.size(); i++)
            counts[lengths[i]]++;

        UINT32 code = 0;
        UINT32 index = 0;
        for (UINT32 length = 1; length <= LONGEST_CODE; length++) {
            code <<= 1;
            firstCode[length] = code;
            firstIndex[length] = index;
            code += counts[length];
            index += counts[length];
            codesEnd[length] = code << (LONGEST_CODE - length);
        }
        if (code != COMPLETE_CODE)
            return false;

        ordered.assign(index, 0);
        UINT32 next[LONGEST_CODE + 1];
        std::copy(firstIndex, firstIndex + LONGEST_CODE + 1, next);
        std::fill(quick, quick + (1 << QUICK_BITS), (UINT16)NOT_QUICK);
        for (size_t symbol = 0; symbol < lengths.size(); symbol++) {
            const UINT32 length = lengths[symbol];
            if (length == 0)
                continue;
            ordered[next[length]] = (UINT16)symbol;
            if (length <= QUICK_BITS) {
                const UINT32 symbolCode = firstCode[length] + next[length] - firstIndex[length];
                UINT16* entry = quick + ((size_t)symbolCode << (QUICK_BITS - length));
                std::fill(entry, entry + ((size_t)1 << (QUICK_BITS - length)), (UINT16)symbol);
            }
            next[length]++;
        }
        return true;
    }
    UINT32 read(BitReader & bits) const
    {
        if (hasOnlySymbol)
            return onlySymbol;
        const UINT32 ahead = bits.peek(LONGEST_CODE);
        const UINT16 symbol = quick[ahead >> (LONGEST_CODE - QUICK_BITS)];
        if (symbol != NOT_QUICK) {
            bits.skip(lengths[symbol]);
            return symbol;
        }
        UINT32 length = QUICK_BITS + 1;
        while (ahead >= codesEnd[length])
            length++;
        bits.skip(length);
        return ordered[firstIndex[length] + (ahead >> (LONGEST_CODE - length)) - firstCode[length]];
    }

private:
    // The symbols of codes up to this length are found in one step
    enum { QUICK_BITS = 10, NOT_QUICK = 0xFFFF };

    UINT32 onlySymbol;
    bool hasOnlySymbol;
    std::vector<UINT8> lengths;
    std::vector<UINT16> ordered; // Symbols in the order of their codes
    UINT16 quick[1 << QUICK_BITS];
    UINT32 firstCode[LONGEST_CODE + 1];
    UINT32 firstIndex[LONGEST_CODE + 1];
    UINT32 codesEnd[LONGEST_CODE + 1]; // First bits behind the codes up to a length
};

// Unpacks a stream in one format and stops at the first thing that can't be right in it
class Unpacker {
public:
    Unpacker(const UByteArray & stream, UINT32 size, const Format & streamFormat)
        : format(streamFormat),
          bits(stream),
          dataSize(size),
          damage(NULL)
    {
        while (bytes.size() < dataSize && !damage)
            unpackBlock();
    }

    UByteArray data() const { return UByteArray(bytes.data(), (int)bytes.size()); }
    size_t unpackedSize() const { return bytes.size(); }
    const char* whatIsWrong() const { return damage; }
    // A packer fills up the last byte of the codes with zeros and adds one more byte. More zeros fill a place
    // that is larger than the stream
    bool endsLikePacked() const { return bits.bitsLeft() >= BYTE_BITS && bits.hasOnlyZerosLeft(); }

private:
    const Format & format;
    BitReader bits;
    HuffmanReader lengthValues;
    HuffmanReader symbols;
    HuffmanReader distances;
    const size_t dataSize;
    std::vector<char> bytes;
    const char* damage;

    void unpackBlock()
    {
        UINT32 left = bits.read(BLOCK_SIZE_BITS);
        if (left == 0) {
            damage = "a block is empty";
            return;
        }
        if (!readLengths(lengthValues, LENGTH_VALUE_COUNT, LENGTH_VALUE_COUNT_BITS, GAP_INDEX)
            || !readSymbolLengths()
            || !readLengths(distances, (1U << format.distanceCountBits) - 1, format.distanceCountBits, NO_GAP))
            return;

        // Only now, because the wrong format rarely gets here
        bytes.reserve(dataSize);
        while (left > 0 && bytes.size() < dataSize && !damage) {
            const UINT32 symbol = symbols.read(bits);
            left--;
            if (symbol < MATCH_SYMBOLS)
                bytes.push_back((char)(UINT8)symbol);
            else
                copyMatch(symbol - MATCH_SYMBOLS + SHORTEST_MATCH);
        }
        if (!damage && bits.isPastEnd())
            damage = "the codes go on past the end";
        if (!damage && left > 0)
            damage = "a block goes on past the end of the data";
    }

    void copyMatch(UINT32 length)
    {
        // The code gives the number of bits of the distance, the first of which is always set
        UINT32 distance = distances.read(bits);
        if (distance > 1)
            distance = (1U << (distance - 1)) | bits.read(distance - 1);
        if (distance >= bytes.size()) {
            damage = "a match begins before the data";
            return;
        }
        if (length > dataSize - bytes.size()) {
            damage = "a match goes on past the end of the data";
            length = (UINT32)(dataSize - bytes.size());
        }
        // A match may reach into its own copy, so it is copied byte by byte
        const size_t from = bytes.size() - distance - 1;
        for (UINT32 i = 0; i < length; i++)
            bytes.push_back(bytes[from + i]);
    }

    // The code lengths of the length values and of the distances
    bool readLengths(HuffmanReader & code, UINT32 count, UINT32 countBits, UINT32 gapIndex)
    {
        const UINT32 used = bits.read(countBits);
        if (used == 0)
            return setOnlySymbol(code, bits.read(countBits), count);
        if (used > count)
            return setDamage("a code has too many lengths");

        std::vector<UINT8> lengths(count, 0);
        UINT32 index = 0;
        while (index < used) {
            UINT32 length = bits.read(CODE_LENGTH_BITS);
            while (length >= LONG_CODE_LENGTH && bits.read(1) != 0) {
                length++;
                if (length > LONGEST_CODE)
                    return setDamage("a code is too long");
            }
            lengths[index] = (UINT8)length;
            index++;
            if (index == gapIndex)
                index += bits.read(GAP_BITS);
        }
        return setLengths(code, lengths);
    }

    bool readSymbolLengths()
    {
        const UINT32 used = bits.read(SYMBOL_COUNT_BITS);
        if (used == 0)
            return setOnlySymbol(symbols, bits.read(SYMBOL_COUNT_BITS), SYMBOL_COUNT);
        if (used > SYMBOL_COUNT)
            return setDamage("a code has too many lengths");

        std::vector<UINT8> lengths(SYMBOL_COUNT, 0);
        UINT32 index = 0;
        while (index < used) {
            const UINT32 value = lengthValues.read(bits);
            if (value == UNUSED_ONE)
                index++;
            else if (value == UNUSED_SHORT_RUN)
                index += SHORTEST_SHORT_RUN + bits.read(SHORT_RUN_BITS);
            else if (value == UNUSED_LONG_RUN)
                index += SHORTEST_LONG_RUN + bits.read(SYMBOL_COUNT_BITS);
            else {
                lengths[index] = (UINT8)(value - LENGTH_VALUES);
                index++;
            }
        }
        // The last length is never a run, so nothing may follow it
        if (index > used)
            return setDamage("a code has too many lengths");
        return setLengths(symbols, lengths);
    }

    bool setOnlySymbol(HuffmanReader & code, UINT32 symbol, UINT32 count)
    {
        if (symbol >= count)
            return setDamage("a code has an unknown symbol");
        code.setOnlySymbol(symbol);
        return true;
    }
    bool setLengths(HuffmanReader & code, const std::vector<UINT8> & lengths)
    {
        return code.setLengths(lengths) || setDamage("a code is incomplete");
    }
    bool setDamage(const char* reason)
    {
        damage = reason;
        return false;
    }
};

// --- Packing ---

// Finds the longest match before each position of the data, in a tree of all strings that begin in the window.
// This is the search of EDK2's tools. Which of several equally long matches it finds depends on how the tree grew,
// so a simpler search would find other ones and give other bytes.
//
// The text holds two windows. Nodes from windowSize on are the leaves, one for each position in its second half,
// the ones below it are inner nodes. The leaves' numbers are also the roots, one for each first byte.
class MatchFinder {
public:
    MatchFinder(const UByteArray & data, UINT32 windowBits)
        : source(reinterpret_cast<const UINT8*>(data.constData())),
          sourceLeft((size_t)data.size()),
          windowSize(1 << windowBits),
          hashShift(windowBits - BYTE_BITS - 1), // Spreads a node's children over half a window
          text((size_t)windowSize * 2 + LONGEST_MATCH, 0),
          levels((size_t)windowSize + BYTE_VALUES, 1),
          childCounts((size_t)windowSize + BYTE_VALUES, 0),
          positions((size_t)windowSize + BYTE_VALUES, NONE),
          isCurrent((size_t)windowSize + BYTE_VALUES, 0),
          parents((size_t)windowSize * 2, NONE),
          previous((size_t)windowSize * 2, NONE),
          next((size_t)hash(windowSize - 1, BYTE_VALUES - 1) + windowSize + 1, NONE),
          firstFree(1),
          position(windowSize),
          left(0),
          matchPosition(0),
          matchLength(0)
    {
        for (INT32 node = 1; node < windowSize - 1; node++)
            next[node] = node + 1;
        fill(windowSize, windowSize + LONGEST_MATCH);
        insert();
        limitLength();
    }

    void advance()
    {
        left--;
        position++;
        if (position == windowSize * 2) {
            std::copy(text.begin() + windowSize, text.end(), text.begin());
            fill(windowSize + LONGEST_MATCH, windowSize);
            position = windowSize;
        }
        remove();
        insert();
    }
    // The text goes on behind the end of the data, a match doesn't
    void limitLength() { matchLength = std::min(matchLength, left); }

    bool atEnd() const { return left <= 0; }
    UINT32 length() const { return (UINT32)matchLength; }
    // How many bytes lie between the match and the position
    UINT32 distance() const { return (UINT32)(position - matchPosition - 1) & (UINT32)(windowSize - 1); }
    UINT8 lastByte() const { return text[(size_t)position - 1]; }

private:
    enum { BYTE_VALUES = 256, NONE = 0, LONG_MATCH = 4 };

    const UINT8* source;
    size_t sourceLeft;
    const INT32 windowSize;
    const UINT32 hashShift;
    std::vector<UINT8> text;
    std::vector<INT32> levels; // How many bytes the strings below a node share
    std::vector<INT32> childCounts;
    std::vector<INT32> positions; // Where the latest string below a node begins
    std::vector<UINT8> isCurrent; // The position was passed on to the parent already
    std::vector<INT32> parents;
    std::vector<INT32> previous; // The children with one hash value are a list
    std::vector<INT32> next;
    INT32 firstFree; // Of the inner nodes, the others follow in next
    INT32 position;
    INT32 left;
    INT32 matchPosition;
    INT32 matchLength;

    INT32 hash(INT32 node, INT32 byte) const { return node + (byte << hashShift) + windowSize * 2; }

    void fill(INT32 to, UINT32 size)
    {
        const size_t count = std::min((size_t)size, sourceLeft);
        std::copy(source, source + count, text.begin() + to);
        source += count;
        sourceLeft -= count;
        left += (INT32)count;
    }
    // A position of the text that isn't before the current one is from one window earlier
    INT32 inWindow(INT32 textPosition) const
    {
        return textPosition >= position ? textPosition - windowSize : textPosition;
    }

    INT32 child(INT32 node, UINT8 byte)
    {
        INT32 found = next[hash(node, byte)];
        // The end of the list stops the search
        parents[NONE] = node;
        while (parents[found] != node)
            found = next[found];
        return found;
    }
    void addChild(INT32 node, UINT8 byte, INT32 added)
    {
        const INT32 list = hash(node, byte);
        const INT32 following = next[list];
        next[list] = added;
        next[added] = following;
        previous[following] = added;
        previous[added] = list;
        parents[added] = node;
        childCounts[node]++;
    }
    // Puts a node into the list of another one, in its place
    void replace(INT32 node, INT32 by)
    {
        next[previous[node]] = by;
        previous[by] = previous[node];
        previous[next[node]] = by;
        next[by] = next[node];
        parents[by] = parents[node];
    }

    // Splits a node where its strings and the one at the position part
    void split(INT32 node)
    {
        const INT32 added = firstFree;
        firstFree = next[added];
        childCounts[added] = 0;
        replace(node, added);
        levels[added] = matchLength;
        positions[added] = position;
        isCurrent[added] = 0;
        addChild(added, text[(size_t)(matchPosition + matchLength)], node);
        addChild(added, text[(size_t)(position + matchLength)], position);
    }

    void insert()
    {
        INT32 node;
        INT32 parent;
        if (matchLength >= LONG_MATCH) {
            // The string behind the first byte of a long match is in the tree, the search goes on from there
            matchLength--;
            node = (matchPosition + 1) | windowSize;
            parent = parents[node];
            while (parent == NONE) {
                node = next[node];
                parent = parents[node];
            }
            while (levels[parent] >= matchLength) {
                node = parent;
                parent = parents[parent];
            }
            INT32 above = parent;
            while (isCurrent[above]) {
                positions[above] = position;
                isCurrent[above] = 0;
                above = parents[above];
            }
            if (above < windowSize) {
                positions[above] = position;
                isCurrent[above] = 1;
            }
        }
        else {
            parent = text[(size_t)position] + windowSize;
            const UINT8 second = text[(size_t)position + 1];
            node = child(parent, second);
            if (node == NONE) {
                addChild(parent, second, position);
                matchLength = 1;
                return;
            }
            matchLength = 2;
        }

        for (;;) {
            INT32 level = LONGEST_MATCH;
            INT32 latest = node;
            if (node < windowSize) {
                level = levels[node];
                latest = positions[node];
            }
            matchPosition = inWindow(latest);
            while (matchLength < level) {
                if (text[(size_t)(position + matchLength)] != text[(size_t)(matchPosition + matchLength)]) {
                    split(node);
                    return;
                }
                matchLength++;
            }
            if (matchLength >= (INT32)LONGEST_MATCH)
                break;
            positions[node] = position;
            isCurrent[node] = 0;
            parent = node;
            const UINT8 following = text[(size_t)(position + matchLength)];
            node = child(parent, following);
            if (node == NONE) {
                addChild(parent, following, position);
                return;
            }
            matchLength++;
        }

        // The same string again: the new position takes the place of the old one, which points to it
        replace(node, position);
        parents[node] = NONE;
        next[node] = position;
    }

    // Takes the string out that the position had one window ago
    void remove()
    {
        const INT32 parent = parents[position];
        if (parent == NONE)
            return;
        next[previous[position]] = next[position];
        previous[next[position]] = previous[position];
        parents[position] = NONE;
        if (parent >= windowSize)
            return;
        childCounts[parent]--;
        if (childCounts[parent] > 1)
            return;

        // One child is left, it takes the place of its parent. Passes the latest position on to the nodes above.
        const INT32 remaining = inWindow(positions[parent]);
        INT32 latest = remaining;
        INT32 above = parents[parent];
        while (isCurrent[above]) {
            latest = std::max(latest, inWindow(positions[above]));
            positions[above] = latest | windowSize;
            isCurrent[above] = 0;
            above = parents[above];
        }
        if (above < windowSize) {
            latest = std::max(latest, inWindow(positions[above]));
            positions[above] = latest | windowSize;
            isCurrent[above] = 1;
        }

        const INT32 only = child(parent, text[(size_t)(remaining + levels[parent])]);
        next[previous[only]] = next[only];
        previous[next[only]] = previous[only];
        replace(parent, only);
        parents[parent] = NONE;
        next[parent] = firstFree;
        firstFree = parent;
    }
};

// Packs data into blocks
class Packer {
public:
    Packer(const UByteArray & data, const Format & streamFormat)
        : format(streamFormat),
          bufferSize(0),
          frequencies(streamFormat)
    {
        packData(data);
        writeBlock();
        // Fills up the last byte, one more follows
        bits.write(0, BYTE_BITS - 1);
        bits.write(0, BYTE_BITS);
    }
    UByteArray packed() const
    {
        // Less than a whole byte can be left over, and it holds only zeros
        return UByteArray(bits.written().data(), (int)bits.written().size());
    }

private:
    // The packer's buffer, with one byte of flags for every 8 symbols
    enum { BUFFER_SIZE = 16 * 1024, SYMBOLS_PER_FLAGS = 8 };

    const Format & format;
    BitWriter bits;
    std::vector<Symbol> block;
    UINT32 bufferSize;
    Frequencies frequencies;

    void packData(const UByteArray & data)
    {
        MatchFinder finder(data, format.windowBits);
        while (!finder.atEnd()) {
            const UINT32 length = finder.length();
            const UINT32 distance = finder.distance();
            finder.advance();
            finder.limitLength();
            // A longer match at the next byte is better than this one
            const bool isWorthIt = length >= SHORTEST_MATCH
                && finder.length() <= length
                && (length > SHORTEST_MATCH || distance <= format.shortMatchReach);
            if (!isWorthIt) {
                addSymbol(finder.lastByte(), 0);
                continue;
            }
            addSymbol(MATCH_SYMBOLS + length - SHORTEST_MATCH, distance);
            for (UINT32 i = 1; i < length; i++)
                finder.advance();
            finder.limitLength();
        }
    }

    void addSymbol(UINT32 symbol, UINT32 distance)
    {
        if (block.size() % SYMBOLS_PER_FLAGS == 0) {
            if (bufferSize >= BUFFER_SIZE - format.matchBufferSize * SYMBOLS_PER_FLAGS)
                writeBlock();
            bufferSize++;
        }
        const Symbol added = { symbol, distance };
        block.push_back(added);
        bufferSize += symbol >= MATCH_SYMBOLS ? format.matchBufferSize : 1;
        frequencies.add(added);
    }

    void writeBlock()
    {
        const BlockCodes codes(frequencies);
        writeBlockHeader(bits, format, codes, block.size());
        writeSymbols(bits, codes, block.data(), block.size());
        block.clear();
        bufferSize = 0;
        frequencies = Frequencies(format);
    }
};

// Whether EDK2's packer gives the codes of a stream for its data. Bytes can follow them
bool isPackedFrom(const UByteArray & stream, const UByteArray & data, UINT8 algorithm)
{
    const int headerSize = (int)sizeof(TIANO_STREAM_HEADER);
    const UByteArray codes = tianoCompress(data, algorithm).mid(headerSize);
    return stream.mid(headerSize, codes.size()) == codes;
}

// Which of the two formats a stream has that was unpacked in both
UINT8 findAlgorithm(const UByteArray & stream, const Unpacker & tiano, const Unpacker & efi11,
                    UINT8 likelyAlgorithm)
{
    // Nearly always one of them finds something that can't be right in the first block
    const bool fitsTiano = tiano.whatIsWrong() == NULL;
    const bool fitsEfi11 = efi11.whatIsWrong() == NULL;
    if (fitsTiano != fitsEfi11)
        return fitsTiano ? COMPRESSION_ALGORITHM_TIANO : COMPRESSION_ALGORITHM_EFI11;
    if (fitsTiano && tiano.endsLikePacked() != efi11.endsLikePacked())
        return tiano.endsLikePacked() ? COMPRESSION_ALGORITHM_TIANO : COMPRESSION_ALGORITHM_EFI11;

    if (likelyAlgorithm == COMPRESSION_ALGORITHM_TIANO || likelyAlgorithm == COMPRESSION_ALGORITHM_EFI11)
        return likelyAlgorithm;

    bool isEfi11 = false;
    if (!fitsTiano) // A damaged stream gets further in its own format
        isEfi11 = efi11.unpackedSize() > tiano.unpackedSize();
    else // Packing the data again gives the same stream only in its own format
        isEfi11 = !isPackedFrom(stream, tiano.data(), COMPRESSION_ALGORITHM_TIANO)
            && isPackedFrom(stream, efi11.data(), COMPRESSION_ALGORITHM_EFI11);
    return isEfi11 ? COMPRESSION_ALGORITHM_EFI11 : COMPRESSION_ALGORITHM_TIANO;
}

} // namespace

bool tianoDecompress(const UByteArray & stream, TianoData & result, UINT8 likelyAlgorithm)
{
    TIANO_STREAM_HEADER header;
    const ByteReader reader(stream);
    if (!reader.read(0, header)
        || !reader.fits(sizeof(header), header.PackedSize)
        || header.UnpackedSize > (UINT32)INT32_MAX)
        return false;

    const UByteArray packed = stream.mid(sizeof(header), (int)header.PackedSize);
    const Unpacker tiano(packed, header.UnpackedSize, formatOf(COMPRESSION_ALGORITHM_TIANO));
    const Unpacker efi11(packed, header.UnpackedSize, formatOf(COMPRESSION_ALGORITHM_EFI11));

    result.algorithm = findAlgorithm(stream, tiano, efi11, likelyAlgorithm);
    const Unpacker & found = result.algorithm == COMPRESSION_ALGORITHM_EFI11 ? efi11 : tiano;
    if (found.whatIsWrong() && found.unpackedSize() == 0)
        return false;
    result.data = found.data();
    result.damage = found.whatIsWrong();
    const bool fitsBoth = !tiano.whatIsWrong() && !efi11.whatIsWrong();
    result.isAmbiguous =
        fitsBoth && tiano.endsLikePacked() == efi11.endsLikePacked() && tiano.data() != efi11.data();
    return true;
}

UByteArray tianoCompress(const UByteArray & data, UINT8 algorithm)
{
    const UByteArray packed = Packer(data, formatOf(algorithm)).packed();
    const TIANO_STREAM_HEADER header = { (UINT32)packed.size(), (UINT32)data.size() };
    return UByteArray(reinterpret_cast<const char*>(&header), (int)sizeof(header)) + packed;
}
