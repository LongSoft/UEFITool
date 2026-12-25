/* builderarguments_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Tests of the words the console tool for changes is started with.
 */

#include <string>
#include <vector>

#include "../../UEFIBuilder/arguments.h"
#include "../../common/buildoutcome.h"
#include "../../common/buildsession.h"
#include "../../common/changelist.h"
#include "image_helpers.h"
#include "unit_tests.h"

namespace {

TEST_SUITE_BEGIN("builder arguments");

#define GUID_A "8C8CE578-8A3D-4F1C-9935-896185C32DD3"

typedef std::vector<std::string> Words;

static Arguments readAll(const Words & words)
{
    Arguments arguments;
    std::string problem;
    CHECK(readArguments(words, arguments, problem));
    CHECK(problem == "");
    return arguments;
}

static std::string problemOf(const Words & words)
{
    Arguments arguments;
    std::string problem;
    CHECK_FALSE(readArguments(words, arguments, problem));
    return problem;
}

// The only change of a command, as the reader of lists finds it
static ChangeLine lineOf(const Words & words)
{
    const Arguments arguments = readAll(words);
    CHECK(arguments.list == "");
    CAPTURE(arguments.command);
    ChangeList list;
    std::vector<ListRemark> problems;
    std::vector<ListRemark> notes;
    CHECK(readChangeList(toBytes(arguments.command), list, problems, notes));
    REQUIRE(list.lines.size() == 1);
    return list.lines[0];
}

TEST_CASE("An image and a list are taken with the options around them")
{
    const Words orders[] = {
        { "image.bin", "changes.txt", "-o", "new.bin", "--log", "--allow", "recovery" },
        { "--log", "-o", "new.bin", "--allow", "recovery", "image.bin", "changes.txt" },
        { "image.bin", "--allow", "recovery", "--log", "changes.txt", "--output", "new.bin" },
        { "-o", "new.bin", "--allow", "recovery", "--log", "--", "image.bin", "changes.txt" },
    };
    for (size_t i = 0; i < sizeof(orders) / sizeof(orders[0]); i++) {
        CAPTURE(i);
        const Arguments arguments = readAll(orders[i]);
        CHECK(arguments.image == "image.bin");
        CHECK(arguments.list == "changes.txt");
        CHECK(arguments.command == "");
        CHECK(arguments.output == "new.bin");
        CHECK(arguments.showsLog);
        CHECK_FALSE(arguments.isPlan);
        REQUIRE(arguments.allowed.size() == 1);
        CHECK(arguments.allowed[0] == RiskKinds::Recovery);
    }
}

TEST_CASE("A plan needs no name for the new image, but may have one")
{
    const Arguments plan = readAll({ "image.bin", "changes.txt", "--plan" });
    CHECK(plan.isPlan);
    CHECK(plan.output == "");
    CHECK_FALSE(plan.showsLog);
    const Arguments named = readAll({ "image.bin", "changes.txt", "--plan", "-o", "new.bin" });
    CHECK(named.isPlan);
    CHECK(named.output == "new.bin");
}

TEST_CASE("All risks can be allowed, one by one")
{
    const Arguments arguments =
        readAll({ "image.bin",       "changes.txt", "--plan",   "--allow", "broken-hash",  "--allow",
                  "unverified-hash", "--allow",     "recovery", "--allow", "moved-target", "--allow",
                  "wrong-checksum",  "--allow",     "own-file", "--allow", "start-order",  "--allow",
                  "volume-version",  "--allow",     "own-file", "--allow", "larger-window" });
    const std::vector<UINT8> all = { RiskKinds::BrokenHash,  RiskKinds::UnverifiedHash, RiskKinds::Recovery,
                                     RiskKinds::MovedTarget, RiskKinds::WrongChecksum,  RiskKinds::OwnFile,
                                     RiskKinds::StartOrder,  RiskKinds::VolumeVersion,  RiskKinds::OwnFile,
                                     RiskKinds::LargerWindow };
    CHECK(arguments.allowed == all);
}

TEST_CASE("Help needs nothing else, and is given at the end of a line too, but the version stands alone")
{
    CHECK(readAll({ "-h" }).asksForHelp);
    CHECK(readAll({ "--help" }).asksForHelp);
    CHECK(readAll({ "image.bin", "remove", "--help" }).asksForHelp);
    CHECK(readAll({ "-v" }).asksForVersion);
    CHECK(readAll({ "--version" }).asksForVersion);
    CHECK_FALSE(readAll({ "--plan", "--", "--help", "--version" }).asksForHelp);
    // Elsewhere "-v" asks a tool to say more, and a script would take the version for an image that was made
    const char* const versions[] = { "-v", "--version" };
    for (size_t i = 0; i < 2; i++) {
        Arguments arguments;
        std::string problem;
        CHECK_FALSE(
            readArguments({ "image.bin", "remove", GUID_A, "-o", "new.bin", versions[i] }, arguments, problem));
        CHECK(problem == std::string(versions[i]) + " shows the version, and has to stand alone");
    }
}

TEST_CASE("A single change is a line of a list")
{
    CHECK(lineOf({ "image.bin", "remove", GUID_A, "--plan" }).kind == ChangeKinds::Remove);
    CHECK(lineOf({ "image.bin", "keep", GUID_A, "2/3", "--plan" }).item.which == 2);

    const ChangeLine body = lineOf({ "image.bin", "replace", GUID_A, "10", "body", "new.efi", "-o", "new.bin" });
    CHECK(body.kind == ChangeKinds::ReplaceBody);
    CHECK(str(body.file) == "new.efi");

    const ChangeLine insertion = lineOf({ "image.bin", "insert", "after", GUID_A, "new.ffs", "--plan" });
    CHECK(insertion.kind == ChangeKinds::InsertBehind);
    CHECK(str(insertion.file) == "new.ffs");

    const ChangeLine patch = lineOf({ "image.bin", GUID_A, "10", "P:0102:0304", "O:10:05", "--plan" });
    CHECK(patch.kind == 0);
    CHECK(patch.patches.size() == 2);
}

TEST_CASE("A single change can be in one pair of quotes, as the older tool for patches took it")
{
    const std::string patches = std::string(GUID_A) + " 10 P:0102:0304 O:10:05";
    const ChangeLine patch = lineOf({ "image.bin", patches, "--plan" });
    CHECK(patch.kind == 0);
    CHECK(patch.patches.size() == 2);
    const ChangeLine removal = lineOf({ "image.bin", std::string("remove ") + GUID_A, "--plan" });
    CHECK(removal.kind == ChangeKinds::Remove);
    const ChangeLine body = lineOf({ "image.bin", std::string("replace ") + GUID_A + " body a b.ffs", "--plan" });
    CHECK(body.kind == ChangeKinds::ReplaceBody);
    CHECK(str(body.file) == "a b.ffs");
    CHECK(readAll({ "image.bin", "my changes.txt", "--plan" }).list == "my changes.txt");
}

TEST_CASE("The file of a single change has the name it was given")
{
    const char* const names[] = { "new file.ffs", " new.ffs ", "\"new\".ffs", "\"new.ffs\"",    "body",
                                  "all",          "2/3",       "a/2.ffs",     "f\xC3\xBCr.ffs", "#1.ffs" };
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
        CAPTURE(names[i]);
        const ChangeLine replacement = lineOf({ "image.bin", "replace", GUID_A, names[i], "--plan" });
        CHECK(replacement.kind == ChangeKinds::Replace);
        CHECK(str(replacement.file) == names[i]);
        CHECK(str(lineOf({ "image.bin", "insert", "into", GUID_A, names[i], "--plan" }).file) == names[i]);
    }
    CHECK(str(lineOf({ "image.bin", "replace", GUID_A, "--plan", "--", "-new.ffs" }).file) == "-new.ffs");
}

