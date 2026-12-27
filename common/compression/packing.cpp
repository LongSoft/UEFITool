/* packing.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Packing data into the place of a stream it takes over from.
 */

#include "packing.h"

#include <algorithm>
#include <cstdlib>
#include <memory>
#include <vector>

#include "../bytereader.h"
#include "../formats/uefi/uefi_section.h"
#include "../third-party/LZMA/LzmaDecompress.h"
#include "../third-party/LZMA/SDK/C/Bra.h"
#include "../third-party/LZMA/SDK/C/LzmaDec.h"
#include "../third-party/LZMA/SDK/C/LzmaEnc.h"
#include "../third-party/brotli/include/brotli/encode.h"
#include "../third-party/zlib/zlib.h"
#include "../utility.h"
#include "deflate_tight.h"
#include "intel_split_code.h"
#include "lz4.h"
#include "lz4_pack.h"
#include "zstandard.h"
#include "zstandard_pack.h"
#include "tiano.h"
#include "tiano_tight.h"

// In front of an LZMA stream stand its settings, the size of the dictionary and the size of the data
static const UINT32 LZMA_STREAM_HEADER_SIZE = LZMA_PROPS_SIZE + (UINT32)sizeof(UINT64);
static const UINT32 LZMA_WINDOW_OFFSET = sizeof(UINT8); // Also called its dictionary
static const int LZMA_LEVEL = 9;
// Intel's legacy LZMA has one more header in front
static const int LEGACY_HEADER_SIZE = (int)sizeof(UINT32);

// The numbers of an LzmaContext are packed as digits: the first one is at most 8, the others are at most 4
static const UINT32 LITERAL_BITS_VALUES = 9;
static const UINT32 POSITION_BITS_VALUES = 5;

// The header of a Zlib stream, whose first byte has the size of the window, 8 less than its number of bits
static const int ZLIB_HEADER_SIZE = 2;
static const int ZLIB_WINDOW_SHIFT = 4;
static const int ZLIB_WINDOW_BASE = 8;
// The header of a GZip stream up to the fields that its flags ask for
static const UINT32 GZIP_HEADER_SIZE = 10;
static const UINT32 GZIP_FLAGS_OFFSET = 3;
static const UINT8 GZIP_HAS_CHECKSUM = 0x02;
static const UINT8 GZIP_HAS_EXTRA = 0x04;
static const UINT8 GZIP_HAS_NAME = 0x08;
static const UINT8 GZIP_HAS_COMMENT = 0x10;

// The levels Brotli is packed with. Most streams of firmware are made with the first one, and the last is the
// tightest
static const int brotliQualities[] = { 9, BROTLI_MAX_QUALITY };
// How much of the memory that a section states stays free. EDK2's unpacker takes two buffers of 10000h bytes out
// of it, and the rest is for unpackers of other versions and processors, which need a little more than ours
static const UINT64 BROTLI_MEMORY_RESERVE = 0x30000;

namespace {

// How a byte of LZMA data depends on the ones in front of it, and on its place. They are packed into one byte
struct LzmaContext {
    UINT8 literalBits;         // Of the byte in front
    UINT8 literalPositionBits; // Of the place of a byte
    UINT8 positionBits;        // Of the place of a match
};

typedef std::vector<PackingAttempt> Attempts;

static void addAttempt(Attempts & attempts, const UString & settings, const int size, const int room,
                       const UINT64 memory = 0)
{
    const PackingAttempt attempt = { settings, (UINT32)size, (UINT32)room, memory };
    attempts.push_back(attempt);
}

// One way to pack data with LZMA
struct LzmaAttempt {
    UINT8 matchBytes; // That a match is looked up by
    UINT16 fastBytes; // A match of this length is taken without a look at others
    bool hasOldContext;
    LzmaContext context; // Without the old one
};

} // namespace

// From the one that is the best for most data on. Those after the first three help data that isn't code for
// x86, by so many bytes and this share of the stream at most. Large data that lacks more isn't worth their time
static const size_t LZMA_ATTEMPTS_FOR_MOST = 3;
static const UINT32 LZMA_GAIN_OF_SHORT = 0x2000;
static const UINT32 LZMA_GAIN_SHARE = 128;
static const LzmaAttempt lzmaAttempts[] = {
    { 4, 273, true, { } },          { 3, 273, true, { } },          { 2, 273, true, { } },
    { 2, 273, false, { 3, 0, 0 } }, { 2, 273, false, { 3, 0, 1 } }, { 2, 273, false, { 2, 0, 2 } },
    { 2, 273, false, { 1, 0, 2 } }, { 2, 273, false, { 0, 0, 2 } }, { 2, 273, false, { 0, 0, 0 } },
    { 2, 273, false, { 2, 0, 0 } }, { 2, 273, false, { 2, 1, 2 } }, { 2, 273, false, { 2, 1, 1 } },
    { 2, 273, false, { 1, 2, 2 } }, { 4, 128, false, { 3, 0, 0 } }, { 4, 273, false, { 3, 0, 1 } },
    { 2, 32, false, { 3, 0, 0 } },  { 4, 128, false, { 0, 1, 1 } },
};

