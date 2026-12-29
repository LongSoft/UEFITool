/* absolute_agent_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the parser of Absolute's packed agent.
 */

#include <string>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffsparser.h"
#include "../../parsercontext.h"
#include "../../parserinvariants.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "../uefi/uefi_section.h"
#include "absolute_agent.h"

namespace {

TEST_SUITE_BEGIN("absolute_agent");

// The body of the PE32 image section of pe32Section(0, 0x2022, 0), packed with the default LZMA properties
static const std::string
    packedExecutable("\x5D\x00\x00\x01\x00\x48\x01\x00\x00\x00\x00\x00\x00\x00\x26\x96\x7C\x1B"
                     "\x8C\xAB\x3E\x03\x7B\xBD\xA5\x02\x70\x88\xF8\x59\x57\x20\xF7\x56\x7C"
                     "\x3E\x0B\x37\x66\xF2\x26\x39\xD6\x70\x2E\x8D\x7A\x82\xFF\xF4\x1B\x30"
                     "\x00",
                     53);
// "Absolute agent data " eight times, packed the same way
static const std::string packedText("\x5D\x00\x00\x01\x00\xA0\x00\x00\x00\x00\x00\x00\x00\x00\x20\x98\x8A\x67\x11"
                                    "\x4B\xB5\xC2\x13\x7C\x66\xC1\x4F\xFE\x22\x1E\x40\x3E\xB0\x18\x2D\xBB\xA8\x35"
                                    "\x0D\x75\x97\xFF\xFE\xDA\xA0\x00",
                                    46);

static std::string agent(const std::string & stream)
{
    std::string header(sizeof(ABSOLUTE_AGENT_HEADER), '\0');
    put(header, 0, header.size() + stream.size(), 4);
    put(header, 4, ABSOLUTE_AGENT_VALUE, 4);
    return header + stream;
}

TEST_CASE("Absolute's agent is unpacked, to an executable or to data that are searched")
{
    const std::string section = pe32Section(0, 0x2022, 0);
    const std::string executable = section.substr(sizeof(EFI_COMMON_SECTION_HEADER));
    std::string text;
    for (int i = 0; i < 8; i++)
        text += "Absolute agent data ";
    const struct {
        std::string stream;
        std::string unpacked;
        const char* sizeLine;
        UINT8 childType;
    } cases[] = {
        { packedExecutable, executable, "Uncompressed size: 148h (328)", Types::ExecutableImage },
        { packedText, text, "Uncompressed size: A0h (160)", Types::Padding },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const std::string data = agent(cases[i].stream);
        const UByteArray image = imageWithControllerFirmware("data" + data + "data");
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        const UModelIndex index = firstItem(model, Types::AbsoluteAgent);
        REQUIRE(index.isValid());
        CHECK(str(model.name(index)) == "Absolute agent");
        CHECK(str(model.text(index)) == "");
        CHECK(model.header(index).size() == (int)sizeof(ABSOLUTE_AGENT_HEADER));
        CHECK(model.fullSize(index) == data.size());
        CHECK(str(model.info(index))
                  .find(std::string("Unknown: 402h\nCompression algorithm: LZMA\nLZMA dictionary size: 10000h\n")
                        + cases[i].sizeLine)
              != std::string::npos);
        CHECK(model.uncompressedData(index) == toBytes(cases[i].unpacked));
        REQUIRE(model.rowCount(index) == 1);
        const UModelIndex child = model.index(0, 0, index);
        CHECK(model.type(child) == cases[i].childType);
        CHECK(model.body(child) == toBytes(cases[i].unpacked));
        if (cases[i].childType == Types::ExecutableImage)
            CHECK(model.subtype(child) == Subtypes::Pe32ExecutableImage);
    }
}

TEST_CASE("A damaged agent is an error, and data that only start like one stay what they are")
{
    // The first byte of an LZMA stream's coded data is always 0
    std::string damaged = packedText;
    damaged[13] = '\xFF';
    std::string otherValue = agent(packedText);
    otherValue[4] = 3;
    std::string tooLong = agent(packedText);
    put(tooLong, 0, 0x7FFFFFF0, 4);
    std::string otherProperties = agent(packedText);
    otherProperties[sizeof(ABSOLUTE_AGENT_HEADER)] = 0x5E;
    const struct {
        std::string data;
        bool found;
    } cases[] = {
        { agent(damaged), true },
        { otherValue, false },
        { tooLong, false },
        { otherProperties, false },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const UByteArray image = imageWithControllerFirmware("data" + cases[i].data + "data");
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        const int agents = cases[i].found ? 1 : 0;
        CHECK(countItems(model, Types::AbsoluteAgent) == agents);
        CHECK(hasMessage(parser, "Absolute agent can't be unpacked") == cases[i].found);
        if (!cases[i].found)
            continue;
        const UModelIndex index = firstItem(model, Types::AbsoluteAgent);
        CHECK(str(model.info(index)).find("Uncompressed size") == std::string::npos);
        CHECK(model.rowCount(index) == 0);
    }
}

TEST_CASE("An agent isn't unpacked once an image has unpacked to too much")
{
    TreeModel model;
    ParserContext context(&model);
    context.reset(UByteArray(0x100, '\xFF'));
    context.unpackingStopped = true;
    REQUIRE(parseAbsoluteAgent(context, toBytes(agent(packedText)), 0, UModelIndex()) == U_SUCCESS);
    const UModelIndex index = model.index(0, 0);
    CHECK(str(model.info(index)).find("Uncompressed size") == std::string::npos);
    CHECK_FALSE(model.compressed(index));
    CHECK(model.rowCount(index) == 0);
    CHECK(context.getMessages().empty());
}

TEST_SUITE_END();

}
