/* tiano_tests.cpp

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/


#include <algorithm>
#include <random>

#include "../../tests/unit/unit_tests.h"
#include "tiano.h"

namespace {

static const UINT8 FORMATS[] = { COMPRESSION_ALGORITHM_EFI11, COMPRESSION_ALGORITHM_TIANO };

static UByteArray bytesOf(const std::string & data)
{
    return UByteArray(data.data(), (int)data.size());
}

// Data that packs like code: pieces of what came before, at any distance, between bytes of their own
static std::string codeLike(size_t size, UINT32 seed)
{
    std::mt19937 random(seed);
    std::string data;
    while (data.size() < size) {
        const UINT32 choice = random() % 4;
        if (choice == 0 || data.empty()) {
            data += (char)(random() % 64);
            continue;
        }
        const size_t longest = choice == 1 ? 300 : 12;
        const size_t length = 1 + random() % longest;
        const size_t from = data.size() - 1 - random() % std::min(data.size(), (size_t)1 << (choice * 6));
        for (size_t i = 0; i < length; i++)
            data += data[from + i];
    }
    data.resize(size);
    return data;
}

// Packs the data, unpacks them, and checks that they and the format are found again
static void checkRoundTrip(const std::string & data, UINT8 algorithm)
{
    const UByteArray stream = tianoCompress(bytesOf(data), algorithm);
    TianoData unpacked;
    REQUIRE(tianoDecompress(stream, unpacked));
    CHECK(unpacked.algorithm == algorithm);
    CHECK((unpacked.damage == NULL));
    CHECK((std::string(unpacked.data.constData(), (size_t)unpacked.data.size()) == data));
}

// Writes the fields of a stream by hand
class StreamWriter {
public:
    void write(UINT32 value, UINT32 count)
    {
        for (UINT32 bit = count; bit > 0; bit--)
            bits += (value >> (bit - 1)) & 1 ? '1' : '0';
    }
    UByteArray stream(UINT32 unpackedSize) const
    {
        std::string packed;
        std::string filled = bits + std::string((8 - bits.size() % 8) % 8, '0');
        for (size_t i = 0; i < filled.size(); i += 8)
            packed += (char)std::stoi(filled.substr(i, 8), NULL, 2);
        packed += '\0';
        const TIANO_STREAM_HEADER header = { (UINT32)packed.size(), unpackedSize };
        const std::string all(reinterpret_cast<const char*>(&header), sizeof(header));
        return bytesOf(all + packed);
    }
    // A block in which every byte and length is this symbol, and every distance this one
    void blockOfOneSymbol(UINT32 size, UINT32 symbol, UINT32 distance, UINT32 distanceBits)
    {
        write(size, 16);
        write(0, 10);
        write(0, 9);
        write(symbol, 9);
        write(0, distanceBits);
        write(distance, distanceBits);
    }

private:
    std::string bits;
};

static std::string damageOf(const UByteArray & stream, int size)
{
    TianoData unpacked;
    if (!tianoDecompress(stream, unpacked))
        return "nothing unpacked";
    CHECK(unpacked.data.size() == size);
    return unpacked.damage ? unpacked.damage : "";
}

TEST_CASE("Packed data unpack to the same data, and to the format they were packed in")
{
    for (size_t format = 0; format < 2; format++) {
        CAPTURE(format);
        checkRoundTrip("the same text, the same text, the same text, and then something else", FORMATS[format]);
        // Around the sizes of a block, of the window and of what one step of the window adds
        const size_t sizes[] = { 100, 255, 256, 257, 8191, 8192, 8193, 16384, 16640, 40000, 530000, 1100000 };
        for (size_t i = 0; i < sizeof(sizes) / sizeof(sizes[0]); i++) {
            CAPTURE(sizes[i]);
            checkRoundTrip(codeLike(sizes[i], (UINT32)i + 1), FORMATS[format]);
        }
    }
}

TEST_CASE("Data without any repetition and data that are all the same survive packing")
{
    for (size_t format = 0; format < 2; format++) {
        CAPTURE(format);
        std::mt19937 random(7);
        std::string noise;
        for (int i = 0; i < 50000; i++)
            noise += (char)random();
        checkRoundTrip(noise, FORMATS[format]);
        // Each byte at a different distance from its last use, so that the code gets deeper than its limit
        std::string skewed;
        for (int byte = 0; byte < 24; byte++)
            skewed += std::string((size_t)1 << std::min(byte, 12), (char)byte);
        std::shuffle(skewed.begin(), skewed.end(), random);
        checkRoundTrip(skewed, FORMATS[format]);
        checkRoundTrip(std::string(70000, '\xFF'), FORMATS[format]);
    }
}

TEST_CASE("A repetition is found at the far end of each window")
{
    std::mt19937 random(3);
    std::string block;
    for (int i = 0; i < 300000; i++)
        block += (char)random();
    // EFI 1.1 reaches 8 KB back, Tiano 512 KB
    const std::string near = block.substr(0, 8000) + block.substr(0, 8000);
    CHECK(tianoCompress(bytesOf(near), COMPRESSION_ALGORITHM_EFI11).size() < 8600);
    checkRoundTrip(near, COMPRESSION_ALGORITHM_EFI11);
    CHECK(tianoCompress(bytesOf(block + block), COMPRESSION_ALGORITHM_TIANO).size() < 310000);
    checkRoundTrip(block + block, COMPRESSION_ALGORITHM_TIANO);
    CHECK(tianoCompress(bytesOf(block + block), COMPRESSION_ALGORITHM_EFI11).size() > 600000);
    checkRoundTrip(block + block, COMPRESSION_ALGORITHM_EFI11);
}

TEST_CASE("Other streams of an image tell the format of a short one that fits both")
{
    const char* const texts[] = { "cbcbacaa", "facdefba", "daecfecc", "fcdaebdc" };
    for (size_t i = 0; i < sizeof(texts) / sizeof(texts[0]); i++) {
        for (size_t format = 0; format < 2; format++) {
            CAPTURE(i);
            CAPTURE(format);
            const UByteArray stream = tianoCompress(ba(texts[i]), FORMATS[format]);
            TianoData unpacked;
            REQUIRE(tianoDecompress(stream, unpacked, FORMATS[1 - format]));
            CHECK(unpacked.algorithm == FORMATS[1 - format]);
            CHECK(unpacked.isAmbiguous);
            REQUIRE(tianoDecompress(stream, unpacked, FORMATS[format]));
            CHECK(unpacked.algorithm == FORMATS[format]);
            CHECK((unpacked.data == ba(texts[i])));
            CHECK(unpacked.isAmbiguous);
            // Without any others, packing the data again tells it
            REQUIRE(tianoDecompress(stream, unpacked));
            CHECK(unpacked.algorithm == FORMATS[format]);
        }
    }
}

TEST_CASE("A stream is ambiguous only when both formats fit and give different data")
{
    for (size_t format = 0; format < 2; format++) {
        CAPTURE(format);
        TianoData unpacked;
        REQUIRE(tianoDecompress(tianoCompress(ba("a"), FORMATS[format]), unpacked));
        CHECK((unpacked.data == ba("a")));
        CHECK_FALSE(unpacked.isAmbiguous);

        // With other data behind it, neither format ends like a packed stream
        const UByteArray data = bytesOf(codeLike(5000, 11));
        UByteArray stream = tianoCompress(data, FORMATS[format]) + UByteArray(0x10, 'x');
        const UINT32 packedSize = (UINT32)stream.size() - 8;
        for (int i = 0; i < 4; i++)
            stream[i] = (char)(packedSize >> (8 * i));
        REQUIRE(tianoDecompress(stream, unpacked));
        CHECK((unpacked.data == data));
        CHECK_FALSE(unpacked.isAmbiguous);
    }
}

// A stream that fills a larger place than it needs has zeros behind it
TEST_CASE("A short stream with zeros behind it is taken for its own format")
{
    const char* const texts[] = { "cbadbaad", "babbbdad", "dbbebcfd" };
    for (size_t i = 0; i < sizeof(texts) / sizeof(texts[0]); i++) {
        for (size_t format = 0; format < 2; format++) {
            for (int zeros = 0; zeros < 20; zeros++) {
                CAPTURE(i);
                CAPTURE(format);
                CAPTURE(zeros);
                UByteArray stream = tianoCompress(ba(texts[i]), FORMATS[format]) + UByteArray(zeros, '\0');
                stream[0] = (char)(stream.size() - 8);
                TianoData unpacked;
                REQUIRE(tianoDecompress(stream, unpacked));
                CHECK(unpacked.algorithm == FORMATS[format]);
                CHECK((unpacked.data == ba(texts[i])));
            }
        }
    }
}

TEST_CASE("A stream that fits only one format has it, whatever the others of the image have")
{
    for (size_t format = 0; format < 2; format++) {
        const std::string data = codeLike(5000, 11);
        TianoData unpacked;
        REQUIRE(tianoDecompress(tianoCompress(bytesOf(data), FORMATS[format]), unpacked, FORMATS[1 - format]));
        CHECK(unpacked.algorithm == FORMATS[format]);
        CHECK((unpacked.data == bytesOf(data)));
        CHECK_FALSE(unpacked.isAmbiguous);
    }
}

TEST_CASE("No data pack to a stream without codes")
{
    const UByteArray stream = tianoCompress(UByteArray(), COMPRESSION_ALGORITHM_TIANO);
    TianoData unpacked;
    REQUIRE(tianoDecompress(stream, unpacked));
    CHECK(unpacked.data.isEmpty());
    CHECK((unpacked.damage == NULL));
}

TEST_CASE("A stream that ends too early or holds no codes doesn't unpack")
{
    TianoData unpacked;
    CHECK_FALSE(tianoDecompress(UByteArray(), unpacked));
    CHECK_FALSE(tianoDecompress(UByteArray(7, '\0'), unpacked));
    // The header says there is more than there is
    const UByteArray stream = tianoCompress(ba("text text text text"), COMPRESSION_ALGORITHM_TIANO);
    CHECK_FALSE(tianoDecompress(stream.left(stream.size() - 1), unpacked));
    // Codes of zeros only are an empty block
    StreamWriter empty;
    empty.write(0, 32);
    empty.write(0, 32);
    empty.write(0, 32);
    CHECK_FALSE(tianoDecompress(empty.stream(10), unpacked));
}

TEST_CASE("Damage keeps what was unpacked before it")
{
    StreamWriter longMatch;
    longMatch.blockOfOneSymbol(1, 'x', 0, 5);
    // Copies 256 bytes from one byte back
    longMatch.blockOfOneSymbol(1, 509, 0, 5);
    CHECK(damageOf(longMatch.stream(257), 257) == "");
    CHECK(damageOf(longMatch.stream(200), 200) == "a match goes on past the end of the data");

    StreamWriter earlyMatch;
    earlyMatch.blockOfOneSymbol(4, 'x', 0, 5);
    // A distance of 4 to 7 bytes between, where only 4 bytes are there
    earlyMatch.blockOfOneSymbol(1, 256, 3, 5);
    CHECK(damageOf(earlyMatch.stream(7), 4) == "a match begins before the data");

    StreamWriter longBlock;
    longBlock.blockOfOneSymbol(9, 'x', 0, 5);
    CHECK(damageOf(longBlock.stream(9), 9) == "");
    CHECK(damageOf(longBlock.stream(8), 8) == "a block goes on past the end of the data");

    StreamWriter noBlock;
    noBlock.blockOfOneSymbol(9, 'x', 0, 5);
    noBlock.write(0, 32);
    CHECK(damageOf(noBlock.stream(12), 9) == "a block is empty");
}

TEST_CASE("A flipped bit never makes unpacking read or write out of bounds")
{
    for (size_t format = 0; format < 2; format++) {
        const std::string data = codeLike(3000, 5);
        const UByteArray stream = tianoCompress(bytesOf(data), FORMATS[format]);
        for (int bit = 0; bit < (stream.size() - 8) * 8; bit++) {
            UByteArray flipped = stream;
            flipped.data()[8 + bit / 8] ^= (char)(1 << (bit % 8));
            TianoData unpacked;
            if (tianoDecompress(flipped, unpacked))
                CHECK(unpacked.data.size() <= (int)data.size());
        }
    }
}

}