// One way to pack data with Deflate
struct DeflateAttempt {
    int memoryLevel; // The more memory, the larger the blocks, and not all data is better off with large ones
    int strategy;
};

static const DeflateAttempt deflateAttempts[] = {
    { 8, Z_DEFAULT_STRATEGY }, { 9, Z_DEFAULT_STRATEGY }, { 7, Z_DEFAULT_STRATEGY }, { 6, Z_DEFAULT_STRATEGY },
    { 8, Z_FILTERED },         { 9, Z_FILTERED },         { 7, Z_FILTERED },         { 5, Z_DEFAULT_STRATEGY },
};

// Blocks of Deflate without data, which start and end with a whole byte. The last one of each is a stored block,
// whose size stands at the start of a byte, and the ones in front of it are only the end of a block in the
// standard codes
static const UINT8 oneEmptyBlock[] = { 0x00, 0x00, 0x00, 0xFF, 0xFF };
static const UINT8 twoEmptyBlocks[] = { 0x02, 0x00, 0x00, 0x00, 0xFF, 0xFF };
static const UINT8 threeEmptyBlocks[] = { 0x02, 0x08, 0x00, 0x00, 0x00, 0xFF, 0xFF };
// The bits of an empty block in the standard codes
static const int EMPTY_BLOCK_BITS = 10;
static const int EMPTY_BLOCK_CODE = 2;

static void* allocateForLzma(ISzAllocPtr, size_t size)
{
    return malloc(size);
}

static void freeForLzma(ISzAllocPtr, void* bytes)
{
    free(bytes);
}

static const ISzAlloc lzmaAllocator = { &allocateForLzma, &freeForLzma };

static bool readLzmaContext(const UINT8 packed, LzmaContext & context)
{
    const UINT32 bothPositionBits = packed / LITERAL_BITS_VALUES;
    if (bothPositionBits >= POSITION_BITS_VALUES * POSITION_BITS_VALUES)
        return false;
    context.literalBits = (UINT8)(packed % LITERAL_BITS_VALUES);
    context.literalPositionBits = (UINT8)(bothPositionBits % POSITION_BITS_VALUES);
    context.positionBits = (UINT8)(bothPositionBits / POSITION_BITS_VALUES);
    return true;
}

UINT8 lzmaLiteralBits(const UByteArray & stream)
{
    LzmaContext context;
    UINT8 packed = 0;
    if (!ByteReader(stream).read(0, packed) || !readLzmaContext(packed, context))
        return 0;
    return (UINT8)(context.literalBits + context.literalPositionBits);
}

static UINT8 packLzmaContext(const LzmaContext & context)
{
    const UINT32 bothPositionBits = context.literalPositionBits + POSITION_BITS_VALUES * context.positionBits;
    return (UINT8)(context.literalBits + LITERAL_BITS_VALUES * bothPositionBits);
}

// Older packers end a stream with a mark, although its header says where the data ends
static bool hasEndMark(const UByteArray & stream)
{
    const UINT8* const bytes = reinterpret_cast<const UINT8*>(stream.constData());
    UINT32 dataSize = 0;
    if (LzmaGetInfo(bytes, (UINT32)stream.size(), &dataSize) != U_SUCCESS
        || dataSize == 0
        || dataSize > maxDecompressedSize((UINT64)stream.size()))
        return false;
    std::vector<Byte> data(dataSize);
    SizeT unpackedSize = dataSize;
    SizeT packedSize = (SizeT)stream.size() - LZMA_STREAM_HEADER_SIZE;
    ELzmaStatus status = LZMA_STATUS_NOT_SPECIFIED;
    const SRes result = LzmaDecode(data.data(), &unpackedSize, bytes + LZMA_STREAM_HEADER_SIZE, &packedSize, bytes,
                                   LZMA_PROPS_SIZE, LZMA_FINISH_END, &status, &lzmaAllocator);
    return result == SZ_OK && status == LZMA_STATUS_FINISHED_WITH_MARK;
}

