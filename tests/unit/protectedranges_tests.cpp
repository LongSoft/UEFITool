/* protectedranges_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 What the checks of protected ranges share.
 */

#include <string>
#include <vector>

#include "../../common/ffsparser.h"
#include "../../common/types.h"
#include "image_helpers.h"
#include "unit_tests.h"

namespace {

// The top 10000h bytes of a flash, with a Boot Guard v2 policy that lists these ranges of its other parts
static UByteArray topOfFlash(const SegmentList & ibbSegments, const std::string & elements)
{
    return manifestImage(
        std::vector<std::string>(
            1, bootPolicyV2(TCG_HASH_ALGORITHM_ID_NULL, std::string(), HashList(), ibbSegments, elements)),
        std::vector<size_t>(1, 0));
}

TEST_CASE("A protected range outside of the image is named by its addresses")
{
    const struct {
        UINT32 address;
        UINT32 size;
        std::string place;
    } cases[] = {
        { 0xFFE80000, 0x80000, "[FFE80000h:FFF00000h]" }, // Before the start of the image
        { 0xFFFFF000, 0x2000, "[FFFFF000h:100001000h]" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const std::string place =
            " protected range at addresses " + cases[i].place + " is outside of the opened image";
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(topOfFlash(SegmentList(), pmdaElement("TAG1", cases[i].address, cases[i].size)))
                == U_SUCCESS);
        CHECK(messageCount(parser, "Microsoft PMDA" + place) == 1);

        TreeModel ibbModel;
        FfsParser ibbParser(&ibbModel);
        const SegmentList segments(1, std::make_pair(cases[i].address, cases[i].size));
        REQUIRE(ibbParser.parse(topOfFlash(segments, std::string())) == U_SUCCESS);
        CHECK(messageCount(ibbParser, "IBB" + place) == 1);
        CHECK(messageCount(ibbParser, "protected range") == 1);
    }
}

// Boot Guard hashes the segments of a set one after another, so a set with a segment it can't read can't be
// verified. The segments in front of that one are marked all the same
TEST_CASE("An IBB set with a segment outside of the image isn't verified, and the segments before it are marked")
{
    const std::pair<UINT32, UINT32> inside(0xFFFF0000, 0x1000);
    const std::pair<UINT32, UINT32> outside(0xFFE80000, 0x80000);
    const struct {
        bool outsideFirst;
        bool marked;
    } cases[] = {
        { false, true },
        { true, false },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        SegmentList segments;
        if (cases[i].outsideFirst)
            segments.push_back(outside);
        segments.push_back(inside);
        if (!cases[i].outsideFirst)
            segments.push_back(outside);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(topOfFlash(segments, std::string())) == U_SUCCESS);
        CHECK(messageCount(parser,
                           "IBB protected range at addresses [FFE80000h:FFF00000h] is outside of the opened image")
              == 1);
        CHECK(str(parser.getSecurityInfo()).find("Computed IBB hash") == std::string::npos);
        CHECK((model.marking(model.index(0, 0)) != BootGuardMarking::None) == cases[i].marked);
    }
}
}
