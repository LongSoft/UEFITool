/* deflate_tight_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Tests of the packer that makes shorter Deflate codes than zlib does.
 */

#include <algorithm>
#include <random>
#include <string>
#include <vector>

#include "../../tests/unit/unit_tests.h"
#include "../third-party/zlib/zlib.h"
#include "deflate_tight.h"

namespace {

TEST_SUITE_BEGIN("deflate_tight");

static const int LARGEST_WINDOW_BITS = 15;
// zlib's matches keep this distance from the end of the window
static const size_t WINDOW_RESERVE = 262;

static UByteArray bytesOf(const std::string & data)
{
    return UByteArray(data.data(), (int)data.size());
}

// Short repetitions between bytes of which a few are much more frequent than the others, as in code
static std::string codeLike(const size_t size, const UINT32 seed)
{
    std::mt19937 random(seed);
    std::string data;
    while (data.size() < size) {
        if (data.size() > 64 && random() % 3 != 0) {
            const size_t reach = std::min(data.size(), (size_t)0x3000);
            const size_t from = data.size() - 1 - random() % (reach - 1);
            const size_t length = 2 + random() % 14;
            for (size_t i = 0; i < length; i++)
                data += data[from + i];
            continue;
        }
        data += (char)(random() % 16 * (random() % 16));
    }
    return data.substr(0, size);
}

static std::string noiseOf(const size_t size)
{
    std::mt19937 random(7);
    std::string data;
    for (size_t i = 0; i < size; i++)
        data += (char)(random() & 0xFF);
    return data;
}

// What zlib makes at its best
static size_t zlibSize(const UByteArray & data, const int windowBits)
{
    static const int strategies[] = { Z_DEFAULT_STRATEGY, Z_FILTERED };
    size_t best = SIZE_MAX;
    for (int memory = 8; memory <= 9; memory++) {
        for (size_t i = 0; i < 2; i++) {
            z_stream stream = { };
            REQUIRE(deflateInit2(&stream, Z_BEST_COMPRESSION, Z_DEFLATED, -windowBits, memory, strategies[i])
                    == Z_OK);
            std::vector<Bytef> codes((size_t)deflateBound(&stream, (uLong)data.size()));
            stream.next_in = reinterpret_cast<z_const Bytef*>(const_cast<char*>(data.constData()));
            stream.avail_in = (uInt)data.size();
            stream.next_out = codes.data();
            stream.avail_out = (uInt)codes.size();
            REQUIRE(deflate(&stream, Z_FINISH) == Z_STREAM_END);
            best = std::min(best, (size_t)stream.total_out);
            deflateEnd(&stream);
        }
    }
    return best;
}

// The data that zlib finds in the codes, which have to end where it does
static UByteArray inflated(const UByteArray & codes, const int windowBits, const size_t size)
{
    z_stream stream = { };
    REQUIRE(inflateInit2(&stream, -windowBits) == Z_OK);
    std::vector<Bytef> data(size + 1);
    stream.next_in = reinterpret_cast<z_const Bytef*>(const_cast<char*>(codes.constData()));
    stream.avail_in = (uInt)codes.size();
    stream.next_out = data.data();
    stream.avail_out = (uInt)data.size();
    CHECK(inflate(&stream, Z_FINISH) == Z_STREAM_END);
    CHECK(stream.avail_in == 0);
    const int found = (int)stream.total_out;
    inflateEnd(&stream);
    return UByteArray(reinterpret_cast<const char*>(data.data()), found);
}

enum { STORED = 0, STANDARD_CODES = 1, OWN_CODES = 2 };

struct FoundBlock {
    UINT32 kind;
    bool isLast;
    std::vector<UINT32> matches; // Their lengths
    UINT32 farthest;
    bool hasCompleteCodes; // With two or more in each set
    bool hasSharedRun;     // Of code lengths, from the end of one set to the start of the other
};

// Reads codes by the rules of the format alone, to see how they were made
class BlockReader {
public:
    explicit BlockReader(const UByteArray & codes) : bytes(codes), place(0) { }