// The codes alone, empty when they can't be made
static UByteArray lzmaCodes(const UByteArray & data, const UINT32 dictionarySize, const LzmaContext & context,
                            const LzmaAttempt & attempt, const bool withEndMark)
{
    CLzmaEncProps settings;
    LzmaEncProps_Init(&settings);
    settings.level = LZMA_LEVEL;
    settings.fb = attempt.fastBytes;
    settings.dictSize = dictionarySize;
    settings.reduceSize = (UINT64)data.size(); // No match reaches farther, and the packer needs less memory
    settings.lc = context.literalBits;
    settings.lp = context.literalPositionBits;
    settings.pb = context.positionBits;
    settings.btMode = 1;
    settings.numHashBytes = attempt.matchBytes;
    settings.numThreads = 1;
    // More than data can take that doesn't get smaller
    std::vector<Byte> codes((size_t)data.size() + (size_t)data.size() / 2 + 0x80);
    SizeT codesSize = (SizeT)codes.size();
    Byte packedSettings[LZMA_PROPS_SIZE];
    SizeT settingsSize = sizeof(packedSettings);
    const int endMark = withEndMark ? 1 : 0;
    const SRes result =
        LzmaEncode(codes.data(), &codesSize, reinterpret_cast<const Byte*>(data.constData()), (SizeT)data.size(),
                   &settings, packedSettings, &settingsSize, endMark, NULL, &lzmaAllocator, &lzmaAllocator);
    if (result != SZ_OK)
        return UByteArray();
    return UByteArray(reinterpret_cast<const char*>(codes.data()), (int)codesSize);
}

UINT32 largestGain(const UINT32 streamSize)
{
    return LZMA_GAIN_OF_SHORT + streamSize / LZMA_GAIN_SHARE;
}

bool canWidenWindow(const UINT8 algorithm, const UByteArray & stream, const UINT32 dataSize)
{
    LE_UINT32 window = { };
    if ((algorithm != COMPRESSION_ALGORITHM_LZMA && algorithm != COMPRESSION_ALGORITHM_LZMAF86)
        || !ByteReader(stream).read(LZMA_WINDOW_OFFSET, window))
        return false;
    return dataSize > window && window < LARGEST_LZMA_WINDOW;
}

// The shortest stream of all attempts up to the first one that fits
static UByteArray packLzma(const UByteArray & data, const UByteArray & oldStream, const PackingChoice & choice,
                           PackedData & packed)
{
    const ByteReader reader(oldStream);
    UINT8 oldContextByte = 0;
    LE_UINT32 dictionarySize = { };
    LzmaContext oldContext = { };
    if (!reader.read(0, oldContextByte)
        || !reader.read(LZMA_WINDOW_OFFSET, dictionarySize)
        || !readLzmaContext(oldContextByte, oldContext))
        return UByteArray();

    if (choice.hasLargestWindow)
        dictionarySize = std::max((UINT32)dictionarySize, (UINT32)LARGEST_LZMA_WINDOW);
    packed.window = dictionarySize;
    // The sum decides how much memory an unpacker needs, and firmware gives it a fixed amount
    const int mostBits =
        std::max((int)choice.mostLiteralBits, oldContext.literalBits + oldContext.literalPositionBits);
    const bool withEndMark = hasEndMark(oldStream);
    const int gain = (int)largestGain((UINT32)oldStream.size());
    UByteArray shortest;
    for (size_t i = 0; i < sizeof(lzmaAttempts) / sizeof(lzmaAttempts[0]); i++) {
        if (choice.attempt != ALL_ATTEMPTS && choice.attempt != i)
            continue;
        if (choice.attempt == ALL_ATTEMPTS
            && i >= LZMA_ATTEMPTS_FOR_MOST
            && shortest.size() - oldStream.size() > gain)
            break;
        const LzmaAttempt & attempt = lzmaAttempts[i];
        LzmaContext context = attempt.context;
        if (attempt.hasOldContext)
            context = oldContext;
        if (context.literalBits + context.literalPositionBits > mostBits)
            continue;
        const UByteArray codes = lzmaCodes(data, dictionarySize, context, attempt, withEndMark);
        const UString settings =
            usprintf("lc%u lp%u pb%u, matches found by %u bytes and taken at %u", context.literalBits,
                     context.literalPositionBits, context.positionBits, attempt.matchBytes, attempt.fastBytes);
        addAttempt(packed.attempts, settings, codes.size() + (int)LZMA_STREAM_HEADER_SIZE, oldStream.size());
        if (codes.isEmpty()
            || (!shortest.isEmpty() && codes.size() + (int)LZMA_STREAM_HEADER_SIZE >= shortest.size()))
            continue;
        packed.bestAttempt = i;
        shortest = UByteArray(1, (char)packLzmaContext(context));
        shortest += UByteArray(reinterpret_cast<const char*>(&dictionarySize), (int)sizeof(dictionarySize));
        const LE_UINT64 dataSize((UINT64)data.size());
        shortest += UByteArray(reinterpret_cast<const char*>(&dataSize), (int)sizeof(dataSize)) + codes;
        if (shortest.size() <= oldStream.size())
            break;
    }
    return shortest;
}

