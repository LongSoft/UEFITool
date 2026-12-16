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

#include <string>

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
static std::string depexInfo(const std::string & expression, TreeModel & model, FfsParser & parser)
{
    const std::string section = ffsSection(EFI_SECTION_DXE_DEPEX, expression);
    const UByteArray image = toBytes(ffsVolume({ ffsFile(0x31, EFI_FV_FILETYPE_DRIVER, section) }, 0x1000));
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
    CHECK(messageLevel(otherParser, "DEPEX section too long for a section starting with AFTER opcode")
          == MessageLevels::Error);
}

TEST_CASE("An opcode after END is an error, and an unknown one a warning that ends the parse")
{
    const struct {
        const char* name;
        std::string expression;
        const char* message;
        int level;
    } cases[] = {
        { "after END", std::string("\x06\x08\x06", 3), "DEPEX section has opcodes after END opcode",
          MessageLevels::Error },
        { "unknown", std::string("\x06\x0A\x08", 3), "DEPEX section with unknown opcode 0Ah",
          MessageLevels::Warning },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(cases[i].name);
        TreeModel model;
        FfsParser parser(&model);
        CHECK(depexInfo(cases[i].expression, model, parser).find("Parsed expression") == std::string::npos);
        CHECK(messageLevel(parser, cases[i].message) == cases[i].level);
    }
}

TEST_SUITE_END();

}
