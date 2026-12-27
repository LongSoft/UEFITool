/* buildreport_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Tests of the texts about changes, outcomes and build logs.
 */

#include <string>
#include <vector>

#include "../../common/buildoutcome.h"
#include "../../common/buildreport.h"
#include "../../common/buildsession.h"
#include "../../common/ffsbuilder.h"
#include "../../common/formats/uefi/uefi_file.h"
#include "../../common/formats/uefi/uefi_section.h"
#include "../../common/itemcopies.h"
#include "../../common/types.h"
#include "image_helpers.h"
#include "parsed_image.h"
#include "unit_tests.h"

namespace {

TEST_SUITE_BEGIN("build report");

static std::string joined(const std::vector<UString> & lines)
{
    std::string text;
    for (size_t i = 0; i < lines.size(); i++)
        text += str(lines[i]) + "\n";
    return text;
}

static OutcomeLine lineWith(const char* const text)
{
    const OutcomeLine line = { UModelIndex(), UString(text) };
    return line;
}

TEST_CASE("The position of an item is its rows, and its offset if it is in the image")
{
    const Parsed image(volumeOf(fileWith('A', 0x20), fileWith('B', 0x20)));
    CHECK(str(positionOf(image.model, image.file('A'))) == "0.0.0 at 48h");
    CHECK(str(positionOf(image.model, image.raw('B'))) == "0.0.1.0 at A0h");
    CHECK(str(positionOf(image.model, image.model.index(0, 0))) == "0 at 0h");

    TreeModel packed;
    const UString none;
    const UByteArray empty;
    const UByteArray bytes("\x01", 1);
    const UModelIndex root =
        packed.addItem(0, Types::Image, Subtypes::UefiImage, none, none, none, empty, bytes, empty);
    const UModelIndex section =
        packed.addItem(0, Types::Section, EFI_SECTION_RAW, none, none, none, empty, bytes, empty, root);
    const UModelIndex unpacked =
        packed.addItem(0, Types::Section, EFI_SECTION_RAW, none, none, none, empty, bytes, empty, section);
    packed.setCompressed(section, true);
    packed.setCompressed(unpacked, true);
    CHECK(str(positionOf(packed, section)) == "0.0 at 0h");
    CHECK(str(positionOf(packed, unpacked)) == "0.0.0 in packed data");
}

TEST_CASE("Each kind of change says what it does, with which file and where")
{
    const Parsed image(volumeOf(fileWith('A', 0x20), fileWith('B', 0x20)));
    const UModelIndex file = image.file('A');
    const std::string name = str(nameOf(image.model, file));
    const std::string place = " (0.0.0 at 48h)";
    const struct {
        UINT8 kind;
        const char* source;
        std::string text;
    } cases[] = {
        { ChangeKinds::Replace, "new.ffs", "Replace " + name + " with new.ffs" },
        { ChangeKinds::ReplaceBody, "new.bin", "Replace the body of " + name + " with new.bin" },
        { ChangeKinds::InsertBefore, "new.ffs", "Insert new.ffs before " + name },
        { ChangeKinds::InsertBehind, "new.ffs", "Insert new.ffs after " + name },
        { ChangeKinds::InsertInto, "new.ffs", "Insert new.ffs into " + name },
        { ChangeKinds::Remove, "", "Remove " + name },
        { ChangeKinds::Keep, "", "Keep " + name + " in place" },
        { ChangeKinds::ReplaceBody, "", "Patch " + name }, // A patch has no file
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const ImageChange change = { cases[i].kind, file, UByteArray(), UString(cases[i].source) };
        CHECK(str(changeToText(image.model, change)) == cases[i].text + place);
    }
}

TEST_CASE("An outcome is told in the order of its weight, and an allowed question isn't an open one")
{
    BuildOutcome outcome;
    const BuildRefusal withWayOut = { RefusalKinds::Build,
                                      ReplaceErrors::NoRoom,
                                      0,
                                      lineWith("The volume lacks 10h bytes"),
                                      lineWith("The last file has to stay"),
                                      UString("Remove a file") };
    const BuildRefusal alone = { RefusalKinds::Build,
                                 ReplaceErrors::NotPackable,
                                 0,
                                 lineWith("The data can't be packed again"),
                                 lineWith(""),
                                 UString() };
    outcome.refusals.push_back(withWayOut);
    outcome.refusals.push_back(alone);
    BuildQuestion open = { RiskKinds::BrokenHash, UString("A hash breaks"), std::vector<OutcomeLine>() };
    open.items.push_back(lineWith("The hash of the volume"));
    open.items.push_back(lineWith("The hash of the image"));
    const BuildQuestion answered = { RiskKinds::Recovery, UString("The boot block changes"),
                                     std::vector<OutcomeLine>(1, lineWith("The volume top file")) };
    outcome.questions.push_back(open);
    outcome.questions.push_back(answered);
    outcome.notes.push_back(lineWith("A file moved"));

    CHECK(joined(outcomeToText(outcome, std::vector<UINT8>(1, RiskKinds::Recovery)))
          == "Refused: The volume lacks 10h bytes\n"
             "  In the way: The last file has to stay\n"
             "  Way out: Remove a file\n"
             "Refused: The data can't be packed again\n"
             "Question broken-hash: A hash breaks\n"
             "  The hash of the volume\n"
             "  The hash of the image\n"
             "Allowed recovery: The boot block changes\n"
             "  The volume top file\n"
             "Note: A file moved\n");
    CHECK(outcomeToText(BuildOutcome(), std::vector<UINT8>()).empty());
}

static BuildOutcome savedOutcome()
{
    BuildOutcome outcome;
    outcome.isChanged = true;
    outcome.image = toBytes("new");
    return outcome;
}

static BuildRefusal refusalWith(const char* const tried, const char* const inTheWay, const char* const waysOut)
{
    const BuildRefusal refusal = { RefusalKinds::Build, ReplaceErrors::NoRoom, 0,
                                   lineWith(tried),     lineWith(inTheWay),    UString(waysOut) };
    return refusal;
}

TEST_CASE("One line says whether changes can be saved")
{
    BuildOutcome outcome = savedOutcome();
    CHECK(str(verdictOf(outcome)) == "Can be saved");
    const BuildQuestion question = { RiskKinds::BrokenHash, UString("A hash breaks"), std::vector<OutcomeLine>() };
    outcome.questions.push_back(question);
    CHECK(str(verdictOf(outcome)) == "Can be saved after 1 question");
    outcome.questions.push_back(question);
    CHECK(str(verdictOf(outcome)) == "Can be saved after 2 questions");
    outcome.refusals.push_back(refusalWith("The volume\nlacks 10h bytes", "", ""));
    CHECK(str(verdictOf(outcome)) == "Can't be saved: The volume?lacks 10h bytes");
    outcome.refusals.push_back(refusalWith("The data can't be packed", "", ""));
    outcome.refusals.push_back(refusalWith("The code can't be linked", "", ""));
    CHECK(str(verdictOf(outcome)) == "Can't be saved: The volume?lacks 10h bytes (and 2 more)");
    CHECK(str(verdictOf(BuildOutcome())) == "Nothing to save, as the changes leave the image as it was");
}

// The lines of a report with all that belongs to them, but for the items, which are told by their rows
static std::string reportText(const TreeModel & model, const std::vector<ReportLine> & lines)
{
    std::string text;
    for (size_t i = 0; i < lines.size(); i++) {
        text += std::string(2 * (size_t)lines[i].level, ' ') + str(lines[i].word) + " | " + str(lines[i].text);
        if (lines[i].index.isValid())
            text += " | at " + str(positionOf(model, lines[i].index));
        if (lines[i].change != 0)
            text += " | change " + std::to_string(lines[i].change);
        text += "\n";
    }
    return text;
}

TEST_CASE("A report puts what is in the way first, then the changes and what they lead to")
{
    const Parsed image(volumeOf(fileWith('A', 0x20), fileWith('B', 0x20)));
    const UModelIndex a = image.file('A');
    const std::string name = str(nameOf(image.model, a));
    const std::string raw = str(nameOf(image.model, image.raw('A')));
    const UByteArray bytes = toBytes("x");
    const UString source("some/where/new file.ffs");
    const NumberedChange all[] = {
        { 3, { ChangeKinds::Replace, a, bytes, source } },
        { 4, { ChangeKinds::ReplaceBody, a, bytes, source } },
        { 5, { ChangeKinds::ReplaceBody, image.raw('A'), bytes, UString() } },
        { 7, { ChangeKinds::InsertBefore, a, bytes, source } },
        { 8, { ChangeKinds::Remove, a, UByteArray(), UString() } },
        { 9, { ChangeKinds::Keep, a, UByteArray(), UString() } },
    };
    const std::vector<NumberedChange> changes(all, all + sizeof(all) / sizeof(all[0]));
    const std::string place = " (0.0.0 at 48h) | at 0.0.0 at 48h | change ";
    const std::string changesText = "Changes | \n"
                                    "  Replace | "
        + name
        + " with new file.ffs"
        + place
        + "3\n  Replace | the body of "
        + name
        + " with new file.ffs"
        + place
        + "4\n  Patch | "
        + raw
        + " (0.0.0.0 at 60h) | at 0.0.0.0 at 60h | change 5\n  Insert | new file.ffs before "
        + name
        + place
        + "7\n  Remove | "
        + name
        + place
        + "8\n  Keep | "
        + name
        + " in place"
        + place
        + "9\n";
    CHECK(reportText(image.model, reportOf(image.model, changes, BuildOutcome())) == changesText);

    BuildOutcome refused = savedOutcome();
    refused.refusals.push_back(
        refusalWith("The volume lacks 10h bytes", "The last file has to stay", "Remove a file"));
    refused.refusals[0].inTheWay.index = image.file('B');
    refused.refusals.push_back(refusalWith("The data can't be\npacked again", "", ""));
    CHECK(reportText(image.model, reportOf(image.model, changes, refused))
          == "What is in the way | \n"
             "  Refused | The volume lacks 10h bytes\n"
             "    In the way | The last file has to stay | at 0.0.1 at 88h\n"
             "    Way out | Remove a file\n"
             "  Refused | The data can't be?packed again\n"
              + changesText);

    BuildOutcome asking = savedOutcome();
    BuildQuestion question = { RiskKinds::BrokenHash, UString("A hash breaks"), std::vector<OutcomeLine>() };
    question.items.push_back(lineWith("The hash of the volume"));
    question.items[0].index = a;
    question.items.push_back(lineWith("The hash of the image"));
    asking.questions.push_back(question);
    asking.notes.push_back(lineWith("A file moved"));
    CHECK(reportText(image.model, reportOf(image.model, changes, asking))
          == changesText
              + "What this leads to | \n"
                "  Asks on saving | A hash breaks\n"
                "     | The hash of the volume | at 0.0.0 at 48h\n"
                "     | The hash of the image\n"
                "  Note | A file moved\n");
    CHECK(reportOf(image.model, std::vector<NumberedChange>(), BuildOutcome()).empty());
}

TEST_CASE("A log file tells the image, the changes and what became of them, also without a new image")
{
    const Parsed image(volumeOf(fileWith('A', 0x20), fileWith('B', 0x20)));
    const ImageChange change = { ChangeKinds::ReplaceBody, image.raw('A'), toBytes(std::string(0x20, 'Z')),
                                 UString("folder/z.bin") };
    const std::vector<ImageChange> changes(1, change);
    BuildOutcome outcome = tryChanges(image.image(), changes);
    REQUIRE(outcome.canBeSaved());
    const std::vector<UINT8> none;
    const std::vector<UString> skipped(1, UString("Line 2: Nothing fits"));
    const std::string name = str(nameOf(image.model, image.raw('A')));
    const std::string text = logFileText("Tool 1.0", image.image(), changes, outcome, none, skipped);
    CHECK(text.find("Tool 1.0\nImage SHA-256: "
                    + sha256Text(image.bytes)
                    + "\nNew image SHA-256: "
                    + sha256Text(outcome.image)
                    + "\n\nNot applied\n  Line 2: Nothing fits\nChanges\n  Replace the body of "
                    + name
                    + " with z.bin (0.0.0.0 at 60h)\n")
          == 0);
    CHECK(text.find("What was done\n  [0.0.0.0] " + name + ": Body replaced\n") != std::string::npos);

    outcome.refusals.push_back(refusalWith("The volume lacks 10h bytes", "", ""));
    const std::string refused =
        logFileText("Tool 1.0", image.image(), changes, outcome, none, std::vector<UString>());
    CHECK(refused.find("Tool 1.0\nImage SHA-256: " + sha256Text(image.bytes) + "\nNew image: none\n\nChanges\n")
          == 0);
    CHECK(refused.find("What they lead to\n  Refused: The volume lacks 10h bytes\n") != std::string::npos);
}

TEST_CASE("A remark on a line lists the items it can mean, with the words that choose them")
{
    const Parsed image(volumeOf(fileWith('A', 0x20), fileWith('A', 0x30)));
    const std::vector<UModelIndex> files = childrenOf(image.model, image.model.parent(image.file('A')));
    ListRemark remark = { 3, UString("Two\nitems fit"), std::vector<UModelIndex>() };
    CHECK(joined(remarkToText(image.model, remark, true)) == "Line 3: Two?items fit\n");
    CHECK(joined(remarkToText(image.model, remark, false)) == "Two?items fit\n");
    remark.matches.assign(files.begin(), files.begin() + 2);
    const std::string name = str(nameOf(image.model, files[0]));
    CHECK(joined(remarkToText(image.model, remark, true))
          == "Line 3: Two?items fit\n  1/2  " + name + " (0.0.0 at 48h)\n  2/2  " + name + " (0.0.1 at 88h)\n");
    remark.line = 0; // About the list as a whole
    remark.matches.clear();
    CHECK(joined(remarkToText(image.model, remark, true)) == "Two?items fit\n");
}

TEST_CASE("The copies of an item are told with their places, the chosen one first")
{
    const std::string a = fileWith('A', 0x20);
    const Parsed image(
        volumeOf(a, fileWith('B', 0x20)) + volumeOf(a, fileWith('A', 0x30)) + volumeOf(fileWith('C', 0x20), a));
    const UModelIndex root = image.model.index(0, 0);
    const UModelIndex second = image.model.index(0, 0, image.model.index(1, 0, root));
    const ItemCopies copies = copiesOf(image.model, second);
    REQUIRE(copies.same.size() == 2);
    REQUIRE(copies.others.size() == 1);
    const std::string name = str(image.model.name(second));
    CHECK(joined(copiesToText(image.model, second, copies))
          == name
              + " is in the image 3 times with the same contents:\n"
              + "  "
              + str(positionOf(image.model, second))
              + " (the one you chose)\n"
              + "  "
              + str(positionOf(image.model, copies.same[0]))
              + "\n"
              + "  "
              + str(positionOf(image.model, copies.same[1]))
              + "\n"
              + "1 file with the same GUID has other contents and stays as it is:\n"
              + "  "
              + str(positionOf(image.model, copies.others[0]))
              + "\n");

    ItemCopies many;
    many.same.assign(12, copies.same[0]);
    many.others.assign(2, copies.others[0]);
    const std::vector<UString> lines = copiesToText(image.model, second, many);
    REQUIRE(lines.size() == 15);
    CHECK(str(lines[0]) == name + " is in the image 13 times with the same contents:");
    CHECK(str(lines[11]) == "  and 3 more");
    CHECK(str(lines[12]) == "2 files with the same GUID have other contents and stay as they are:");
}

TEST_CASE("A long text for a message is cut behind its first lines")
{
    const std::vector<UString> lines(4, UString("one"));
    CHECK(joined(firstLines(lines, 4)) == "one\none\none\none\n");
    CHECK(joined(firstLines(lines, 3)) == "one\none\nand 2 more lines\n");
}

TEST_CASE("A line end in a text from the image starts no line in the texts about a build")
{
    BuildOutcome outcome;
    outcome.notes.push_back(lineWith("A file\nRefused: moved"));
    CHECK(joined(outcomeToText(outcome, std::vector<UINT8>())) == "Note: A file?Refused: moved\n");
}

TEST_CASE("A line of the build log names its item and the reason")
{
    // The first build corrects the checksum of the data. Only a checksum that was right names what changed it
    const Parsed first(volumeOf(fileWith('A', 0x20, FFS_ATTRIB_CHECKSUM), fileWith('B', 0x20)));
    std::string changed;
    REQUIRE(built(first, replacing(first.raw('A'), std::string(0x20, 'D'), true), changed).error == 0);
    const Parsed image(changed);
    std::vector<BuildLogEntry> log;
    const ItemChanges changes = replacing(image.raw('A'), std::string(0x20, 'C'), true);
    REQUIRE(built(image, changes, changed, &log).error == ReplaceErrors::None);
    const std::vector<UString> lines = buildLogToText(image.model, log);
    REQUIRE(lines.size() == log.size());
    const std::string text = joined(lines);
    CAPTURE(text);
    const std::string section = "[0.0.0.0] " + str(nameOf(image.model, image.raw('A'))) + ": Body replaced\n";
    CHECK(text.find(section) != std::string::npos);
    CHECK(text.find("[0.0.0] " + str(nameOf(image.model, image.file('A'))) + ": ") != std::string::npos);
    CHECK(text.find(", as [0.0.0.0] changed\n") != std::string::npos);
}

TEST_CASE("The reasons of an entry are told by what became of it")
{
    const Parsed image(volumeOf(fileWith('A', 0x20), fileWith('B', 0x20)));
    BuildLogEntry entry = { };
    entry.index = image.file('A');
    CHECK(str(causesToText(entry)).empty());
    entry.causes.push_back(image.file('B'));
    entry.causes.push_back(image.raw('B'));
    entry.result = BuildResults::Changed;
    CHECK(str(causesToText(entry)) == ", as [0.0.1], [0.0.1.0] changed");
    entry.result = BuildResults::Kept;
    CHECK(str(causesToText(entry)) == ", covered by [0.0.1], [0.0.1.0]");
    entry.result = BuildResults::Copied;
    CHECK(str(causesToText(entry)) == ", covered by [0.0.1], [0.0.1.0]");
    entry.result = BuildResults::Stays;
    CHECK(str(causesToText(entry)) == ": [0.0.1], [0.0.1.0]");
}

TEST_SUITE_END();

}