// LZMA of code for x86, whose calls and jumps were given absolute addresses before
static UByteArray packLzmaX86(const UByteArray & data, const UByteArray & oldStream, const PackingChoice & choice,
                              PackedData & packed)
{
    UByteArray filtered = data;
    UINT32 state = Z7_BRANCH_CONV_ST_X86_STATE_INIT_VAL;
    z7_BranchConvSt_X86_Enc(reinterpret_cast<Byte*>(filtered.data()), (SizeT)filtered.size(), 0, &state);
    return packLzma(filtered, oldStream, choice, packed);
}

static UByteArray packIntelLzma(const UByteArray & data, const bool isSplitCode, const UByteArray & oldStream,
                                const size_t attempt, PackedData & packed)
{
    const UByteArray oldLzma = oldStream.mid(LEGACY_HEADER_SIZE);
    UByteArray oldData;
    UINT8 algorithm = COMPRESSION_ALGORITHM_UNKNOWN;
    UINT32 dictionarySize = 0;
    if (decompress(oldLzma, EFI_CUSTOMIZED_COMPRESSION, algorithm, dictionarySize, oldData) != U_SUCCESS)
        return UByteArray();
    UByteArray header = oldStream.left(LEGACY_HEADER_SIZE);
    UByteArray packedData = data;
    if (isSplitCode && !splitJoinedCode(data, oldData, packedData))
        return UByteArray();
    // Without split code it is a copy of the header of the first section, which can be another one now
    if (!isSplitCode && header == oldData.left(LEGACY_HEADER_SIZE))
        header = data.left(LEGACY_HEADER_SIZE);
    PackingChoice choice;
    choice.attempt = attempt;
    const UByteArray stream = packLzma(packedData, oldLzma, choice, packed);
    return stream.isEmpty() ? stream : header + stream;
}

// Empty blocks of so many bytes, none when there are no such blocks. These sizes are 1 to 4, 8 and 9
static UByteArray emptyBlocks(const int size)
{
    const int rest = size % (int)sizeof(oneEmptyBlock);
    UByteArray blocks;
    if (rest % 2 != 0)
        blocks = UByteArray(reinterpret_cast<const char*>(twoEmptyBlocks), (int)sizeof(twoEmptyBlocks));
    for (int i = 0; i < rest / 2; i++)
        blocks += UByteArray(reinterpret_cast<const char*>(threeEmptyBlocks), (int)sizeof(threeEmptyBlocks));
    if (blocks.size() > size)
        return UByteArray();
    while (blocks.size() < size)
        blocks += UByteArray(reinterpret_cast<const char*>(oneEmptyBlock), (int)sizeof(oneEmptyBlock));
    return blocks;
}

// The codes of one attempt behind some empty blocks that aren't whole bytes. Empty when they can't be made
static UByteArray deflateCodes(const UByteArray & data, const int windowBits, const DeflateAttempt & attempt,
                               const int emptyBlocksInFront)
{
    z_stream stream = { };
    // A negative number of bits stands for codes without a header
    if (deflateInit2(&stream, Z_BEST_COMPRESSION, Z_DEFLATED, -windowBits, attempt.memoryLevel, attempt.strategy)
        != Z_OK)
        return UByteArray();
    int result = Z_OK;
    for (int i = 0; i < emptyBlocksInFront && result == Z_OK; i++)
        result = deflatePrime(&stream, EMPTY_BLOCK_BITS, EMPTY_BLOCK_CODE);
    std::vector<Bytef> codes((size_t)deflateBound(&stream, (uLong)data.size())
                             + (size_t)(emptyBlocksInFront * EMPTY_BLOCK_BITS));
    stream.next_in = reinterpret_cast<z_const Bytef*>(const_cast<char*>(data.constData()));
    stream.avail_in = (uInt)data.size();
    stream.next_out = codes.data();
    stream.avail_out = (uInt)codes.size();
    if (result == Z_OK)
        result = deflate(&stream, Z_FINISH);
    const int size = (int)stream.total_out;
    deflateEnd(&stream);
    if (result != Z_STREAM_END)
        return UByteArray();
    return UByteArray(reinterpret_cast<const char*>(codes.data()), size);
}

