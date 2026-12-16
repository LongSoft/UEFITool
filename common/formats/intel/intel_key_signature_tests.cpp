/* intel_key_signature_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of reading the public key and the signature at the end of a manifest.
 */

#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "intel_key_signature.h"

namespace {

TEST_SUITE_BEGIN("intel_key_signature");

// A key signature of numbers of 4 bytes, behind two other bytes
static std::string keySignatureBytes(const UINT16 algorithm)
{
    const bool isEcc = algorithm == INTEL_BOOT_GUARD_KEY_ALGORITHM_ECC;
    std::string header(6, '\x10');
    put(header, 1, algorithm, 2);
    put(header, 4, 32, 2);
    std::string signatureHeader(7, '\x10');
    put(signatureHeader, 3, 32, 2);
    if (isEcc)
        return "xx" + header + std::string(8, 'k') + signatureHeader + std::string(8, 's');
    return "xx" + header + std::string(4, '\x03') + std::string(4, 'k') + signatureHeader + std::string(4, 's');
}

TEST_CASE("A key signature holds an RSA key with its exponent, or an ECC key of two numbers")
{
    const UINT16 algorithms[] = { INTEL_BOOT_GUARD_KEY_ALGORITHM_RSA, INTEL_BOOT_GUARD_KEY_ALGORITHM_ECC };
    for (size_t i = 0; i < 2; i++) {
        CAPTURE(i);
        const UByteArray bytes = toBytes(keySignatureBytes(algorithms[i]) + "behind");
        IntelKeySignature keySignature;
        REQUIRE(readIntelKeySignature(ByteReader(bytes), 2, keySignature));
        const UINT32 exponent = i == 0 ? 0x03030303 : 0;
        const size_t size = i == 0 ? 4 : 8;
        CHECK(keySignature.exponent == exponent);
        CHECK(std::string(keySignature.key.begin(), keySignature.key.end()) == std::string(size, 'k'));
        CHECK(std::string(keySignature.signature.begin(), keySignature.signature.end()) == std::string(size, 's'));
        CHECK(intelKeySignatureEnd(ByteReader(bytes), 2) == (UINT64)bytes.size() - 6);
    }
}

TEST_CASE("Data with another version, algorithm or size, or without its end, is no key signature")
{
    const std::string bytes = keySignatureBytes(INTEL_BOOT_GUARD_KEY_ALGORITHM_RSA);
    const size_t signatureHeader = 2 + 6 + 4 + 4;
    const size_t places[] = { 2, 3, 5, 6, signatureHeader + 2, signatureHeader + 3 };
    for (size_t i = 0; i < sizeof(places) / sizeof(places[0]); i++) {
        CAPTURE(places[i]);
        std::string changed = bytes;
        changed[places[i]]++;
        const UByteArray data = toBytes(changed + std::string(0x10, 's'));
        CHECK(intelKeySignatureEnd(ByteReader(data), 2) == 0);
    }
    const UByteArray cut = toBytes(bytes.substr(0, bytes.size() - 1));
    CHECK(intelKeySignatureEnd(ByteReader(cut), 2) == 0);
}

TEST_SUITE_END();

}
