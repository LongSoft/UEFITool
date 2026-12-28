/* uefi_depex_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of dependency expressions.
 */

#include <algorithm>
#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffsparser.h"
#include "../../messages.h"
#include "../../parserinvariants.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "uefi_depex.h"
#include "uefi_file.h"
#include "uefi_section.h"

namespace {

TEST_SUITE_BEGIN("uefi_depex");

const std::string firstGuid(16, '\x11');
const std::string secondGuid(16, '\x22');

// The info of the dependency section of a DXE driver that holds the expression
static std::string depexInfo(const std::string & expression, TreeModel & model, FfsParser & parser,
                             const size_t volumeSize = 0x1000)
{
    const std::string section = ffsSection(EFI_SECTION_DXE_DEPEX, expression);
    const UByteArray image = toBytes(ffsVolume({ ffsFile(0x31, EFI_FV_FILETYPE_DRIVER, section) }, volumeSize));
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(image).empty());
    const UModelIndex index = firstItem(model, Types::Section);
    REQUIRE(index.isValid());
    return str(model.info(index));
}

TEST_CASE("A dependency expression is shown one opcode per line")
{
    const std::string expression = std::string(1, EFI_DEP_PUSH)
        + firstGuid
        + std::string(1, EFI_DEP_PUSH)
        + secondGuid
        + std::string(1, EFI_DEP_AND)
        + std::string(1, EFI_DEP_END);
    TreeModel model;
    FfsParser parser(&model);
    const std::string info = depexInfo(expression, model, parser);
    CHECK(info.find("\nParsed expression:\nPUSH 11111111-1111-1111-1111-111111111111\n"
                    "PUSH 22222222-2222-2222-2222-222222222222\nAND\nEND")
          != std::string::npos);
    CHECK(parser.getMessages().empty());
}

TEST_CASE("A long dependency expression shows its first opcodes")
{
    const std::string push = std::string(1, EFI_DEP_PUSH) + firstGuid;
    std::string expression;
    for (size_t i = 0; i < 6000; i++)
        expression += push + std::string(1, EFI_DEP_NOT);
    expression += std::string(1, EFI_DEP_END);
    TreeModel model;
    FfsParser parser(&model);
    const std::string info = depexInfo(expression, model, parser, 0x20000);
    const std::string end = "\nNOT\nEND\nand 2000 more";
    CHECK(info.compare(info.size() - end.size(), end.size(), end) == 0);
    const std::string rows = info.substr(info.find("\nParsed expression:\n") + 1);
    CHECK(std::count(rows.begin(), rows.end(), '\n') == 10002);
}

TEST_CASE("BEFORE and AFTER name one driver, and only END may follow")
{
    TreeModel model;
    FfsParser parser(&model);
    const std::string before = std::string(1, EFI_DEP_BEFORE) + firstGuid + std::string(1, EFI_DEP_END);
    CHECK(depexInfo(before, model, parser)
              .find("\nParsed expression:\nBEFORE 11111111-1111-1111-1111-111111111111\nEND")
          != std::string::npos);
    CHECK(parser.getMessages().empty());

    TreeModel otherModel;
    FfsParser otherParser(&otherModel);
    const std::string after =
        std::string(1, EFI_DEP_AFTER) + firstGuid + std::string(1, EFI_DEP_TRUE) + std::string(1, EFI_DEP_END);
    CHECK(depexInfo(after, otherModel, otherParser).find("Parsed expression") == std::string::npos);
    const char* const wrongSize = "DEPEX section that starts with AFTER opcode has a wrong size";
    CHECK(messageLevel(otherParser, wrongSize) == MessageLevels::Error);
    // One that is too short
    TreeModel shortModel;
    FfsParser shortParser(&shortModel);
    (void)depexInfo(std::string(1, EFI_DEP_AFTER) + std::string(1, EFI_DEP_END), shortModel, shortParser);
    CHECK(messageLevel(shortParser, wrongSize) == MessageLevels::Error);
}

TEST_CASE("The shortest expressions have one value and END")
{
    const std::string expressions[] = { "\x06\x08", "\x09\x06\x08" };
    for (const std::string & expression : expressions) {
        CAPTURE(expression.size());
        TreeModel model;
        FfsParser parser(&model);
        CHECK(depexInfo(expression, model, parser).find("\nTRUE\nEND") != std::string::npos);
        CHECK(parser.getMessages().empty());
    }
}