// The codes of each attempt: with zlib's settings, then tight ones, then tight ones that are a few bits longer
class DeflatePacker {
public:
    DeflatePacker(const UByteArray & unpackedData, const int bitsOfWindow)
        : data(unpackedData),
          windowBits(bitsOfWindow)
    { }
    static size_t attemptCount() { return ZLIB_ATTEMPTS + 2; }
    static bool isTight(const size_t attempt) { return attempt >= ZLIB_ATTEMPTS; }
    static bool isLonger(const size_t attempt) { return attempt > ZLIB_ATTEMPTS; }
    // Empty when they can't be made
    UByteArray codes(const size_t attempt, const int emptyBlocksInFront)
    {
        if (!isTight(attempt))
            return deflateCodes(data, windowBits, deflateAttempts[attempt], emptyBlocksInFront);
        if (!tight)
            tight.reset(new TightDeflate(data, windowBits));
        return tight->codes(emptyBlocksInFront, isLonger(attempt));
    }
    static UString settings(const size_t attempt)
    {
        if (isLonger(attempt))
            return UString("all cheapest ways compared, one unused code length");
        if (isTight(attempt))
            return UString("all cheapest ways compared");
        return usprintf("memory level %d, strategy %d", deflateAttempts[attempt].memoryLevel,
                        deflateAttempts[attempt].strategy);
    }

private:
    static const size_t ZLIB_ATTEMPTS = sizeof(deflateAttempts) / sizeof(deflateAttempts[0]);

    const UByteArray & data;
    int windowBits;
    std::unique_ptr<TightDeflate> tight; // The search takes much longer than writing the codes
};

// Codes that fill their room, so that what stands behind them stays at the end, unless the size is stated. Less
// codes get empty blocks in front, first some that aren't whole bytes, as whole ones don't come in all sizes. The
// shortest codes of all attempts when none fits, and none when they can't be made
static UByteArray packDeflate(const UByteArray & data, const int windowBits, const int room,
                              const bool isSizeStated, Attempts & attempts)
{
    static const int MAX_EMPTY_BLOCKS = 3; // One more takes as many bits as a whole number of bytes
    DeflatePacker packer(data, windowBits);
    UByteArray shortest;
    for (size_t i = 0; i < DeflatePacker::attemptCount(); i++) {
        if (DeflatePacker::isLonger(i) && shortest.size() > room)
            break;
        for (int blocks = 0; blocks <= MAX_EMPTY_BLOCKS; blocks++) {
            const UByteArray codes = packer.codes(i, blocks);
            if (codes.isEmpty() && DeflatePacker::isTight(i))
                break;
            if (codes.isEmpty())
                return codes;
            UString settings = DeflatePacker::settings(i);
            if (!isSizeStated)
                settings += usprintf(", %d empty blocks in front", blocks);
            addAttempt(attempts, settings, codes.size(), room);
            if (shortest.isEmpty() || codes.size() < shortest.size())
                shortest = codes;
            if (codes.size() > room)
                break;
            const UByteArray filled = isSizeStated ? codes : emptyBlocks(room - codes.size()) + codes;
            if (isSizeStated || filled.size() == room)
                return filled;
        }
    }
    return shortest.size() > room ? shortest : UByteArray();
}

// The header stays, and behind the codes stands the checksum of the data with its highest byte first
static UByteArray packZlib(const UByteArray & data, const UByteArray & oldStream, const PackingChoice & choice,
                           Attempts & attempts)
{
    const int windowBits = (((UINT8)oldStream.at(0)) >> ZLIB_WINDOW_SHIFT) + ZLIB_WINDOW_BASE;
    const uLong sum =
        adler32(adler32(0, Z_NULL, 0), reinterpret_cast<const Bytef*>(data.constData()), (uInt)data.size());
    char trailer[sizeof(UINT32)];
    for (size_t i = 0; i < sizeof(trailer); i++)
        trailer[i] = (char)(UINT8)(sum >> (8 * (sizeof(trailer) - 1 - i)));
    const int room = oldStream.size() - ZLIB_HEADER_SIZE - (int)sizeof(trailer);
    const UByteArray codes = packDeflate(data, windowBits, room, choice.isSizeStated, attempts);
    if (codes.isEmpty())
        return codes;
    return oldStream.left(ZLIB_HEADER_SIZE) + codes + UByteArray(trailer, (int)sizeof(trailer));
}

// The size of the header of a GZip stream with the fields that its flags ask for, 0 if it goes on behind the end
static UINT32 gzipHeaderSize(const UByteArray & stream)
{
    const ByteReader reader(stream);
    UINT8 flags = 0;
    if (!reader.read(GZIP_FLAGS_OFFSET, flags))
        return 0;
    UINT32 size = GZIP_HEADER_SIZE;
    if (flags & GZIP_HAS_EXTRA) {
        LE_UINT16 extraSize = { };
        if (!reader.read(size, extraSize))
            return 0;
        size += (UINT32)sizeof(extraSize) + extraSize;
    }
    const UINT8 texts[] = { GZIP_HAS_NAME, GZIP_HAS_COMMENT };
    for (size_t i = 0; i < sizeof(texts); i++) {
        if ((flags & texts[i]) == 0)
            continue;
        UINT8 letter = 0;
        do {
            if (!reader.read(size, letter))
                return 0;
            size++;
        } while (letter != 0);
    }
    if (flags & GZIP_HAS_CHECKSUM)
        size += sizeof(UINT16);
    return reader.fits(0, size) ? size : 0;
}

