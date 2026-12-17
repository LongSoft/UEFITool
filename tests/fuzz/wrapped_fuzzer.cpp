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
 */

#include "fuzz_common.h"

#include "../../common/compression/intel_split_code.h"
#include "../../common/formats/uefi/uefi_pkcs7.h"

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
#else
#error "Define one of FUZZ_TARGET_NVRAM, _ME, _FIT, _AMD, _SPLITCODE and _PKCS7"
#endif
    return 0;
}
