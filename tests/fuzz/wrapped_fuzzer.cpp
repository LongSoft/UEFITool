/* wrapped_fuzzer.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 libFuzzer targets that wrap the input into an image where one parser finds it (FUZZ_TARGET_NVRAM, _ME, _FIT
 or _AMD), then run the same checks as treecheck_fuzzer.cpp on the whole image.

 FUZZ_TARGET_SPLITCODE gives its input, a container of Intel's split code, to the joiner. Packing it with LZMA on
 every run would spend the runs in the LZMA encoder, so it packs it into an image only when the image is to be
 saved (UEFITOOL_FUZZ_IMAGE), and then parses and checks that image as the others do.

 FUZZ_TARGET_PKCS7 verifies its input as a PKCS#7 signature of a fixed text, and as one that holds the data it
 signs. It puts it into an FMP capsule only when the image is to be saved, as the split-code target does.

 FUZZ_TARGET_DEFLATE packs its input as tight Deflate codes and unpacks them with zlib. There is no image.

 FUZZ_TARGET_LZ4 packs its input into an LZ4 frame and unpacks that one. There is no image either.
 FUZZ_TARGET_ZSTD does the same with Zstandard, or unpacks its input.

 FUZZ_TARGET_JPEG gives its input to the reader of JPEG pictures, which only the window has. There is no image.
 FUZZ_TARGET_PICTURES gives it to those of GIF, PCX, TGA and WebP pictures, one after the other.
 */

#include <algorithm>
#include <random>

#include "fuzz_common.h"

#include "../../UEFITool/gifreader.h"
#include "../../UEFITool/jpegreader.h"
#include "../../UEFITool/pcxreader.h"
#include "../../UEFITool/tgareader.h"
#include "../../UEFITool/webpreader.h"
#include "../../common/compression/deflate_tight.h"
#include "../../common/compression/intel_split_code.h"
#include "../../common/compression/lz4.h"
#include "../../common/compression/lz4_pack.h"
#include "../../common/compression/zstandard.h"
#include "../../common/compression/zstandard_pack.h"
#include "../../common/formats/uefi/uefi_pkcs7.h"
#include "../../common/parsercontext.h"
#include "../../common/third-party/zlib/zlib.h"

#if defined(FUZZ_TARGET_JPEG) || defined(FUZZ_TARGET_PICTURES)
#define FUZZ_TARGET_READS_PIXELS
#endif

#if defined(FUZZ_TARGET_DEFLATE)                                                                                  \
    || defined(FUZZ_TARGET_LZ4)                                                                                   \
    || defined(FUZZ_TARGET_ZSTD)                                                                                  \
    || defined(FUZZ_TARGET_READS_PIXELS)
static void stopWith(const char* const text)
{
    fprintf(stderr, "CHECK FAILED: %s\n", text);
    abort();
}
#endif

#if defined(FUZZ_TARGET_READS_PIXELS)

static void checkReader(USTATUS (*const read)(const UByteArray &, PicturePixels &), const UByteArray & picture)
{
    PicturePixels pixels;
    const USTATUS status = read(picture, pixels);
    if (pixels.colors.size() != (size_t)pixels.width * pixels.height * PICTURE_BYTES_PER_PIXEL)
        stopWith("the picture has pixels without colors, or colors without pixels");
    if ((status == U_SUCCESS) == pixels.colors.empty())
        stopWith("the result of the reader doesn't fit the pixels");
}

#endif

#if defined(FUZZ_TARGET_DEFLATE)

// Stops when zlib doesn't get the data back from all of the codes
static void checkCodes(const UByteArray & codes, const UByteArray & original, const int windowBits)
{
    std::vector<Bytef> unpacked((size_t)original.size() + 1);
    z_stream stream = { };
    if (inflateInit2(&stream, -windowBits) != Z_OK)
        return;
    stream.next_in = reinterpret_cast<z_const Bytef*>(const_cast<char*>(codes.constData()));
    stream.avail_in = (uInt)codes.size();
    stream.next_out = unpacked.data();
    stream.avail_out = (uInt)unpacked.size();
    const int result = inflate(&stream, Z_FINISH);
    const uInt restOfCodes = stream.avail_in;
    const size_t size = (size_t)stream.total_out;
    inflateEnd(&stream);
    if (result != Z_STREAM_END || restOfCodes != 0)
        stopWith("the codes have no end, or one in front of their last byte");
    if (UByteArray(reinterpret_cast<const char*>(unpacked.data()), (int32_t)size) != original)
        stopWith("the codes give other data");
}