TEST_CASE("An opcode where it can't be is an error, and an unknown one a warning that ends the parse")
{
    const std::string before = std::string(1, EFI_DEP_BEFORE) + firstGuid;
    const struct {
        const char* name;
        std::string expression;
        UINT32 number;
        const char* message;
        int level;
    } cases[] = {
        { "after END", std::string("\x06\x08\x06", 3), DepexMessages::OpcodesAfterEnd,
          "DEPEX section has opcodes after END opcode", MessageLevels::Error },
        { "unknown", std::string("\x06\x0A\x08", 3), DepexMessages::OpcodeUnknown,
          "DEPEX section with unknown opcode 0Ah", MessageLevels::Warning },
        { "END alone", "\x08", DepexMessages::TooShort, "DEPEX section too short", MessageLevels::Error },
        { "SOR of nothing", "\x09\x08", DepexMessages::SorTooShort,
          "DEPEX section too short for a section starting with SOR opcode", MessageLevels::Error },
        { "BEFORE without END", before, DepexMessages::BeforeSizeInvalid,
          "DEPEX section that starts with BEFORE opcode has a wrong size", MessageLevels::Error },
        { "BEFORE and more", before + "\x06\x08", DepexMessages::BeforeSizeInvalid,
          "DEPEX section that starts with BEFORE opcode has a wrong size", MessageLevels::Error },
        { "BEFORE behind TRUE", "\x06" + before + "\x08", DepexMessages::BeforeMisplaced,
          "DEPEX section with a misplaced BEFORE opcode", MessageLevels::Error },
        { "AFTER behind TRUE", "\x06\x01" + firstGuid + "\x08", DepexMessages::AfterMisplaced,
          "DEPEX section with a misplaced AFTER opcode", MessageLevels::Error },
        { "SOR behind SOR", "\x09\x09\x06\x08", DepexMessages::SorMisplaced,
          "DEPEX section with a misplaced SOR opcode", MessageLevels::Error },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(cases[i].name);
        TreeModel model;
        FfsParser parser(&model);
        CHECK(depexInfo(cases[i].expression, model, parser).find("Parsed expression") == std::string::npos);
        CHECK(messageLevel(parser, cases[i].message) == cases[i].level);
        CHECK(itemsWithMessage(parser, cases[i].number)
              == std::vector<UModelIndex>(1, firstItem(model, Types::Section)));
        CHECK(parser.getMessages().size() == 1);
    }
}

TEST_CASE("An expression that doesn't work out to one value, or doesn't end, is shown and reported")
{
    const std::string push = std::string(1, EFI_DEP_PUSH) + firstGuid;
    const struct {
        const char* name;
        std::string expression;
        const char* message;
        int level;
    } cases[] = {
        { "two values", push + push + "\x08", "DEPEX expression leaves 2 values, only the last one counts",
          MessageLevels::Warning },
        { "three values after SOR", "\x09" + push + "\x06\x05\x07\x08",
          "DEPEX expression leaves 3 values, only the last one counts", MessageLevels::Warning },
        { "AND with one value", push + "\x03\x08",
          "DEPEX expression has an operator without its values, so it is always false", MessageLevels::Error },
        { "OR with one value", "\x06\x04\x08",
          "DEPEX expression has an operator without its values, so it is always false", MessageLevels::Error },
        { "NOT without a value", "\x05\x08",
          "DEPEX expression has an operator without its values, so it is always false", MessageLevels::Error },
        { "no END", push + push + "\x04", "DEPEX section without END opcode", MessageLevels::Error },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(cases[i].name);
        TreeModel model;
        FfsParser parser(&model);
        CHECK(depexInfo(cases[i].expression, model, parser).find("Parsed expression") != std::string::npos);
        CHECK(messageLevel(parser, cases[i].message) == cases[i].level);
        CHECK(parser.getMessages().size() == 1);
    }
}

TEST_CASE("An expression that works out to one value has no message")
{
    const std::string push = std::string(1, EFI_DEP_PUSH) + firstGuid;
    const std::string expressions[] = { "\x06\x08", "\x09\x06\x08", push + push + "\x04\x05\x08",
                                        push + push + push + "\x03\x04\x08" };
    for (size_t i = 0; i < sizeof(expressions) / sizeof(expressions[0]); i++) {
        CAPTURE(i);
        TreeModel model;
        FfsParser parser(&model);
        CHECK(depexInfo(expressions[i], model, parser).find("Parsed expression") != std::string::npos);
        CHECK(parser.getMessages().empty());
    }
}

TEST_SUITE_END();

}
