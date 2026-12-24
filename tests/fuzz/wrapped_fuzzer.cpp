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
 */

#include "fuzz_common.h"

#include "../../common/compression/deflate_tight.h"
#include "../../common/compression/intel_split_code.h"
#include "../../common/formats/uefi/uefi_pkcs7.h"
#include "../../common/third-party/zlib/zlib.h"

#if defined(FUZZ_TARGET_DEFLATE)
static void stopWith(const char* const text)
{
    fprintf(stderr, "PACKER FAILED: %s\n", text);
    abort();
}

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
    (void)verifyPkcs7Signature(signature, FuzzImage::pkcs7SignedText() + UByteArray("\x01\0\0\0\0\0\0\0", 8));
    (void)verifyPkcs7SignatureOfContent(signature);
#elif defined(FUZZ_TARGET_DEFLATE)
    if (size < 2 || size > 64 * 1024 + 1)
        return 0;
    packAndUnpack(data, size);
#else
#error "Define one of FUZZ_TARGET_NVRAM, _ME, _FIT, _AMD, _SPLITCODE, _PKCS7 and _DEFLATE"
#endif
    return 0;
}