// The header stays, and behind the codes stand the checksum and the size of the data
static UByteArray packGzip(const UByteArray & data, const UByteArray & oldStream, Attempts & attempts)
{
    const UINT32 headerSize = gzipHeaderSize(oldStream);
    if (headerSize == 0)
        return UByteArray();
    const LE_UINT32 trailer[] = {
        (UINT32)crc32(0, reinterpret_cast<const Bytef*>(data.constData()), (uInt)data.size()),
        (UINT32)data.size(),
    };
    const int room = oldStream.size() - (int)headerSize - (int)sizeof(trailer);
    const UByteArray codes = packDeflate(data, MAX_WBITS, room, false, attempts);
    if (codes.isEmpty())
        return codes;
    return oldStream.left((int)headerSize)
        + codes
        + UByteArray(reinterpret_cast<const char*>(trailer), (int)sizeof(trailer));
}

// The size of the window stands in the first bits of a stream: one bit, then two numbers of three bits each, which
// are only there if what is in front of them says nothing else
static int brotliWindowBits(const UINT8 start)
{
    static const int DEFAULT_BITS = 16;
    static const int LARGE_BITS = 17; // With the first number on top
    static const int SMALL_BITS = 8;  // With the second one on top
    const int large = (start >> 1) & 7;
    const int small = (start >> 4) & 7;
    if ((start & 1) == 0)
        return DEFAULT_BITS;
    if (large != 0 || small == 0)
        return LARGE_BITS + large;
    // The one number left stands for a window larger than the standard ones
    return small == 1 ? BROTLI_MAX_WINDOW_BITS : SMALL_BITS + small;
}

bool brotliMemoryLimit(const UByteArray & oldStream, const UINT64 statedMemory, UINT64 & limit)
{
    UByteArray unpacked;
    limit = 0;
    const bool isUnpacked = brotliDecompress(oldStream, unpacked, &limit) == U_SUCCESS;
    if (!isUnpacked)
        limit = 0;
    if (statedMemory > BROTLI_MEMORY_RESERVE)
        limit = std::max(limit, statedMemory - BROTLI_MEMORY_RESERVE);
    return isUnpacked;
}

UINT64 brotliMemoryToState(const UINT64 needed, const UINT64 limit)
{
    return needed > limit ? needed + BROTLI_MEMORY_RESERVE : 0;
}

// The first stream that fits and gets along with the memory the section states, or else the shortest one. The
// memory is what the section has to state for that one
static UByteArray packBrotli(const UByteArray & data, const UByteArray & oldStream, const UINT64 statedMemory,
                             PackedData & packed)
{
    UByteArray unpacked;
    UINT64 memoryLimit = 0;
    if (!brotliMemoryLimit(oldStream, statedMemory, memoryLimit))
        return UByteArray();

    UByteArray shortest;
    const int windowBits = brotliWindowBits((UINT8)oldStream.at(0));
    std::vector<uint8_t> codes(BrotliEncoderMaxCompressedSize((size_t)data.size()));
    for (size_t i = 0; i < sizeof(brotliQualities) / sizeof(brotliQualities[0]); i++) {
        size_t size = codes.size();
        if (BrotliEncoderCompress(brotliQualities[i], windowBits, BROTLI_MODE_GENERIC, (size_t)data.size(),
                                  reinterpret_cast<const uint8_t*>(data.constData()), &size, codes.data())
            != BROTLI_TRUE)
            return UByteArray();
        const UByteArray stream(reinterpret_cast<const char*>(codes.data()), (int)size);
        UINT64 needed = 0;
        if (brotliDecompress(stream, unpacked, &needed) != U_SUCCESS)
            continue;
        addAttempt(packed.attempts, usprintf("quality %d", brotliQualities[i]), stream.size(), oldStream.size(),
                   needed);
        if (!shortest.isEmpty() && stream.size() >= shortest.size())
            continue;
        shortest = stream;
        packed.memory = brotliMemoryToState(needed, memoryLimit);
        if (packed.memory == 0 && shortest.size() <= oldStream.size())
            break;
    }
    return shortest;
}

