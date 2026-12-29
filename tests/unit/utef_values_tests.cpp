/* utef_values_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Tests of the forms of texts in UTEF that stand for something else.
 */

#include <string>
#include <vector>

#include "../../common/utef/characters.h"
#include "../../common/utef/fields.h"
#include "../../common/utef/values.h"
#include "../../common/utility.h"
#include "unit_tests.h"

namespace {

TEST_SUITE_BEGIN("UTEF values");

TEST_CASE("the name of a file in a list has to lead below its folder on every system")
{
    const struct {
        std::string name;
        const char* problem; // Empty for one that is right
    } cases[] = {
        { "a", "" },
        { "new files/Another.ffs", "" },
        { "...a", "" },
        { "x.NUL", "" },
        { "COM0", "" },
        { "COM10.bin", "" },
        { "\xD0\x96/\xE4\xB8\xAD.bin", "" },
        { std::string(255, 'a'), "" },
        { std::string(256, 'a'), "too long" },
        { std::string(127, '\xC3') + "", "" }, // Its bytes are no characters, which is for the reader of JSON
        { "", "isn't relative" },
        { "/a", "isn't relative" },
        { "a//b", "leads to no other folder" },
        { "a/", "leads to no other folder" },
        { "./a", "leads to no other folder" },
        { "a/../b", "leads to no other folder" },
        { "..", "leads to no other folder" },
        { "...", "a space or a dot at its end" },
        { "a /b", "a space or a dot at its end" },
        { "a.", "a space or a dot at its end" },
        { "a\\b", "a character that not every system takes" },
        { "C:a", "a character that not every system takes" },
        { "a\n", "a character that not every system takes" },
        { "a\x7F", "a character that not every system takes" },
        { "a\xC2\x85", "a character that not every system takes" },
        { "NUL", "the name of a device" },
        { "nul .txt", "the name of a device" },
        { "a/NUL.a.b", "the name of a device" },
        { "Aux.bin/b", "the name of a device" },
        { "conin$", "the name of a device" },
        { "CONOUT$.x", "the name of a device" },
        { "clock$", "the name of a device" },
        { "prn", "the name of a device" },
        { "con", "the name of a device" },
        { "com1", "the name of a device" },
        { "LPT9.ffs", "the name of a device" },
        { "COM\xC2\xB9", "the name of a device" },
        { "lpt\xC2\xB2.a", "the name of a device" },
        { "LPT\xC2\xB3", "the name of a device" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(cases[i].name);
        const std::string problem = payloadNameProblem(cases[i].name);
        CHECK(problem.empty() == (cases[i].problem[0] == 0));
        CHECK(problem.find(cases[i].problem) != std::string::npos);
    }
    std::string deep = "a";
    while (deep.size() < 4095)
        deep += "/a";
    CHECK(payloadNameProblem(deep).empty());
    CHECK(payloadNameProblem(deep + "aa") == "is too long");
}

TEST_CASE("a list is written only with names that every reader takes")
{
    CHECK(canNamePayload("a b.ffs"));
    CHECK(canNamePayload("\xC3\xA9\xD0\x96\xE4\xB8\xAD\xF0\x9F\x98\x80")); // A letter with its accent, and others
    CHECK_FALSE(canNamePayload("e\xCC\x81")); // The same letter with an accent behind it
    CHECK_FALSE(canNamePayload("a\xE2\x80\xAE"
                               "b")); // It turns what is behind it around
    CHECK_FALSE(canNamePayload("a\xC2\xAD"
                               "b"));
    CHECK_FALSE(canNamePayload("\xE2\x84\xAB")); // A sign that is the same as a letter
    CHECK_FALSE(canNamePayload("../a"));
    CHECK_FALSE(canNamePayload("\xFF"));
}

TEST_CASE("each form has one way to write a value")
{
    UByteArray hash;
    CHECK(readUtefHash(std::string(62, '0') + "af", hash));
    CHECK(hash.size() == 32);
    CHECK((UINT8)hash.at(31) == 0xAF);
    CHECK_FALSE(readUtefHash(std::string(62, '0') + "AF", hash));
    CHECK_FALSE(readUtefHash(std::string(62, '0'), hash));
    CHECK_FALSE(readUtefHash(std::string(66, '0'), hash));

    EFI_GUID guid = { };
    CHECK(readUtefGuid("8C8CE578-8A3D-4F1C-9935-896185C32DD3", guid));
    CHECK(guid.Data1 == 0x8C8CE578);
    for (const char* const wrong :
         { "8c8ce578-8A3D-4F1C-9935-896185C32DD3", "8C8CE578-8A3D-4F1C-9935-896185C32DD",
           "8C8CE578-8A3D-4F1C-99350896185C32DD3", "8C8CE578-8A3D-4F1C-9935-896185C32DDG" })
        CHECK_FALSE(readUtefGuid(wrong, guid));

    UINT64 number = 0;
    CHECK(readUtefHex("0x0", number));
    CHECK(number == 0);
    CHECK(readUtefHex("0xffffffffffffffff", number));
    CHECK(number == 0xFFFFFFFFFFFFFFFFULL);
    for (const char* const wrong : { "0x", "0x00", "0x01", "0X1", "1", "0xA", "0x10000000000000000", "0x1 " })
        CHECK_FALSE(readUtefHex(wrong, number));

    CHECK(isUtefPath("0"));
    CHECK(isUtefPath("0.10.9007199254740991"));
    for (const char* const wrong :
         { "", ".", "0.", ".0", "00", "0.01", "0.-1", "0.9007199254740992", "0.99999999999999999999999" })
        CHECK_FALSE(isUtefPath(wrong));
    std::string deep = "0";
    for (int i = 1; i < 128; i++)
        deep += ".0";
    CHECK(isUtefPath(deep));
    CHECK_FALSE(isUtefPath(deep + ".0"));

    UINT64 which = 0;
    UINT64 count = 0;
    CHECK(readUtefWhich("2/3", which, count));
    CHECK(which == 2);
    CHECK(count == 3);
    CHECK(readUtefWhich("9007199254740991/9007199254740991", which, count));
    for (const char* const wrong : { "", "2", "/", "0/1", "1/0", "3/2", "01/2", "1/02", "1/2/3", " 1/2", "all" })
        CHECK_FALSE(readUtefWhich(wrong, which, count));

    CHECK(isUtefPattern("0.a."));
    CHECK_FALSE(isUtefBytes("0.a."));
    CHECK_FALSE(isUtefPattern("0"));
    CHECK_FALSE(isUtefPattern("0A"));
    CHECK_FALSE(isUtefBytes(""));
}

TEST_CASE("a text of another program is shown in one line, without what a terminal would obey")
{
    CHECK(printable("a\x1B[31m\nb")
          == "a\xEF\xBF\xBD[31m\xEF\xBF\xBD"
             "b");
    CHECK(printable("a\xC2\x9B"
                    "b\xE2\x80\xAE")
          == "a\xEF\xBF\xBD"
             "b\xEF\xBF\xBD");
    CHECK(printable("a\xFF") == "a\xEF\xBF\xBD");
    CHECK(printable("\xC3\xA9") == "\xC3\xA9");
    CHECK(printable(std::string(200, 'a')) == std::string(200, 'a'));
    CHECK(printable(std::string(201, 'a')) == std::string(197, 'a') + "...");
}

TEST_CASE("characters are counted, and not their bytes")
{
    CHECK(characterCount("a\xC3\xA9\xF0\x9F\x98\x80") == 3);
    CHECK(charactersOf("a\xC3\xA9\xE4\xB8\xAD\xF0\x9F\x98\x80")
          == std::vector<UINT32> { 'a', 0xE9, 0x4E2D, 0x1F600 });
    CHECK(utf8Of(0x1F600) == "\xF0\x9F\x98\x80");
    CHECK(shortened("\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9", 4) == "\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9");
    CHECK(shortened("\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9", 4) == "\xC3\xA9...");
}

TEST_CASE("the first thing that is wrong in an object is told, and a text for people has a length")
{
    JsonValue object;
    std::string problem;
    const std::string longest(0x10000, 'a');
    REQUIRE(readJson("{\"a\":\"" + longest + "\",\"b\":\"" + longest + "a\",\"c\":1,\"x-d\":null,\"e\\u001b\":2}",
                     object, problem));
    Fields fields(object, problem);
    CHECK(fields.words("a") == longest);
    CHECK(problem == "");
    (void)fields.text("b");
    CHECK(fields.isRight());
    (void)fields.words("b");
    CHECK(problem == "The field \"b\" is too long");
    fields.refuse("Another one");
    CHECK(problem == "The field \"b\" is too long");
    problem.clear();
    CHECK(fields.number("c") == 1);
    CHECK(fields.number("d", false) == 0);
    CHECK(problem == "");
    fields.refuseRest();
    CHECK(problem == "The field \"e\xEF\xBF\xBD\" isn't known here, and could be a condition");
}

TEST_SUITE_END();

} // namespace
