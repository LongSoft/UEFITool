/* treecheck_fuzzer.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 libFuzzer target: parses the input and aborts on the first #469 tree violation,
 so libFuzzer saves every input that makes a parser break the tree contract.
 */

#include <cstdio>
#include <cstdlib>

#include "../treecheck/treechecker.h"

extern "C" int LLVMFuzzerTestOneInput(const unsigned char* data, size_t size)
{
    // Same limits as fuzzing/ffsparser_fuzzer.cpp
    if (size < 16 || size > 128 * 1024 * 1024)
        return 0;

    const UByteArray image((const char*)data, (int32_t)size);
    TreeModel model;
    FfsParser parser(&model);
    (void)parser.parse(image);

    TreeChecker checker(model);
    checker.check(image);
    if (!checker.violations.empty()) {
        fprintf(stderr, "TREE VIOLATION: %s\n", checker.violations[0].c_str());
        abort();
    }
    return 0;
}
