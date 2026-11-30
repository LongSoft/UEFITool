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

#include <cstdio>
#include <cstdlib>
#include <vector>

#include "../../common/ffsparser.h"
#include "../../common/ffsreport.h"
#include "../../common/parserinvariants.h"

extern "C" int LLVMFuzzerTestOneInput(const unsigned char* data, size_t size)
{
    // Same limits as fuzzing/ffsparser_fuzzer.cpp
    if (size < 16 || size > 128 * 1024 * 1024)
        return 0;

    const UByteArray image((const char*)data, (int32_t)size);
    TreeModel model;
    FfsParser parser(&model);
    (void)parser.parse(image);

    ParserInvariants invariants(&model);
    const std::vector<InvariantViolation> violations = invariants.verify(image);
    if (!violations.empty()) {
        const InvariantViolation & v = violations[0];
        fprintf(stderr, "PARSER INVARIANT VIOLATED: %s [%s] %s\n", (const char*)v.rule.toLocal8Bit(),
                (const char*)ParserInvariants::itemPath(v.index).toLocal8Bit(), (const char*)v.text.toLocal8Bit());
        abort();
    }

    FfsReport report(&model);
    (void)report.generate();
    return 0;
}
