/* dell_signature_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the signature in front of Dell's tables.
 */

#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffsparser.h"
#include "../../parserinvariants.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "dell_signature.h"

namespace {

TEST_SUITE_BEGIN("dell_signature");

TEST_CASE("The signature in front of Dell's tables covers the rest of them")
{
    const std::string signature = bytesOfHex(
        "8D4F576F5F4BBE836540EBD2B94C60F95BE8C231C026A4009BC832B120FF96CD8035D5CAF2F9CE39041B2938E4264D38"
        "6EFF67BBB768FD46F65ABC40ED709A6B");
    const std::string key = bytesOfHex(ecdsaTestKey);
    const UINT8* const testKey = reinterpret_cast<const UINT8*>(key.data());
    const std::string valid = signature + dellHashTable("").substr(DELL_SIGNATURE_SIZE);
    CHECK(isDellSignatureValid(toBytes(valid), testKey));
    CHECK_FALSE(isDellSignatureValid(toBytes(valid), dellPublicKey));
    CHECK_FALSE(isDellSignatureValid(toBytes(valid.substr(0, valid.size() - 1)), testKey));
    CHECK_FALSE(isDellSignatureValid(toBytes(signature.substr(1)), testKey));
    const size_t changed[] = { 0x00, 0x3F, 0x40, 0x103F };
    for (size_t i = 0; i < sizeof(changed) / sizeof(changed[0]); i++) {
        CAPTURE(i);
        std::string bytes = valid;
        bytes[changed[i]] ^= 1;
        CHECK_FALSE(isDellSignatureValid(toBytes(bytes), testKey));
    }
}

TEST_SUITE_END();

}