static UByteArray packLz4(const UByteArray & data, const UByteArray & oldStream, Attempts & attempts)
{
    const UByteArray stream = lz4Compress(data);
    addAttempt(attempts, UString("all cheapest ways compared"), stream.size(), oldStream.size());
    return stream;
}

static UByteArray packZstandard(const UByteArray & data, const UByteArray & oldStream, Attempts & attempts)
{
    const UByteArray stream = zstdCompress(data, zstdHasChecksum(oldStream));
    addAttempt(attempts, UString("the highest level"), stream.size(), oldStream.size());
    return stream;
}

bool canPack(const UINT8 algorithm)
{
    switch (algorithm) {
        case COMPRESSION_ALGORITHM_EFI11:
        case COMPRESSION_ALGORITHM_TIANO:
        case COMPRESSION_ALGORITHM_LZMA:
        case COMPRESSION_ALGORITHM_LZMA_INTEL_LEGACY:
        case COMPRESSION_ALGORITHM_LZMA_SPLIT_CODE:
        case COMPRESSION_ALGORITHM_LZMAF86:
        case COMPRESSION_ALGORITHM_GZIP:
        case COMPRESSION_ALGORITHM_ZLIB:
        case COMPRESSION_ALGORITHM_BROTLI:
        case COMPRESSION_ALGORITHM_LZ4:
        case COMPRESSION_ALGORITHM_ZSTD:              return true;
        default:                                      return false;
    }
}

static UByteArray pack(const UByteArray & data, const UINT8 algorithm, const UByteArray & oldStream,
                       const UINT64 statedMemory, const PackingChoice & choice, PackedData & packed)
{
    Attempts & attempts = packed.attempts;
    const size_t attempt = choice.attempt;
    switch (algorithm) {
        case COMPRESSION_ALGORITHM_LZMA: return packLzma(data, oldStream, choice, packed);
        case COMPRESSION_ALGORITHM_LZMA_INTEL_LEGACY:
            return packIntelLzma(data, false, oldStream, attempt, packed);
        case COMPRESSION_ALGORITHM_LZMA_SPLIT_CODE: return packIntelLzma(data, true, oldStream, attempt, packed);
        case COMPRESSION_ALGORITHM_LZMAF86:         return packLzmaX86(data, oldStream, choice, packed);
        case COMPRESSION_ALGORITHM_GZIP:            return packGzip(data, oldStream, attempts);
        case COMPRESSION_ALGORITHM_ZLIB:            return packZlib(data, oldStream, choice, attempts);
        case COMPRESSION_ALGORITHM_BROTLI:          return packBrotli(data, oldStream, statedMemory, packed);
        case COMPRESSION_ALGORITHM_LZ4:             return packLz4(data, oldStream, attempts);
        case COMPRESSION_ALGORITHM_ZSTD:            return packZstandard(data, oldStream, attempts);
        default:                                    return UByteArray();
    }
}

static bool isTianoOrEfi11(const UINT8 algorithm)
{
    return algorithm == COMPRESSION_ALGORITHM_EFI11 || algorithm == COMPRESSION_ALGORITHM_TIANO;
}

// Puts the size of the filled stream into the header of a Tiano one, which has to fill its section
static void setTianoSize(UByteArray & stream)
{
    const LE_UINT32 packedSize((UINT32)stream.size() - (UINT32)sizeof(TIANO_STREAM_HEADER));
    const char* const bytes = reinterpret_cast<const char*>(&packedSize);
    std::copy(bytes, bytes + sizeof(packedSize), stream.data());
}

// Tiano and EFI 1.1 look alike, and the format of another stream of the image can tell which one it likely is
static bool unpacksTo(const UByteArray & stream, const UINT8 algorithm, const UINT8 likelyAlgorithm,
                      const UByteArray & data)
{
    UByteArray unpacked;
    if (algorithm == COMPRESSION_ALGORITHM_GZIP)
        return gzipDecompress(stream, unpacked) == U_SUCCESS && unpacked == data;
    if (algorithm == COMPRESSION_ALGORITHM_ZLIB)
        return zlibDecompress(stream, unpacked) == U_SUCCESS && unpacked == data;
    if (algorithm == COMPRESSION_ALGORITHM_BROTLI)
        return brotliDecompress(stream, unpacked) == U_SUCCESS && unpacked == data;
    if (algorithm == COMPRESSION_ALGORITHM_LZ4)
        return lz4Decompress(stream, (UINT32)data.size(), unpacked) && unpacked == data;
    if (algorithm == COMPRESSION_ALGORITHM_ZSTD)
        return zstdDecompress(stream, (UINT32)data.size(), unpacked) && unpacked == data;
    UINT8 type = EFI_CUSTOMIZED_COMPRESSION;
    if (isTianoOrEfi11(algorithm))
        type = EFI_STANDARD_COMPRESSION;
    else if (algorithm == COMPRESSION_ALGORITHM_LZMAF86)
        type = EFI_CUSTOMIZED_COMPRESSION_LZMAF86;
    UINT8 foundAlgorithm = likelyAlgorithm;
    UINT32 dictionarySize = 0;
    return decompress(stream, type, foundAlgorithm, dictionarySize, unpacked) == U_SUCCESS
        && foundAlgorithm == algorithm
        && unpacked == data;
}

