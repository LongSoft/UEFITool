/* packing_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Tests of packing data into the place of a stream.
 */

#include <algorithm>
#include <string>
#include <vector>

#include "../../tests/unit/image_helpers.h"
#include "../../tests/unit/unit_tests.h"
#include "../formats/uefi/uefi_section.h"
#include "../third-party/LZMA/SDK/C/Bra.h"
#include "../third-party/LZMA/SDK/C/LzmaEnc.h"
#include "../third-party/brotli/include/brotli/encode.h"
#include "../third-party/zlib/zlib.h"
#include "../utility.h"
#include "deflate_tight.h"
#include "intel_split_code.h"
#include "lz4_pack.h"
#include "zstandard_pack.h"
#include "packing.h"
#include "tiano.h"

namespace {

TEST_SUITE_BEGIN("packing");

// Text that packs to about a third, with a part that depends on the seed
static UByteArray textOf(const size_t size, const UINT32 seed)
{
    std::string text;
    UINT32 state = seed;
    while (text.size() < size) {
        state = state * 1103515245U + 12345U;
        text += "Module " + std::to_string(state >> 16 & 0x3FF) + " of the volume, ";
    }
    return UByteArray(text.data(), (int)size);
}

// Bytes no packer makes shorter
static UByteArray noiseOf(const size_t size)
{
    std::string noise;
    UINT32 state = 1;
    while (noise.size() < size) {
        state = state * 1103515245U + 12345U;
        noise += (char)(state >> 16 & 0xFF);
    }
    return UByteArray(noise.data(), (int)size);
}

static void* allocate(ISzAllocPtr, size_t size)
{
    return malloc(size);
}

static void release(ISzAllocPtr, void* bytes)
{
    free(bytes);
}

// An LZMA stream with the header of EDK2's tools, as weak or good as the number of fast bytes
static UByteArray lzmaStream(const UByteArray & data, const bool hasEndMark = false, const int fastBytes = 273,
                             const UINT32 window = 0x800000)
{
    CLzmaEncProps settings;
    LzmaEncProps_Init(&settings);
    settings.dictSize = window;
    settings.fb = fastBytes;
    settings.level = fastBytes > 32 ? 9 : 1;
    settings.writeEndMark = hasEndMark ? 1 : 0;
    const ISzAlloc allocator = { &allocate, &release };
    std::vector<Byte> stream((size_t)data.size() * 2 + 0x100);
    SizeT size = stream.size() - 13;
    SizeT settingsSize = 5;
    REQUIRE(LzmaEncode(&stream[13], &size, reinterpret_cast<const Byte*>(data.constData()), (SizeT)data.size(),
                       &settings, &stream[0], &settingsSize, settings.writeEndMark, NULL, &allocator, &allocator)
            == SZ_OK);
    for (int i = 0; i < 8; i++)
        stream[5 + i] = (Byte)((UINT64)data.size() >> (8 * i));
    return UByteArray(reinterpret_cast<const char*>(&stream[0]), (int)(size + 13));
}

static UByteArray unpackedOf(const UByteArray & stream, const UINT8 type, UINT8 algorithm)
{
    const UINT8 expected = algorithm;
    UINT32 dictionarySize = 0;
    UByteArray data;
    REQUIRE(decompress(stream, type, algorithm, dictionarySize, data) == U_SUCCESS);
    CHECK(algorithm == expected);
    return data;
}

static UByteArray unlzma(const UByteArray & stream)
{
    return unpackedOf(stream, EFI_CUSTOMIZED_COMPRESSION, COMPRESSION_ALGORITHM_LZMA);
}

static bool endsWithZeros(const UByteArray & bytes, const int count)
{
    return bytes.right(count) == UByteArray(count, '\0');
}

TEST_CASE("Data packed into the place of an LZMA stream fills it and can be unpacked")
{
    const UByteArray old = lzmaStream(textOf(0x8000, 1));
    UByteArray data = textOf(0x8000, 1);
    data[0x4000] = '#';
    const UByteArray shorter = textOf(0x6000, 1);
    const UByteArray inputs[] = { textOf(0x8000, 1), shorter };
    for (size_t i = 0; i < 2; i++) {
        const PackedData packed = packLike(inputs[i], COMPRESSION_ALGORITHM_LZMA, old);
        CHECK(packed.missing == 0);
        REQUIRE(packed.bytes.size() == old.size());
        CHECK(unlzma(packed.bytes) == inputs[i]);
    }
    CHECK(packLike(textOf(0x8000, 1), COMPRESSION_ALGORITHM_LZMA, old).bytes == old);
    CHECK(endsWithZeros(packLike(shorter, COMPRESSION_ALGORITHM_LZMA, old).bytes, 0x100));
}

TEST_CASE("The dictionary of an LZMA stream stays as it was")
{
    UByteArray old = lzmaStream(textOf(0x2000, 1));
    old[3] = 0x10; // 100000h in place of 800000h
    const PackedData packed = packLike(textOf(0x2000, 1), COMPRESSION_ALGORITHM_LZMA, old);
    REQUIRE(packed.bytes.size() == old.size());
    CHECK(packed.bytes.left(13) == old.left(13));
}

TEST_CASE("Data larger than the window of its LZMA stream packs shorter with the largest window")
{
    // The second half is a copy of the first one, which is too far away for the window
    const UByteArray data = noiseOf(0x10000) + noiseOf(0x10000);
    const UByteArray old = lzmaStream(data, false, 273, 0x4000);
    REQUIRE(old.size() > 0x20000);
    const PackedData same = packLike(data, COMPRESSION_ALGORITHM_LZMA, old);
    CHECK(same.bytes == old);
    CHECK(same.window == 0x4000);

    PackingChoice widened;
    widened.hasLargestWindow = true;
    const UByteArray place = old.left(0x100);
    const UINT8 algorithms[] = { COMPRESSION_ALGORITHM_LZMA, COMPRESSION_ALGORITHM_LZMAF86 };
    const UINT8 types[] = { EFI_CUSTOMIZED_COMPRESSION, EFI_CUSTOMIZED_COMPRESSION_LZMAF86 };
    for (size_t i = 0; i < 2; i++) {
        CAPTURE(i);
        const PackedData packed = packLike(data, algorithms[i], place, 0, widened);
        CHECK(packed.window == LARGEST_LZMA_WINDOW);
        CHECK(packed.bytes.mid(1, 4) == UByteArray("\0\0\0\x01", 4));
        CHECK(packed.bytes.size() < 0x11000);
        CHECK(unpackedOf(packed.bytes, types[i], algorithms[i]) == data);
    }
    // The unpackers of other formats aren't known to take any window
    CHECK(packLike(textOf(0x1000, 1), COMPRESSION_ALGORITHM_TIANO,
                   tianoCompress(textOf(0x1000, 1), COMPRESSION_ALGORITHM_TIANO), 0, widened)
              .window
          == 0);
}

TEST_CASE("Only an LZMA stream with a smaller window than its data can get a larger one")
{
    const UByteArray small = lzmaStream(textOf(0x100, 1), false, 273, 0x4000);
    const UByteArray largest = lzmaStream(textOf(0x100, 1), false, 273, LARGEST_LZMA_WINDOW);
    CHECK_FALSE(canWidenWindow(COMPRESSION_ALGORITHM_LZMA, small, 0x4000));
    CHECK(canWidenWindow(COMPRESSION_ALGORITHM_LZMA, small, 0x4001));
    CHECK(canWidenWindow(COMPRESSION_ALGORITHM_LZMAF86, small, 0x4001));
    CHECK_FALSE(canWidenWindow(COMPRESSION_ALGORITHM_LZMA, largest, 0x2000000));
    CHECK_FALSE(canWidenWindow(COMPRESSION_ALGORITHM_TIANO, small, 0x4001));
    CHECK_FALSE(canWidenWindow(COMPRESSION_ALGORITHM_LZMA_INTEL_LEGACY, small, 0x4001));
    CHECK_FALSE(canWidenWindow(COMPRESSION_ALGORITHM_LZMA, small.left(4), 0x4001));
}

TEST_CASE("The settings that packed data best can be used alone")
{
    std::string letters;
    UINT32 state = 1;
    while (letters.size() < 0x800) {
        state = state * 1103515245U + 12345U;
        letters += (char)('A' + (state >> 16 & 0xF));
    }
    const UByteArray data(letters.data(), (int)letters.size());
    const UByteArray best = lzmaStream(data);
    const UByteArray place = best.left(best.size() - 8);
    const PackedData all = packLike(data, COMPRESSION_ALGORITHM_LZMA, place);
    REQUIRE(all.missing == 0);
    REQUIRE(all.bestAttempt > 0);
    PackingChoice one;
    CHECK(one.attempt == ALL_ATTEMPTS);
    one.attempt = all.bestAttempt;
    const PackedData alone = packLike(data, COMPRESSION_ALGORITHM_LZMA, place, 0, one);
    CHECK(alone.bytes == all.bytes);
    CHECK(alone.bestAttempt == all.bestAttempt);
    CHECK(alone.attempts.size() == 1);
    CHECK(packLike(data, COMPRESSION_ALGORITHM_LZMA, best).bestAttempt == 0);
    one.attempt = 1000;
    CHECK(packLike(data, COMPRESSION_ALGORITHM_LZMA, place, 0, one).bytes.isEmpty());
}

TEST_CASE("Other settings gain a fixed size and a share of the stream at most")
{
    CHECK(largestGain(0) == 0x2000);
    CHECK(largestGain(0x80000) == 0x3000);
}

TEST_CASE("An LZMA stream gets an end mark when the old one had it")
{
    const UByteArray data = textOf(0x2000, 1);
    const UByteArray old = lzmaStream(data, true);
    CHECK(packLike(data, COMPRESSION_ALGORITHM_LZMA, old).bytes == old);
    // Filled up behind its end, it isn't taken for one with a mark
    const PackedData filled = packLike(textOf(0x1000, 1), COMPRESSION_ALGORITHM_LZMA, lzmaStream(data));
    const PackedData again = packLike(textOf(0x1000, 1), COMPRESSION_ALGORITHM_LZMA, filled.bytes);
    CHECK(again.bytes == filled.bytes);
}

TEST_CASE("An LZMA stream that ends before the size in its header unpacks to the data it has")
{
    const UByteArray data = textOf(0x2000, 1);
    UByteArray cut = lzmaStream(data, true);
    cut[6] = 0x30; // 3000h bytes
    const UByteArray whole = lzmaStream(data, true);
    const UByteArray legacyHeader(4, '\x11');
    const struct {
        UByteArray stream;
        UINT8 type;
        UINT8 algorithm;
        bool isDamaged;
    } cases[] = {
        { whole, EFI_CUSTOMIZED_COMPRESSION, COMPRESSION_ALGORITHM_LZMA, false },
        { cut, EFI_CUSTOMIZED_COMPRESSION, COMPRESSION_ALGORITHM_LZMA, true },
        { cut, EFI_CUSTOMIZED_COMPRESSION_LZMAF86, COMPRESSION_ALGORITHM_LZMAF86, true },
        { legacyHeader + cut, EFI_CUSTOMIZED_COMPRESSION, COMPRESSION_ALGORITHM_LZMA_INTEL_LEGACY, true },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        // The bytes behind the stream aren't a part of it
        const UByteArray input = cases[i].stream + UByteArray(0x20, '\x5A');
        UINT8 algorithm = COMPRESSION_ALGORITHM_UNKNOWN;
        UINT32 dictionarySize = 0;
        UINT32 streamSize = 0;
        const char* damage = NULL;
        UByteArray unpacked;
        REQUIRE(decompress(input, cases[i].type, algorithm, dictionarySize, unpacked, &damage, &streamSize)
                == U_SUCCESS);
        CHECK(algorithm == cases[i].algorithm);
        CHECK(unpacked == data);
        CHECK(streamSize == (UINT32)cases[i].stream.size());
        CHECK((damage != NULL) == cases[i].isDamaged);
    }
}

TEST_CASE("Data that doesn't fit with the settings of the old LZMA stream is packed with others")
{
    // Letters that tell nothing about the next one: the fewer contexts, the sooner the packer knows them
    std::string letters;
    UINT32 state = 1;
    while (letters.size() < 0x800) {
        state = state * 1103515245U + 12345U;
        letters += (char)('A' + (state >> 16 & 0xF));
    }
    const UByteArray data(letters.data(), (int)letters.size());
    const UByteArray best = lzmaStream(data);
    const PackedData same = packLike(data, COMPRESSION_ALGORITHM_LZMA, best);
    CHECK(same.bytes == best);
    const PackedData other = packLike(data, COMPRESSION_ALGORITHM_LZMA, best.left(best.size() - 8));
    REQUIRE(other.bytes.size() == best.size() - 8);
    CHECK(other.bytes[0] != best[0]);
    CHECK(unlzma(other.bytes) == data);

    // An unpacker that was made for fewer contexts gets no more of them
    UByteArray fewContexts = best.left(best.size() - 8);
    fewContexts[0] = 0;
    const PackedData few = packLike(data, COMPRESSION_ALGORITHM_LZMA, fewContexts);
    REQUIRE(few.bytes.size() == fewContexts.size());
    CHECK(few.bytes[0] == 0);
}

TEST_CASE("Data that lacks more room than other LZMA settings gain isn't packed with them")
{
    std::string letters;
    UINT32 state = 1;
    while (letters.size() < 0x8000) {
        state = state * 1103515245U + 12345U;
        letters += (char)('A' + (state >> 16 & 0xF));
    }
    const UByteArray data(letters.data(), (int)letters.size());
    const UByteArray best = lzmaStream(data);
    const UByteArray places[] = { best.left(best.size() - 0x1000), best.left(0x20) };
    UINT32 needed[2] = { };
    for (size_t i = 0; i < 2; i++) {
        const PackedData packed = packLike(data, COMPRESSION_ALGORITHM_LZMA, places[i]);
        CHECK((UINT32)packed.bytes.size() == (UINT32)places[i].size() + packed.missing);
        needed[i] = packed.missing + (UINT32)places[i].size();
    }
    CHECK(needed[0] < needed[1]);
    CHECK(needed[1] <= (UINT32)best.size());
}

TEST_CASE("Data that would only fit with more contexts than the old LZMA stream had doesn't fit")
{
    // The highest 3 bits of a byte follow from those of the one in front of it, and the others from nothing
    std::string bytes;
    UINT32 state = 1;
    for (UINT32 i = 0; i < 0x2000; i++) {
        state = state * 1103515245U + 12345U;
        bytes += (char)((i % 7 << 5) + (state >> 16 & 0x1F));
    }
    const UByteArray data(bytes.data(), (int)bytes.size());
    const UByteArray best = lzmaStream(data);
    CHECK(packLike(data, COMPRESSION_ALGORITHM_LZMA, best).bytes == best);
    UByteArray fewContexts = best;
    fewContexts[0] = 0;
    const PackedData few = packLike(data, COMPRESSION_ALGORITHM_LZMA, fewContexts);
    CHECK(few.missing > 0);
    CHECK((UINT32)few.bytes.size() == (UINT32)best.size() + few.missing);
    CHECK(unlzma(few.bytes) == data);
}

TEST_CASE("An unpacker with memory for more contexts than the old LZMA stream had can get them")
{
    // As above, the highest 3 bits of a byte follow from those of the one in front of it
    std::string bytes;
    UINT32 state = 1;
    for (UINT32 i = 0; i < 0x2000; i++) {
        state = state * 1103515245U + 12345U;
        bytes += (char)((i % 7 << 5) + (state >> 16 & 0x1F));
    }
    const UByteArray data(bytes.data(), (int)bytes.size());
    UByteArray old = lzmaStream(data);
    REQUIRE(old.at(0) == 0x5D); // 3, 0 and 2 bits
    old[0] = 1;
    const UINT8 most[] = { 0, 2, 3, 8 };
    for (size_t i = 0; i < sizeof(most); i++) {
        CAPTURE(i);
        PackingChoice choice;
        choice.mostLiteralBits = most[i];
        const PackedData packed = packLike(data, COMPRESSION_ALGORITHM_LZMA, old, 0, choice);
        CHECK(unlzma(packed.bytes) == data);
        CHECK((packed.missing == 0) == (most[i] >= 3));
        // The old settings go first, and none has more bits than the unpacker takes, or than the old stream
        REQUIRE_FALSE(packed.attempts.empty());
        CHECK(str(packed.attempts[0].settings).find("lc1 lp0 pb0") == 0);
        for (size_t k = 0; k < packed.attempts.size(); k++) {
            const std::string settings = str(packed.attempts[k].settings);
            const int sum = settings[2] - '0' + settings[6] - '0';
            CHECK(sum <= std::max((int)most[i], 1));
        }
    }
}

TEST_CASE("An LZMA stream whose size is stated is as long as its codes")
{
    const UByteArray old = lzmaStream(textOf(0x8000, 1));
    const UByteArray shorter = textOf(0x6000, 1);
    PackingChoice choice;
    choice.isSizeStated = true;
    const PackedData packed = packLike(shorter, COMPRESSION_ALGORITHM_LZMA, old, 0, choice);
    CHECK(packed.missing == 0);
    CHECK(packed.bytes == lzmaStream(shorter));
    CHECK(packed.bytes.size() < old.size());
}

TEST_CASE("Data that needs more room than the old stream says how much")
{
    const UByteArray noise = noiseOf(0x1000);
    const UByteArray lzma = lzmaStream(textOf(0x1000, 1));
    const PackedData packed = packLike(noise, COMPRESSION_ALGORITHM_LZMA, lzma);
    CHECK(unlzma(packed.bytes) == noise);
    CHECK((UINT32)packed.bytes.size() == (UINT32)lzma.size() + packed.missing);
    CHECK(packed.missing > 0x1000 - (UINT32)lzma.size());
    CHECK(packed.missing <= (UINT32)(lzmaStream(noise).size() - lzma.size()));

    const UINT8 formats[] = { COMPRESSION_ALGORITHM_EFI11, COMPRESSION_ALGORITHM_TIANO };
    for (size_t i = 0; i < 2; i++) {
        const UByteArray old = tianoCompress(textOf(0x1000, 1), formats[i]);
        const PackedData tiano = packLike(noise, formats[i], old);
        CHECK(unpackedOf(tiano.bytes, EFI_STANDARD_COMPRESSION, formats[i]) == noise);
        CHECK(tiano.missing > 0x1000 - (UINT32)old.size());
        CHECK(tiano.missing <= (UINT32)(tianoCompress(noise, formats[i]).size() - old.size()));
    }
}

TEST_CASE("Data packed into the place of a Tiano or EFI 1.1 stream fills it and can be unpacked")
{
    const UINT8 formats[] = { COMPRESSION_ALGORITHM_EFI11, COMPRESSION_ALGORITHM_TIANO };
    for (size_t i = 0; i < 2; i++) {
        const UByteArray data = textOf(0x8000, 1);
        const UByteArray old = tianoCompress(data, formats[i]);
        CHECK(packLike(data, formats[i], old).bytes == old);

        const UByteArray shorter = textOf(0x6000, 1);
        const PackedData packed = packLike(shorter, formats[i], old);
        REQUIRE(packed.bytes.size() == old.size());
        CHECK(packed.missing == 0);
        CHECK(packed.bytes.left(4) == old.left(4));
        CHECK(endsWithZeros(packed.bytes, 0x100));
        CHECK(unpackedOf(packed.bytes, EFI_STANDARD_COMPRESSION, formats[i]) == shorter);
    }
}

// What a stream of Tiano's and EFI 1.1's is taken for that is the first one of its image
static UINT8 formatWithoutOthers(const UByteArray & stream)
{
    UINT8 algorithm = COMPRESSION_ALGORITHM_UNKNOWN;
    UINT32 dictionarySize = 0;
    UByteArray data;
    REQUIRE(decompress(stream, EFI_STANDARD_COMPRESSION, algorithm, dictionarySize, data) == U_SUCCESS);
    return algorithm;
}

TEST_CASE("A short Tiano or EFI 1.1 stream with bytes behind it isn't taken for the other format")
{
    const UINT8 formats[] = { COMPRESSION_ALGORITHM_EFI11, COMPRESSION_ALGORITHM_TIANO };
    // A few streams of both packers are valid in both formats, and they rely on the format of other streams
    int takenForOther = 0;
    for (UINT32 seed = 0; seed < 400; seed++) {
        CAPTURE(seed);
        // Letters that are seldom repeated, so that most are packed one by one
        std::string letters;
        UINT32 state = seed;
        while (letters.size() < 0x10 + seed % 0xF0) {
            state = state * 1103515245U + 12345U;
            letters += (char)('A' + (state >> 16) % 26);
        }
        const UINT8 format = formats[seed % 2];
        const UByteArray data(letters.data(), (int)letters.size());
        const UByteArray old = tianoCompress(data, format) + UByteArray((int)(1 + seed % 11), '\0');
        const PackedData packed = packLike(data, format, old);
        REQUIRE(packed.bytes.size() == old.size());
        takenForOther += formatWithoutOthers(packed.bytes) != format ? 1 : 0;
        CHECK(unpackedOf(packed.bytes, EFI_STANDARD_COMPRESSION, format) == data);
    }
    CHECK(takenForOther <= 2);
}

TEST_CASE("Data that EDK2's packer leaves too long for the old Tiano or EFI 1.1 stream is packed tighter")
{
    const UINT8 formats[] = { COMPRESSION_ALGORITHM_EFI11, COMPRESSION_ALGORITHM_TIANO };
    for (size_t i = 0; i < 2; i++) {
        const UByteArray data = textOf(0x8000, 1);
        // One byte less than EDK2's packer needs
        const UByteArray old = tianoCompress(data, formats[i]).left(tianoCompress(data, formats[i]).size() - 1);
        const PackedData packed = packLike(data, formats[i], old);
        REQUIRE(packed.bytes.size() == old.size());
        CHECK(packed.missing == 0);
        CHECK(unpackedOf(packed.bytes, EFI_STANDARD_COMPRESSION, formats[i]) == data);
    }
}

// Calls to one place from everywhere, which the x86 filter makes the same. Without it every distance is another
// one
static UByteArray callsTo(const UINT32 place)
{
    std::string code;
    UINT32 state = 1;
    while (code.size() < 0x4000) {
        state = state * 1103515245U + 12345U;
        code += std::string((state >> 16 & 7) + 1, '\x90') + '\xE8' + std::string(4, '\0');
        const UINT32 distance = place - (UINT32)code.size();
        for (size_t i = 0; i < 4; i++)
            code[code.size() - 4 + i] = (char)(distance >> (8 * i));
    }
    return toBytes(code);
}

static UByteArray x86Filtered(const UByteArray & data)
{
    UByteArray filtered = data;
    UInt32 state = Z7_BRANCH_CONV_ST_X86_STATE_INIT_VAL;
    z7_BranchConvSt_X86_Enc(reinterpret_cast<Byte*>(filtered.data()), (SizeT)filtered.size(), 0, &state);
    return filtered;
}

TEST_CASE("Code for x86 goes through the filter before it is packed")
{
    const UByteArray data = callsTo(0x3000);
    const UByteArray old = lzmaStream(x86Filtered(data));
    CHECK(packLike(data, COMPRESSION_ALGORITHM_LZMAF86, old).bytes == old);
    const UByteArray other = callsTo(0x2000);
    const UByteArray longer = old + UByteArray(0x40, '\0');
    const PackedData packed = packLike(other, COMPRESSION_ALGORITHM_LZMAF86, longer);
    REQUIRE(packed.bytes.size() == longer.size());
    CHECK(unpackedOf(packed.bytes, EFI_CUSTOMIZED_COMPRESSION_LZMAF86, COMPRESSION_ALGORITHM_LZMAF86) == other);
    // Without the filter it wouldn't fit
    CHECK(packLike(other, COMPRESSION_ALGORITHM_LZMA, longer).missing > 0);
}

TEST_CASE("Intel's legacy LZMA keeps the copy of the first section header in front")
{
    const UByteArray data = toBytes(std::string("\x00\x10\x00\x19", 4)) + textOf(0xFFC, 1);
    const UByteArray other = toBytes(std::string("\x00\x10\x00\x17", 4)) + textOf(0xFFC, 1);
    const UByteArray old = data.left(4) + lzmaStream(data);
    CHECK(packLike(data, COMPRESSION_ALGORITHM_LZMA_INTEL_LEGACY, old).bytes == old);
    const PackedData packed = packLike(other, COMPRESSION_ALGORITHM_LZMA_INTEL_LEGACY, old + UByteArray(4, '\0'));
    REQUIRE(packed.bytes.size() == old.size() + 4);
    CHECK(packed.bytes.left(4) == other.left(4));
    CHECK(unlzma(packed.bytes.mid(4)) == other);

    // A header that isn't the copy of anything stays as it is
    const UByteArray strange =
        toBytes(std::string("\x00\x10\x00\x00", 4)) + lzmaStream(data) + UByteArray(4, '\0');
    const PackedData kept = packLike(other, COMPRESSION_ALGORITHM_LZMA_INTEL_LEGACY, strange);
    REQUIRE(kept.bytes.size() == strange.size());
    CHECK(kept.bytes.left(4) == strange.left(4));
}

TEST_CASE("Intel's split code is split again before it is packed")
{
    // One piece of data and one of code, in which only B8h has an operand
    const std::string text = "Some data in front of the code";
    const std::string code = std::string("\x90\xB8\x01\x02\x03\x04\xC3", 7);
    std::string opcodes(0x400, '\0');
    put(opcodes, 2 * 0xB8, 0x3010, 2);
    std::string container(sizeof(SPLIT_CODE_HEADER), '\0');
    const size_t dataOffset = container.size() + 3 * sizeof(SPLIT_CODE_PIECE);
    const size_t codeOffset = dataOffset + text.size();
    const size_t end = codeOffset + code.size();
    put(container, 0x00, end + opcodes.size(), 4);
    put(container, 0x04, text.size() + code.size(), 4);
    put(container, 0x08, end | 1 << 24, 4);
    put(container, 0x0C, dataOffset, 2);
    put(container, 0x10, codeOffset, 4);
    put(container, 0x14, end - 4, 4);
    put(container, 0x18, end, 4);
    put(container, 0x1C, code.size(), 4);
    container += std::string(3 * sizeof(SPLIT_CODE_PIECE), '\0');
    put(container, 0x20, text.size(), 4);
    put(container, 0x24, code.size(), 4);
    put(container, 0x28, (UINT64)SPLIT_CODE_PIECE_END << 24, 4);
    container += text + std::string("\x90\xB8\xC3", 3) + std::string("\x01\x02\x03\x04", 4) + opcodes;

    const UByteArray joined = toBytes(text + code);
    const UByteArray old = UByteArray(4, '\x11') + lzmaStream(toBytes(container));
    REQUIRE(unpackedOf(old, EFI_CUSTOMIZED_COMPRESSION, COMPRESSION_ALGORITHM_LZMA_SPLIT_CODE) == joined);
    CHECK(packLike(joined, COMPRESSION_ALGORITHM_LZMA_SPLIT_CODE, old).bytes == old);
    const UByteArray other = toBytes(text + std::string("\xB8\x01\x02\x03\x04\xC3\xC3", 7));
    const PackedData packed = packLike(other, COMPRESSION_ALGORITHM_LZMA_SPLIT_CODE, old + UByteArray(0x10, '\0'));
    REQUIRE(packed.bytes.size() == old.size() + 0x10);
    CHECK(packed.bytes.left(4) == old.left(4));
    CHECK(unpackedOf(packed.bytes, EFI_CUSTOMIZED_COMPRESSION, COMPRESSION_ALGORITHM_LZMA_SPLIT_CODE) == other);
}

// A stream of Zlib or GZip, by the number of bits for the window that deflateInit2 takes
static UByteArray deflateStream(const UByteArray & data, const int windowBits)
{
    z_stream stream = { };
    REQUIRE(deflateInit2(&stream, Z_BEST_COMPRESSION, Z_DEFLATED, windowBits, 8, Z_DEFAULT_STRATEGY) == Z_OK);
    std::vector<Bytef> bytes((size_t)data.size() + 0x100);
    UByteArray input = data;
    stream.next_in = reinterpret_cast<Bytef*>(input.data());
    stream.avail_in = (uInt)input.size();
    stream.next_out = &bytes[0];
    stream.avail_out = (uInt)bytes.size();
    REQUIRE(deflate(&stream, Z_FINISH) == Z_STREAM_END);
    const int size = (int)stream.total_out;
    deflateEnd(&stream);
    return UByteArray(reinterpret_cast<const char*>(&bytes[0]), size);
}

TEST_CASE("Data packed into the place of a Zlib stream fills it and can be unpacked")
{
    const UByteArray data = textOf(0x8000, 1);
    const UByteArray shorter = textOf(0x6000, 1);
    // The window states how much memory an unpacker needs
    const int windows[] = { 15, 10 };
    for (size_t i = 0; i < 2; i++) {
        const UByteArray old = deflateStream(data, windows[i]);
        CHECK(packLike(data, COMPRESSION_ALGORITHM_ZLIB, old).bytes == old);
        const PackedData packed = packLike(shorter, COMPRESSION_ALGORITHM_ZLIB, old);
        REQUIRE(packed.bytes.size() == old.size());
        CHECK(packed.bytes.left(2) == old.left(2));
        CHECK(packed.bytes.right(4) == deflateStream(shorter, windows[i]).right(4));
        UByteArray unpacked;
        REQUIRE(zlibDecompress(packed.bytes, unpacked) == U_SUCCESS);
        CHECK(unpacked == shorter);
        const PackedData noise = packLike(noiseOf(0x8000), COMPRESSION_ALGORITHM_ZLIB, old);
        CHECK((UINT32)noise.bytes.size() == (UINT32)old.size() + noise.missing);
        CHECK(noise.missing > 0x8000U - (UINT32)old.size());
    }
}

// Some firmware reads the size of the data from the last bytes of the section, so nothing may stand behind it
TEST_CASE("A GZip stream of any size ends at the end of the old one")
{
    const UByteArray data = textOf(0x2000, 1);
    const UByteArray packed = deflateStream(data, 15 + 16);
    for (int more = 0; more < 40; more++) {
        CAPTURE(more);
        // Bytes behind the old stream only make its place larger
        const UByteArray old = packed + UByteArray(more, '\0');
        const PackedData result = packLike(data, COMPRESSION_ALGORITHM_GZIP, old);
        REQUIRE(result.bytes.size() == old.size());
        CHECK(result.bytes.right(8) == packed.right(8));
        UByteArray unpacked;
        REQUIRE(gzipDecompress(result.bytes, unpacked) == U_SUCCESS);
        CHECK(unpacked == data);
    }
}

// The sizes that the codes of data have as zlib and as the tight packer make them, for the largest window
struct CodeSizes {
    int zlib;
    int tight;
};

static CodeSizes codeSizesOf(const UByteArray & data)
{
    PackingChoice choice;
    choice.isSizeStated = true;
    // No room at all, so everything is tried
    const PackedData packed =
        packLike(data, COMPRESSION_ALGORITHM_ZLIB, deflateStream(textOf(0x40, 9), 15), 0, choice);
    REQUIRE(packed.attempts.size() > 1);
    CodeSizes sizes = { INT32_MAX, (int)packed.attempts.back().size };
    for (size_t i = 0; i + 1 < packed.attempts.size(); i++)
        sizes.zlib = std::min(sizes.zlib, (int)packed.attempts[i].size);
    return sizes;
}

static UByteArray inflated(const UByteArray & stream, const UINT8 algorithm)
{
    UByteArray data;
    if (algorithm == COMPRESSION_ALGORITHM_GZIP)
        REQUIRE(gzipDecompress(stream, data) == U_SUCCESS);
    else
        REQUIRE(zlibDecompress(stream, data) == U_SUCCESS);
    return data;
}

TEST_CASE("Data that zlib leaves too long for the old Deflate stream is packed tighter")
{
    const UByteArray data = textOf(0x8000, 1);
    const CodeSizes sizes = codeSizesOf(data);
    REQUIRE(sizes.tight + 40 < sizes.zlib);
    const struct {
        UINT8 algorithm;
        int windowBits; // As deflateInit2 takes them
        int around;     // Bytes in front of the codes and behind them
        int trailer;
    } cases[] = { { COMPRESSION_ALGORITHM_ZLIB, 15, 6, 4 }, { COMPRESSION_ALGORITHM_GZIP, 15 + 16, 18, 8 } };
    for (size_t i = 0; i < 2; i++) {
        CAPTURE(i);
        const UINT8 algorithm = cases[i].algorithm;
        const UByteArray plain = deflateStream(data, cases[i].windowBits);
        // An old stream only says how much room there is, so its codes can be cut off
        const UByteArray exact = plain.left(sizes.tight + cases[i].around);
        const PackedData packed = packLike(data, algorithm, exact);
        CHECK(packed.missing == 0);
        REQUIRE(packed.bytes.size() == exact.size());
        CHECK(packed.bytes.left(cases[i].around - cases[i].trailer)
              == plain.left(cases[i].around - cases[i].trailer));
        CHECK(packed.bytes.right(cases[i].trailer) == plain.right(cases[i].trailer));
        CHECK(inflated(packed.bytes, algorithm) == data);
        CHECK(str(packed.attempts.back().settings).find("all cheapest ways compared") == 0);

        const PackedData tooLong = packLike(data, algorithm, exact.left(exact.size() - 1));
        CHECK(tooLong.missing == 1);
        CHECK(tooLong.bytes.size() == exact.size());

        // Some sizes are only filled up with empty blocks in front that aren't whole bytes
        for (int spare = 1; spare < 40; spare++) {
            CAPTURE(spare);
            const UByteArray old = plain.left(exact.size() + spare);
            const PackedData filled = packLike(data, algorithm, old);
            REQUIRE(filled.bytes.size() == old.size());
            CHECK(filled.missing == 0);
            CHECK(filled.bytes.right(cases[i].trailer) == plain.right(cases[i].trailer));
            CHECK(inflated(filled.bytes, algorithm) == data);
        }
    }
}

TEST_CASE("Data that is only stored leaves a gap of 3 bytes that nothing fills")
{
    static const int STORED_SIZE = 0x400 + 5; // One block with its header
    const UByteArray data = noiseOf(0x400);
    const UByteArray plain = deflateStream(data, 15);
    REQUIRE(plain.size() == 2 + STORED_SIZE + 4);
    for (int gap = 0; gap < 20; gap++) {
        CAPTURE(gap);
        const PackedData packed = packLike(data, COMPRESSION_ALGORITHM_ZLIB, plain + UByteArray(gap, '\0'));
        CHECK(packed.bytes.isEmpty() == (gap == 3));
        if (gap == 3)
            CHECK(str(packed.problem) == "no stream fills its place to the last byte");
        else
            CHECK(inflated(packed.bytes, COMPRESSION_ALGORITHM_ZLIB) == data);
    }
}

TEST_CASE("A stream whose size is stated is as long as its codes")
{
    const UByteArray data = textOf(0x8000, 1);
    const UByteArray shorter = textOf(0x6000, 1);
    const UByteArray old = deflateStream(data, 15);
    const CodeSizes sizes = codeSizesOf(shorter);
    PackingChoice choice;
    choice.isSizeStated = true;
    const PackedData packed = packLike(shorter, COMPRESSION_ALGORITHM_ZLIB, old, 0, choice);
    CHECK(packed.missing == 0);
    // What zlib makes fits, and nothing else is tried then
    CHECK(packed.attempts.size() == 1);
    CHECK(packed.bytes == deflateStream(shorter, 15));
    CHECK(packed.bytes.size() < old.size());

    // Between the tight stream and that of zlib only the first one fits
    const UByteArray small = old.left(sizes.tight + 6 + 1);
    const PackedData tight = packLike(shorter, COMPRESSION_ALGORITHM_ZLIB, small, 0, choice);
    CHECK(tight.missing == 0);
    CHECK(tight.bytes.size() == sizes.tight + 6);
    CHECK(inflated(tight.bytes, COMPRESSION_ALGORITHM_ZLIB) == shorter);

    // The shortest stream when none fits
    const PackedData larger = packLike(data, COMPRESSION_ALGORITHM_ZLIB, small, 0, choice);
    CHECK(larger.bytes.size() == codeSizesOf(data).tight + 6);
    CHECK(larger.missing == (UINT32)(larger.bytes.size() - small.size()));
    CHECK(inflated(larger.bytes, COMPRESSION_ALGORITHM_ZLIB) == data);
}

TEST_CASE("Data packed into the place of a GZip stream keeps its header with all fields")
{
    const UByteArray data = textOf(0x8000, 1);
    const UByteArray shorter = textOf(0x6000, 1);
    const UByteArray plain = deflateStream(data, 15 + 16);
    const std::string extra = std::string("\x05\x00", 2) + "extra";
    const std::string name = std::string("volume.fv") + '\0';
    const struct {
        UINT8 flags;
        std::string fields;
    } cases[] = {
        { 0, "" },
        { 0x08, name },
        { 0x04, extra },
        { 0x1C, extra + name + name },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        UByteArray header = plain.left(10) + toBytes(cases[i].fields);
        header[3] = (char)cases[i].flags;
        const UByteArray old = header + plain.mid(10);
        CHECK(packLike(data, COMPRESSION_ALGORITHM_GZIP, old).bytes == old);
        const PackedData packed = packLike(shorter, COMPRESSION_ALGORITHM_GZIP, old);
        REQUIRE(packed.bytes.size() == old.size());
        CHECK(packed.bytes.left(header.size()) == header);
        UByteArray unpacked;
        REQUIRE(gzipDecompress(packed.bytes, unpacked) == U_SUCCESS);
        CHECK(unpacked == shorter);
        // A header that goes on behind the end of the stream
        for (int size = 9; size < header.size(); size++) {
            const PackedData damaged = packLike(shorter, COMPRESSION_ALGORITHM_GZIP, header.left(size));
            CHECK(damaged.bytes.isEmpty());
            CHECK(damaged.missing == 0);
        }
    }
    // With a checksum of 2 bytes behind the header
    UByteArray header = plain.left(10);
    header[3] = 0x02;
    const uLong sum = crc32(0, reinterpret_cast<const Bytef*>(header.constData()), 10);
    const char sumBytes[] = { (char)(sum & 0xFF), (char)(sum >> 8 & 0xFF) };
    header += UByteArray(sumBytes, 2);
    const UByteArray old = header + plain.mid(10);
    CHECK(packLike(data, COMPRESSION_ALGORITHM_GZIP, old).bytes == old);
    CHECK(packLike(data, COMPRESSION_ALGORITHM_GZIP, header.left(11)).missing == 0);
}

static UByteArray brotliStream(const UByteArray & data, const int quality, const int windowBits)
{
    std::vector<uint8_t> stream(BrotliEncoderMaxCompressedSize((size_t)data.size()));
    size_t size = stream.size();
    REQUIRE(BrotliEncoderCompress(quality, windowBits, BROTLI_MODE_GENERIC, (size_t)data.size(),
                                  reinterpret_cast<const uint8_t*>(data.constData()), &size, stream.data())
            == BROTLI_TRUE);
    return UByteArray(reinterpret_cast<const char*>(stream.data()), (int)size);
}

static UByteArray unbrotli(const UByteArray & stream, UINT64* memory = NULL)
{
    UByteArray data;
    REQUIRE(brotliDecompress(stream, data, memory) == U_SUCCESS);
    return data;
}

TEST_CASE("Data packed into the place of a Brotli stream fills it and can be unpacked")
{
    const UByteArray data = textOf(0x4000, 1);
    const UByteArray changed = textOf(0x2000, 1) + textOf(0x2000, 2);
    for (int windowBits = BROTLI_MIN_WINDOW_BITS; windowBits <= BROTLI_MAX_WINDOW_BITS; windowBits++) {
        CAPTURE(windowBits);
        const UByteArray old = brotliStream(data, 9, windowBits);
        // Data that is as it was gets its old stream back
        CHECK(packLike(data, COMPRESSION_ALGORITHM_BROTLI, old).bytes == old);

        const UByteArray room = old + UByteArray(0x200, '\0');
        const PackedData packed = packLike(changed, COMPRESSION_ALGORITHM_BROTLI, room);
        CHECK(packed.missing == 0);
        REQUIRE(packed.bytes.size() == room.size());
        CHECK(unbrotli(packed.bytes) == changed);
        // The bits for the size of the window are at most the first seven
        CHECK((packed.bytes.at(0) & 0x01) == (old.at(0) & 0x01));
        if (old.at(0) & 0x01)
            CHECK((packed.bytes.at(0) & 0x7F) == (old.at(0) & 0x7F));
    }

    // A window of more than 24 bits isn't standard, so the largest standard one takes its place
    const UByteArray wide = brotliStream(data, 9, BROTLI_MAX_WINDOW_BITS + 1) + UByteArray(0x200, '\0');
    const PackedData packed = packLike(changed, COMPRESSION_ALGORITHM_BROTLI, wide);
    REQUIRE(packed.bytes.size() == wide.size());
    CHECK(unbrotli(packed.bytes) == changed);
    CHECK(packed.bytes.left(1) == brotliStream(data, 9, BROTLI_MAX_WINDOW_BITS).left(1));
}

TEST_CASE("Data that doesn't fit the way most Brotli streams are made is packed tighter")
{
    const UByteArray data = textOf(0x4000, 1);
    const UByteArray tight = brotliStream(data, BROTLI_MAX_QUALITY, 18);
    REQUIRE(tight.size() < brotliStream(data, 9, 18).size());
    CHECK(packLike(data, COMPRESSION_ALGORITHM_BROTLI, tight).bytes == tight);
    const PackedData packed = packLike(noiseOf(0x4000), COMPRESSION_ALGORITHM_BROTLI, tight);
    CHECK(unbrotli(packed.bytes) == noiseOf(0x4000));
    CHECK(packed.missing > 0x4000 - (UINT32)tight.size());
}

TEST_CASE("A Brotli stream that needs more memory than its section states says how much")
{
    // A short stream in the same room, whose unpacker needs little
    const UByteArray data = textOf(0x8000, 1);
    const UByteArray tight = brotliStream(data, BROTLI_MAX_QUALITY, 18);
    UINT64 needed = 0;
    CHECK(unbrotli(tight, &needed) == data);
    const UByteArray simple = brotliStream(UByteArray(0x100, 'a'), 9, 18);
    const UByteArray room = simple + UByteArray(tight.size() - simple.size(), '\0');
    UINT64 given = 0;
    (void)unbrotli(room, &given);
    REQUIRE(given < needed);

    // Two buffers of 10000h bytes come out of what the section states, and as much is left for other unpackers
    const UINT64 stated = needed + 0x30000;
    const UINT64 sizes[] = { 0, stated - 1, stated };
    for (size_t i = 0; i < sizeof(sizes) / sizeof(sizes[0]); i++) {
        CAPTURE(i);
        const PackedData packed = packLike(data, COMPRESSION_ALGORITHM_BROTLI, room, sizes[i]);
        CHECK(packed.bytes == tight);
        CHECK(packed.missing == 0);
        const UINT64 memory = sizes[i] == stated ? 0 : stated;
        CHECK(packed.memory == memory);
    }
    // What a section states is at least what its stream needs
    CHECK(packLike(data, COMPRESSION_ALGORITHM_BROTLI, tight, 1).memory == 0);
}

TEST_CASE("An LZ4 stream has the size it needs when that is stated, and is filled up otherwise")
{
    const UByteArray data = textOf(0x1000, 1);
    const UByteArray tight = lz4Compress(data);
    PackingChoice choice;
    choice.isSizeStated = true;
    static const int spares[] = { 0, 7, -7 };
    for (size_t i = 0; i < sizeof(spares) / sizeof(spares[0]); i++) {
        CAPTURE(spares[i]);
        const UByteArray old((size_t)(tight.size() + spares[i]), '\x04');
        const PackedData stated = packLike(data, COMPRESSION_ALGORITHM_LZ4, old, 0, choice);
        CHECK(stated.bytes == tight);
        CHECK(stated.missing == (UINT32)std::max(-spares[i], 0));
        CHECK(stated.attempts.size() == 1);
        const PackedData filled = packLike(data, COMPRESSION_ALGORITHM_LZ4, old);
        CHECK(filled.bytes == tight + UByteArray((size_t)std::max(spares[i], 0), '\0'));
    }
}

TEST_CASE("A Zstandard stream has the size it needs when that is stated, and a checksum if the old one had it")
{
    const UByteArray data = textOf(0x1000, 1);
    PackingChoice choice;
    choice.isSizeStated = true;
    for (int i = 0; i < 2; i++) {
        CAPTURE(i);
        const bool hasChecksum = i != 0;
        const UByteArray tight = zstdCompress(data, hasChecksum);
        const UByteArray old = zstdCompress(textOf(0x800, 2), hasChecksum);
        const PackedData packed = packLike(data, COMPRESSION_ALGORITHM_ZSTD, old, 0, choice);
        CHECK(packed.bytes == tight);
        CHECK(packed.missing == (UINT32)std::max((int)tight.size() - (int)old.size(), 0));
        CHECK(packed.attempts.size() == 1);
    }
    // Its unpacker takes nothing behind the end, so a stream that has to fill its place isn't built
    const UByteArray longer = zstdCompress(textOf(0x4000, 3), false);
    CHECK(packLike(data, COMPRESSION_ALGORITHM_ZSTD, longer).bytes.isEmpty());
}

TEST_CASE("What can't be packed gives nothing")
{
    const UByteArray data = textOf(0x100, 1);
    CHECK_FALSE(canPack(COMPRESSION_ALGORITHM_NONE));
    CHECK_FALSE(canPack(COMPRESSION_ALGORITHM_UNKNOWN));
    const PackedData unknown = packLike(data, COMPRESSION_ALGORITHM_UNKNOWN, data);
    CHECK(unknown.bytes.isEmpty());
    CHECK(unknown.missing == 0);
    // An old stream that isn't one, or no data
    const UINT8 formats[] = {
        COMPRESSION_ALGORITHM_EFI11,   COMPRESSION_ALGORITHM_TIANO,
        COMPRESSION_ALGORITHM_LZMA,    COMPRESSION_ALGORITHM_LZMA_INTEL_LEGACY,
        COMPRESSION_ALGORITHM_LZMAF86, COMPRESSION_ALGORITHM_LZMA_SPLIT_CODE,
        COMPRESSION_ALGORITHM_GZIP,    COMPRESSION_ALGORITHM_ZLIB,
        COMPRESSION_ALGORITHM_BROTLI,  COMPRESSION_ALGORITHM_LZ4,
        COMPRESSION_ALGORITHM_ZSTD,
    };
    for (size_t i = 0; i < sizeof(formats) / sizeof(formats[0]); i++) {
        CHECK(canPack(formats[i]));
        CHECK(packLike(data, formats[i], UByteArray()).bytes.isEmpty());
        CHECK(packLike(data, formats[i], UByteArray(5, '\xFF')).bytes.isEmpty());
        CHECK(packLike(UByteArray(), formats[i], lzmaStream(data)).bytes.isEmpty());
    }
    CHECK(packLike(data, COMPRESSION_ALGORITHM_LZMA, UByteArray(0x200, '\xFF')).bytes.isEmpty());
}

TEST_SUITE_END();

}