    std::vector<FoundBlock> blocks()
    {
        std::vector<FoundBlock> found;
        do {
            FoundBlock block = { 0, bits(1) == 1, std::vector<UINT32>(), 0, true, false };
            block.kind = bits(2);
            if (block.kind == STORED)
                skipStored();
            else
                readCodes(block);
            found.push_back(block);
        } while (!found.back().isLast && place < (size_t)bytes.size() * 8);
        return found;
    }
    size_t bitsRead() const { return place; }

private:
    typedef std::vector<UINT32> Lengths;

    UByteArray bytes;
    size_t place;

    UINT32 bits(const UINT32 count)
    {
        UINT32 value = 0;
        for (UINT32 i = 0; i < count; i++, place++) {
            if (place / 8 >= (size_t)bytes.size())
                FAIL("the codes go on behind their end");
            value |= (UINT32)((UINT8)bytes.at((int)(place / 8)) >> (place % 8) & 1) << i;
        }
        return value;
    }

    void skipStored()
    {
        place = (place + 7) / 8 * 8;
        const UINT32 size = bits(16);
        CHECK(bits(16) == (size ^ 0xFFFF));
        place += (size_t)size * 8;
    }

    // Goes through the codes from the shortest ones on, as they are given out in that order
    UINT32 symbol(const Lengths & lengths)
    {
        UINT32 code = 0;
        UINT32 first = 0;
        for (UINT32 length = 1; length <= 15; length++) {
            code = code << 1 | bits(1);
            first <<= 1;
            for (UINT32 i = 0; i < lengths.size(); i++) {
                if (lengths[i] != length)
                    continue;
                if (code == first)
                    return i;
                first++;
            }
        }
        FAIL("no such code");
        return 0;
    }

    static bool isComplete(const Lengths & lengths)
    {
        UINT32 used = 0;
        UINT32 sum = 0;
        for (size_t i = 0; i < lengths.size(); i++) {
            used += lengths[i] != 0;
            sum += lengths[i] != 0 ? 0x8000U >> lengths[i] : 0;
        }
        return used >= 2 && sum == 0x8000;
    }

    void readLengths(FoundBlock & block, Lengths & symbols, Lengths & distances)
    {
        static const UINT8 order[] = { 16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15 };
        const UINT32 symbolCount = bits(5) + 257;
        const UINT32 distanceCount = bits(5) + 1;
        const UINT32 lengthCount = bits(4) + 4;
        CHECK(symbolCount <= 286);
        CHECK(distanceCount <= 30);
        Lengths lengthCodes(19, 0);
        for (UINT32 i = 0; i < lengthCount; i++)
            lengthCodes[order[i]] = bits(3);
        Lengths all;
        while (all.size() < symbolCount + distanceCount) {
            const UINT32 value = symbol(lengthCodes);
            const size_t start = all.size();
            if (value < 16)
                all.push_back(value);
            else if (value == 16)
                all.insert(all.end(), 3 + bits(2), all.back());
            else if (value == 17)
                all.insert(all.end(), 3 + bits(3), 0);
            else
                all.insert(all.end(), 11 + bits(7), 0);
            block.hasSharedRun = block.hasSharedRun || (start < symbolCount && all.size() > symbolCount);
        }
        CHECK(all.size() == symbolCount + distanceCount);
        symbols.assign(all.begin(), all.begin() + (std::ptrdiff_t)symbolCount);
        distances.assign(all.begin() + (std::ptrdiff_t)symbolCount, all.end());
        block.hasCompleteCodes = isComplete(symbols) && isComplete(distances) && isComplete(lengthCodes);
    }