// The first byte picks the window, the empty blocks in front, and the spare length
static void packAndUnpack(const unsigned char* const data, const size_t size)
{
    static const size_t STORED_BLOCK_SIZE = 65535;
    static const size_t STORED_BLOCK_HEADER_SIZE = 5;
    static const size_t EMPTY_BLOCK_BITS = 10;
    static const size_t SPARE_BITS = 3;
    const int windowBits = 9 + (data[0] & 7) % 7;
    const int emptyBlocks = (data[0] >> 3) & 15;
    const bool hasSpareLength = (data[0] & 0x80) != 0;
    const UByteArray original(reinterpret_cast<const char*>(data) + 1, (int32_t)size - 1);
    const UByteArray codes = TightDeflate(original, windowBits).codes(emptyBlocks, hasSpareLength);
    if (codes.isEmpty())
        stopWith("there are no codes");
    checkCodes(codes, original, windowBits);
    const size_t storedSize = size - 1 + ((size - 1) / STORED_BLOCK_SIZE + 1) * STORED_BLOCK_HEADER_SIZE;
    const size_t addedBits = (size_t)emptyBlocks * EMPTY_BLOCK_BITS + SPARE_BITS;
    if ((size_t)codes.size() > storedSize + addedBits / 8 + 1)
        stopWith("the codes are longer than stored blocks");
}
#elif defined(FUZZ_TARGET_LZ4)
// The number that a length goes on with behind the token
static size_t restOfLength(const UByteArray & block, int & offset)
{
    size_t length = 0;
    UINT8 more = LZ4_BYTE_GOES_ON;
    while (more == LZ4_BYTE_GOES_ON) {
        more = (UINT8)block.at(offset);
        offset++;
        length += more;
    }
    return length;
}

// Unpackers copy so many bytes at a time that they need text at the end of a block. The block unpacks, so all
// that is read here is there
static void checkEnd(const UByteArray & block)
{
    static const size_t LAST_TEXT = 5;
    static const size_t LAST_MATCH = 12;
    size_t match = 0; // In front of the text
    for (int offset = 0; offset < block.size();) {
        const UINT8 token = (UINT8)block.at(offset);
        offset++;
        size_t text = token >> 4;
        if (text == LZ4_LENGTH_GOES_ON)
            text += restOfLength(block, offset);
        offset += (int)text;
        if (offset >= block.size()) {
            if (match != 0 && (text < LAST_TEXT || match + text < LAST_MATCH))
                stopWith("the last match is too near to the end of the block");
            return;
        }
        offset += (int)sizeof(UINT16);
        match = (token & LZ4_LENGTH_MASK) + LZ4_MIN_MATCH;
        if (match == LZ4_LENGTH_GOES_ON + LZ4_MIN_MATCH)
            match += restOfLength(block, offset);
    }
}

// The first byte says how often the rest of the input is repeated, and whether the first copy lies about as far in
// front of the others as a match can reach
static void packAndUnpack(const unsigned char* const data, const size_t size)
{
    static const UINT8 REPETITIONS_MASK = 0x07;
    static const UINT8 IS_FAR = 0x80;
    static const int FAR_SHIFT = 4;
    static const size_t NEAREST_FAR_COPY = 0xFFFF - 4;
    const UByteArray part(reinterpret_cast<const char*>(data) + 1, (int32_t)size - 1);
    UByteArray original = part;
    if ((data[0] & IS_FAR) != 0) {
        const size_t distance = NEAREST_FAR_COPY + (data[0] >> FAR_SHIFT & REPETITIONS_MASK);
        std::minstd_rand random;
        while ((size_t)original.size() < distance)
            original += (char)(UINT8)random();
    }
    for (int i = 0; i < (data[0] & REPETITIONS_MASK); i++)
        original += part;
    const UByteArray frame = lz4Compress(original);
    UByteArray unpacked;
    if (!lz4Decompress(frame, (UINT32)original.size(), unpacked))
        stopWith("the frame doesn't unpack");
    if (unpacked != original)
        stopWith("the frame gives other data");
    // The data aren't larger than one block
    LE_UINT32 field = { };
    const int start = (int)(sizeof(LZ4_FRAME_HEADER) + sizeof(field));
    if (frame.size() > original.size() + start + (int)sizeof(field))
        stopWith("the frame is longer than a stored block");
    if (!ByteReader(frame).read(sizeof(LZ4_FRAME_HEADER), field) || (field & LZ4_BLOCK_STORED) != 0)
        return;
    checkEnd(frame.mid(start, (int)field));
}
#endif

#if defined(FUZZ_TARGET_ZSTD)

// The most that a stream of the fuzzer may claim, so that it doesn't spend its time on clearing memory
static const UINT64 MOST_UNPACKED = 0x100000;

static void unpackStream(const UByteArray & stream)
{
    (void)zstdHasChecksum(stream);
    const UINT64 limit = zstdSizeLimit(stream);
    UByteArray unpacked;
    if (!zstdDecompress(stream, (UINT32)std::min(limit, MOST_UNPACKED), unpacked))
        return;
    if ((UINT64)unpacked.size() > limit)
        stopWith("the stream unpacks to more than its headers tell");
}