// The stream of EDK2's packer if it fits, so that data that is as it was gets its old stream back, else a
// tighter one, and the shorter one when neither fits. A few short streams are valid in both formats, and the
// parser takes them for one of the other format when no stream in front of them tells it which one the image
// has. They get the other packer's stream
static PackedData packTiano(const UByteArray & data, const UINT8 algorithm, const int room)
{
    PackedData packed = { UByteArray(), 0, 0, Attempts(), UString(), 0, 0 };
    UByteArray needsHint;
    UByteArray shortest;
    for (int tight = 0; tight < 2; tight++) {
        UByteArray stream = tight ? tianoCompressTight(data, algorithm) : tianoCompress(data, algorithm);
        const char* const settings = tight ? "all cheapest ways compared" : "like vendors do";
        addAttempt(packed.attempts, UString(settings), stream.size(), room);
        if (stream.isEmpty())
            continue;
        if (stream.size() < room)
            stream += UByteArray(room - stream.size(), '\0');
        setTianoSize(stream);
        const bool readsRight = unpacksTo(stream, algorithm, COMPRESSION_ALGORITHM_UNKNOWN, data);
        if (!readsRight && !unpacksTo(stream, algorithm, algorithm, data))
            continue;
        if (stream.size() > room) {
            if (shortest.isEmpty() || stream.size() < shortest.size())
                shortest = stream;
            continue;
        }
        if (readsRight) {
            packed.bytes = stream;
            return packed;
        }
        if (needsHint.isEmpty())
            needsHint = stream;
    }
    packed.bytes = needsHint.isEmpty() ? shortest : needsHint;
    if (packed.bytes.isEmpty())
        packed.problem = UString("the new stream unpacks to other data");
    else if (packed.bytes.size() > room)
        packed.missing = (UINT32)(packed.bytes.size() - room);
    return packed;
}

// Whether a stream was short enough and still isn't used, as nothing fills the rest of its place
static bool leftGap(const UINT8 algorithm, const Attempts & attempts)
{
    if (algorithm != COMPRESSION_ALGORITHM_ZLIB && algorithm != COMPRESSION_ALGORITHM_GZIP)
        return false;
    for (size_t i = 0; i < attempts.size(); i++) {
        if (attempts[i].size < attempts[i].room)
            return true;
    }
    return false;
}

PackedData packLike(const UByteArray & data, const UINT8 algorithm, const UByteArray & oldStream,
                    const UINT64 statedMemory, const PackingChoice & choice)
{
    PackedData packed = { UByteArray(), 0, 0, Attempts(), UString(), 0, 0 };
    if (!canPack(algorithm)) {
        packed.problem = UString("nothing packs this compression");
        return packed;
    }
    if (data.isEmpty() || oldStream.size() <= (int)sizeof(TIANO_STREAM_HEADER)) {
        packed.problem = UString("no data, or no old stream");
        return packed;
    }
    if (isTianoOrEfi11(algorithm))
        return packTiano(data, algorithm, oldStream.size());

    UByteArray stream = pack(data, algorithm, oldStream, statedMemory, choice, packed);
    if (stream.isEmpty()) {
        packed.problem = UString("the old stream or the data isn't understood");
        if (leftGap(algorithm, packed.attempts))
            packed.problem = UString("no stream fills its place to the last byte");
        return packed;
    }
    const bool canBeShorter = algorithm == COMPRESSION_ALGORITHM_ZLIB
        || algorithm == COMPRESSION_ALGORITHM_LZMA
        || algorithm == COMPRESSION_ALGORITHM_LZ4
        || algorithm == COMPRESSION_ALGORITHM_ZSTD;
    const bool isSizeStated = canBeShorter && choice.isSizeStated;
    if (stream.size() < oldStream.size() && !isSizeStated)
        stream += UByteArray((size_t)(oldStream.size() - stream.size()), '\0');
    if (!unpacksTo(stream, algorithm, algorithm, data)) {
        packed.problem = UString("the new stream unpacks to other data");
        return packed;
    }
    packed.bytes = stream;
    if (stream.size() > oldStream.size())
        packed.missing = (UINT32)(stream.size() - oldStream.size());
    return packed;
}
