/* treecheck_fuzzer.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 libFuzzer target: parses the input and aborts on the first violation of the invariants from
 common/parserinvariants.h, so libFuzzer saves every input that makes a parser break them.
 It then builds the text report too, the code UEFIExtract runs on the same tree.
 */

#include "fuzz_common.h"

extern "C" int LLVMFuzzerTestOneInput(const unsigned char* data, size_t size)
{
    // Smaller inputs hold no structure the parsers look for, and larger ones only slow the fuzzer down
    if (size < 16 || size > 128 * 1024 * 1024)
        return 0;
    parseAndCheck(UByteArray(reinterpret_cast<const char*>(data), (int32_t)size));
    return 0;
}