// The first byte says whether the rest is a stream or data to pack, how often the data are repeated, and whether
// they get a checksum
static void unpackOrPack(const unsigned char* const data, const size_t size)
{
    static const UINT8 IS_STREAM = 0x80;
    static const UINT8 HAS_CHECKSUM = 0x40;
    static const UINT8 REPETITIONS_MASK = 0x07;
    const UByteArray part(reinterpret_cast<const char*>(data) + 1, (int32_t)size - 1);
    if ((data[0] & IS_STREAM) != 0) {
        unpackStream(part);
        return;
    }
    UByteArray original = part;
    for (int i = 0; i < (data[0] & REPETITIONS_MASK); i++)
        original += part;
    const bool hasChecksum = (data[0] & HAS_CHECKSUM) != 0;
    const UByteArray stream = zstdCompress(original, hasChecksum);
    UByteArray unpacked;
    if (!zstdDecompress(stream, (UINT32)original.size(), unpacked))
        stopWith("the frame doesn't unpack");
    if (unpacked != original)
        stopWith("the frame gives other data");
    if (zstdHasChecksum(stream) != hasChecksum || zstdSizeLimit(stream) != (UINT64)original.size())
        stopWith("the header of the frame is wrong");
}
#endif

extern "C" int LLVMFuzzerTestOneInput(const unsigned char* data, size_t size)
{
#if defined(FUZZ_TARGET_NVRAM)
    // The first byte picks the container: an NVRAM volume body or an NVAR store file body
    if (size < 1 || size > 4 * 1024 * 1024)
        return 0;
    const UByteArray body(reinterpret_cast<const char*>(data) + 1, (int32_t)size - 1);
    parseAndCheck(data[0] & 1 ? FuzzImage::nvarStoreVolume(body) : FuzzImage::nvramVolume(body));
#elif defined(FUZZ_TARGET_ME)
    if (size > 16 * 1024 * 1024)
        return 0;
    parseAndCheck(FuzzImage::meImage(UByteArray(reinterpret_cast<const char*>(data), (int32_t)size)));
#elif defined(FUZZ_TARGET_FIT)
    if (size < 2 * sizeof(INTEL_FIT_ENTRY) || size > FuzzImage::FIT_INPUT_MAX_SIZE)
        return 0;
    parseAndCheck(FuzzImage::fitVolume(UByteArray(reinterpret_cast<const char*>(data), (int32_t)size)));
#elif defined(FUZZ_TARGET_AMD)
    if (size < sizeof(AMD_EMBEDDED_FIRMWARE) || size > FuzzImage::AMD_INPUT_MAX_SIZE)
        return 0;
    parseAndCheck(FuzzImage::amdImage(UByteArray(reinterpret_cast<const char*>(data), (int32_t)size)));
#elif defined(FUZZ_TARGET_SPLITCODE)
    if (size > FuzzImage::SPLIT_CODE_INPUT_MAX_SIZE)
        return 0;
    const UByteArray container(reinterpret_cast<const char*>(data), (int32_t)size);
    if (getenv("UEFITOOL_FUZZ_IMAGE")) {
        parseAndCheck(FuzzImage::splitCodeVolume(container));
        return 0;
    }
    UByteArray joined;
    (void)joinSplitCode(container, joined);
#elif defined(FUZZ_TARGET_PKCS7)
    if (size > FuzzImage::PKCS7_INPUT_MAX_SIZE)
        return 0;
    const UByteArray signature(reinterpret_cast<const char*>(data), (int32_t)size);
    if (getenv("UEFITOOL_FUZZ_IMAGE")) {
        parseAndCheck(FuzzImage::fmpCapsule(signature));
        return 0;
    }
    TreeModel model;
    ParserContext context(&model);
    const UByteArray signedData = FuzzImage::pkcs7SignedText() + UByteArray("\x01\0\0\0\0\0\0\0", 8);
    (void)verifyPkcs7Signature(context, signature, signedData);
    (void)verifyPkcs7SignatureOfContent(context, signature);
#elif defined(FUZZ_TARGET_DEFLATE)
    if (size < 2 || size > 64 * 1024 + 1)
        return 0;
    packAndUnpack(data, size);
#elif defined(FUZZ_TARGET_LZ4)
    if (size < 2 || size > 8 * 1024 + 1)
        return 0;
    packAndUnpack(data, size);
#elif defined(FUZZ_TARGET_ZSTD)
    if (size < 2 || size > 8 * 1024 + 1)
        return 0;
    unpackOrPack(data, size);
#elif defined(FUZZ_TARGET_JPEG)
    if (size > 64 * 1024)
        return 0;
    checkReader(readJpegPixels, UByteArray(reinterpret_cast<const char*>(data), (int32_t)size));
#elif defined(FUZZ_TARGET_PICTURES)
    if (size > 64 * 1024)
        return 0;
    const UByteArray picture(reinterpret_cast<const char*>(data), (int32_t)size);
    checkReader(readGifPixels, picture);
    checkReader(readPcxPixels, picture);
    checkReader(readTgaPixels, picture);
    checkReader(readWebpPixels, picture);
#else
#error                                                                                                            \
    "Define one of FUZZ_TARGET_NVRAM, _ME, _FIT, _AMD, _SPLITCODE, _PKCS7, _DEFLATE, _LZ4, _ZSTD, _JPEG, _PICTURES"
#endif
    return 0;
}