    void readCodes(FoundBlock & block)
    {
        Lengths symbols(288, 8);
        Lengths distances(30, 5);
        std::fill(symbols.begin() + 144, symbols.begin() + 256, 9);
        std::fill(symbols.begin() + 256, symbols.begin() + 280, 7);
        if (block.kind == OWN_CODES)
            readLengths(block, symbols, distances);
        for (;;) {
            const UINT32 found = symbol(symbols);
            if (found == 256)
                return;
            if (found < 256)
                continue;
            UINT32 length = 258;
            if (found < 285) {
                const UINT32 extra = found < 265 ? 0 : (found - 261) / 4;
                length = found < 265 ? found - 254 : (((found - 265) % 4 + 4) << extra) + 3 + bits(extra);
            }
            block.matches.push_back(length);
            const UINT32 distance = symbol(distances);
            const UINT32 extra = distance < 4 ? 0 : distance / 2 - 1;
            const UINT32 start = distance < 4 ? distance + 1 : ((distance % 2 + 2) << extra) + 1;
            block.farthest = std::max(block.farthest, start + bits(extra));
        }
    }
};

// The size of the codes, which have to give the data back, and to be made as zlib makes them
static size_t checkedSize(const std::string & text, const int windowBits = LARGEST_WINDOW_BITS)
{
    const UByteArray data = bytesOf(text);
    const UByteArray codes = TightDeflate(data, windowBits).codes();
    REQUIRE_FALSE(codes.isEmpty());
    CHECK(inflated(codes, windowBits, text.size()) == data);
    const std::vector<FoundBlock> blocks = BlockReader(codes).blocks();
    for (size_t i = 0; i < blocks.size(); i++) {
        CHECK(blocks[i].isLast == (i + 1 == blocks.size()));
        CHECK((blocks[i].kind == STORED || blocks[i].kind == OWN_CODES));
        CHECK(blocks[i].hasCompleteCodes);
        CHECK_FALSE(blocks[i].hasSharedRun);
        CHECK(blocks[i].farthest <= ((size_t)1 << windowBits) - WINDOW_RESERVE);
    }
    return (size_t)codes.size();
}

TEST_CASE("Tightly packed codes unpack to the same data, and are shorter than zlib's")
{
    const size_t sizes[] = { 0x1000, 0x8000, 0x23456 };
    const int windows[] = { 15, 12, 9 };
    for (size_t i = 0; i < 3; i++) {
        for (size_t k = 0; k < 3; k++) {
            CAPTURE(i);
            CAPTURE(k);
            const std::string data = codeLike(sizes[i], (UINT32)i + 1);
            CHECK(checkedSize(data, windows[k]) < zlibSize(bytesOf(data), windows[k]));
        }
    }
}

TEST_CASE("Data that can't get smaller is stored")
{
    const size_t sizes[] = { 1, 5, 0xFFFF, 0x10000, 0x50000 };
    for (size_t i = 0; i < sizeof(sizes) / sizeof(sizes[0]); i++) {
        CAPTURE(sizes[i]);
        // A block holds up to FFFFh bytes, and each 40000h bytes of data begin a new one
        const size_t blocks = sizes[i] / 0xFFFF + 1 + sizes[i] / 0x40000;
        CHECK(checkedSize(noiseOf(sizes[i])) <= sizes[i] + 5 * blocks);
    }
}

TEST_CASE("Data with and without repetitions in it has blocks of both kinds")
{
    const std::string data = codeLike(0x8000, 1) + noiseOf(0x8000) + codeLike(0x8000, 2);
    CHECK(checkedSize(data) < zlibSize(bytesOf(data), LARGEST_WINDOW_BITS));
    const std::vector<FoundBlock> blocks =
        BlockReader(TightDeflate(bytesOf(data), LARGEST_WINDOW_BITS).codes()).blocks();
    REQUIRE(blocks.size() >= 3);
    CHECK(blocks.front().kind == OWN_CODES);
    CHECK(blocks.back().kind == OWN_CODES);
    CHECK(
        std::count_if(blocks.begin(), blocks.end(), [](const FoundBlock & block) { return block.kind == STORED; })
        > 0);
}

TEST_CASE("Data of a few bytes, and of one value only, survives tight Deflate packing")
{
    for (size_t size = 1; size < 12; size++) {
        checkedSize(std::string(size, 'a'));
        checkedSize(std::string("abcdefghijkl").substr(0, size));
    }
    checkedSize(std::string(1, '\0'));
    CHECK(checkedSize(std::string(0x50000, '\xFF')) < 0x200);
}

TEST_CASE("The longest match of Deflate has 258 bytes")
{
    for (size_t size = 257; size <= 260; size++) {
        CAPTURE(size);
        const std::string noise = noiseOf(size);
        const std::string data = noise + "xy" + noise;
        // Enough of one value makes a block with codes cheaper than a stored one
        checkedSize(data + std::string(0x400, '\0'));
        const UByteArray codes =
            TightDeflate(bytesOf(data + std::string(0x400, '\0')), LARGEST_WINDOW_BITS).codes();
        std::vector<UINT32> matches;
        const std::vector<FoundBlock> blocks = BlockReader(codes).blocks();
        for (size_t i = 0; i < blocks.size(); i++)
            matches.insert(matches.end(), blocks[i].matches.begin(), blocks[i].matches.end());
        REQUIRE_FALSE(matches.empty());
        CHECK(matches[0] == std::min(size, (size_t)258));
        CHECK(*std::max_element(matches.begin(), matches.end()) == 258);
    }
}

TEST_CASE("A repetition is used as far back as zlib does, and not farther")
{
    const int windows[] = { 9, 10, 15 };
    for (size_t i = 0; i < 3; i++) {
        CAPTURE(windows[i]);
        const std::string text = "A text of forty bytes that is repeated..";
        const std::string between = noiseOf(((size_t)1 << windows[i]) - WINDOW_RESERVE - text.size());
        const std::string end(0x400, '\0');
        const size_t near = checkedSize(text + between + text + end, windows[i]);
        const size_t far = checkedSize(text + between + "x" + text + end, windows[i]);
        CHECK(near + 20 < far);
    }
}

TEST_CASE("Data in several segments goes on with the matches of the one before")
{
    const std::string part = noiseOf(0x7000);
    std::string data;
    while (data.size() < 0x50000)
        data += part;
    // Each match of 258 bytes takes 13 bits for the distance and two for the codes
    const size_t matches = (data.size() - part.size()) / 258 + 1;
    CHECK(checkedSize(data) < part.size() + matches * 15 / 8 + 0x100);
}

TEST_CASE("Empty blocks can stand in front of tight codes")
{
    const std::string text = codeLike(0x3000, 5) + noiseOf(0x400);
    const TightDeflate packer(bytesOf(text), LARGEST_WINDOW_BITS);
    const int size = packer.codes().size();
    for (int count = 0; count <= 3; count++) {
        CAPTURE(count);
        const UByteArray codes = packer.codes(count);
        CHECK(inflated(codes, LARGEST_WINDOW_BITS, text.size()) == bytesOf(text));
        const std::vector<FoundBlock> blocks = BlockReader(codes).blocks();
        for (int i = 0; i < count; i++) {
            CHECK(blocks[(size_t)i].kind == STANDARD_CODES);
            CHECK(blocks[(size_t)i].matches.empty());
        }
        CHECK(blocks[(size_t)count].kind != STANDARD_CODES);
        // Each has 10 bits
        CHECK(codes.size() >= size + count * 10 / 8);
        CHECK(codes.size() <= size + count * 10 / 8 + 2);
    }
}

// The fewest bits for the counts with codes of up to 3 bits, by trying all sets of lengths
static UINT32 fewestBits(const std::vector<UINT32> & counts)
{
    UINT32 best = UINT32_MAX;
    std::vector<UINT32> lengths(counts.size(), 1);
    for (;;) {
        UINT32 sum = 0;
        UINT32 bits = 0;
        for (size_t i = 0; i < counts.size(); i++) {
            sum += 8U >> lengths[i];
            bits += counts[i] * lengths[i];
        }
        if (sum <= 8)
            best = std::min(best, bits);
        size_t i = 0;
        for (; i < lengths.size() && lengths[i] == 3; i++)
            lengths[i] = 1;
        if (i == lengths.size())
            return best;
        lengths[i]++;
    }
}

TEST_CASE("Tight codes can be longer by a few bits, for places that empty blocks alone can't fill")
{
    static const size_t SPARE_BITS = 3;
    const std::string text = codeLike(0x3000, 5);
    const TightDeflate packer(bytesOf(text), LARGEST_WINDOW_BITS);
    for (int count = 0; count <= 3; count++) {
        CAPTURE(count);
        const UByteArray codes = packer.codes(count, true);
        CHECK(inflated(codes, LARGEST_WINDOW_BITS, text.size()) == bytesOf(text));
        BlockReader usual(packer.codes(count));
        BlockReader longer(codes);
        const std::vector<FoundBlock> blocks = longer.blocks();
        CHECK(blocks.size() == usual.blocks().size());
        CHECK(blocks.back().hasCompleteCodes);
        CHECK(longer.bitsRead() == usual.bitsRead() + SPARE_BITS);
    }

    // Stored bytes have no place for them
    const std::string noise = noiseOf(0x400);
    const TightDeflate stored(bytesOf(noise), LARGEST_WINDOW_BITS);
    CHECK(stored.codes(0, true) == stored.codes());
}

TEST_CASE("Code lengths stay within their limit and are the best ones")
{
    std::vector<UINT32> growing(2, 1);
    while (growing.size() < 30)
        growing.push_back(growing[growing.size() - 1] + growing[growing.size() - 2]);
    const UINT32 limits[] = { 15, 7 };
    for (size_t i = 0; i < 2; i++) {
        const std::vector<UINT8> lengths = limitedCodeLengths(growing, limits[i]);
        REQUIRE(lengths.size() == growing.size());
        UINT32 sum = 0;
        for (size_t k = 0; k < lengths.size(); k++) {
            CHECK(lengths[k] >= 1);
            CHECK(lengths[k] <= limits[i]);
            sum += 0x8000U >> lengths[k];
        }
        CHECK(sum == 0x8000);
        CHECK(lengths.front() == limits[i]);
    }

    std::mt19937 random(3);
    for (int run = 0; run < 50; run++) {
        UINT32 most = 200;
        if (run % 2 != 0)
            most = 8;
        std::vector<UINT32> counts;
        for (int i = 0; i < 6; i++)
            counts.push_back(1 + random() % most);
        const std::vector<UINT8> lengths = limitedCodeLengths(counts, 3);
        UINT32 bits = 0;
        for (size_t i = 0; i < counts.size(); i++)
            bits += counts[i] * lengths[i];
        CHECK(bits == fewestBits(counts));
    }
}

TEST_CASE("A set of codes has two of them at least")
{
    const std::vector<UINT32> none(4, 0);
    const UINT8 firstTwo[] = { 1, 1, 0, 0 };
    CHECK(limitedCodeLengths(none, 15) == std::vector<UINT8>(firstTwo, firstTwo + 4));
    std::vector<UINT32> one = none;
    one[0] = 9;
    CHECK(limitedCodeLengths(one, 15) == std::vector<UINT8>(firstTwo, firstTwo + 4));
    one[0] = 0;
    one[3] = 9;
    const UINT8 firstAndLast[] = { 1, 0, 0, 1 };
    CHECK(limitedCodeLengths(one, 15) == std::vector<UINT8>(firstAndLast, firstAndLast + 4));
}

TEST_CASE("No data, and windows that zlib doesn't pack for, give no tight codes")
{
    CHECK(TightDeflate(UByteArray(), LARGEST_WINDOW_BITS).codes().isEmpty());
    CHECK(TightDeflate(bytesOf("abc"), 8).codes().isEmpty());
    CHECK(TightDeflate(bytesOf("abc"), 16).codes().isEmpty());
}

TEST_SUITE_END();

} // namespace