TEST_CASE("A list can have the name of a change, with a folder in front")
{
    CHECK(readAll({ "image.bin", "./remove", "--plan" }).list == "./remove");
    CHECK(readAll({ "remove", "changes.txt", "--plan" }).image == "remove");
}

TEST_CASE("Words that can't be meant are a problem that is named")
{
    const struct {
        Words words;
        const char* problem;
    } cases[] = {
        { { }, "No image is named" },
        { { "--plan" }, "No image is named" },
        { { "image.bin", "--plan" }, "Neither a list of changes nor a change is given" },
        { { "image.bin", "a.txt", "b.txt", "--plan" },
          "Only one list of changes can be given, so b.txt is too much" },
        { { "image.bin", "a.txt" }, "Say where the new image goes with -o FILE, or ask only for the --plan" },
        { { "image.bin", "a.txt", "-x" }, "There is no option -x" },
        { { "image.bin", "a.txt", "-" }, "There is no option -" },
        { { "image.bin", "a.txt", "-o" }, "The option -o needs a word behind it" },
        { { "image.bin", "a.txt", "-o", "--plan" }, "The option -o needs a word behind it" },
        { { "image.bin", "a.txt", "-o", "a", "--output", "b" }, "The new image can have only one name" },
        { { "image.bin", "a.txt", "--plan", "--allow", "all" },
          "Nothing named all can be allowed, only broken-hash, unverified-hash, recovery, moved-target, "
          "wrong-checksum, own-file, start-order, volume-version or larger-window" },
        { { "image.bin", "a.txt", "--plan", "--allow" }, "The option --allow needs a word behind it" },
        { { "", "a.txt", "--plan" }, "One of the words is empty" },
        { { "image.bin", "a.txt", "-o", "" }, "One of the words is empty" },
        { { "image.bin", "remove", GUID_A "\nremove " GUID_A, "--plan" },
          "A change can't have line ends or other control characters in it" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        CHECK(problemOf(cases[i].words) == cases[i].problem);
    }
}

TEST_SUITE_END();

}
