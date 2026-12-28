/* utef_changes_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Tests of lists of changes in UTEF.
 */

#include <algorithm>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "../../common/buildreport.h"
#include "../../common/changelist.h"
#include "../../common/formats/uefi/uefi_section.h"
#include "../../common/listfiles.h"
#include "../../common/listresolver.h"
#include "../../common/types.h"
#include "../../common/utef/changes.h"
#include "../../common/utef/json.h"
#include "../../common/utef/places.h"
#include "../../common/utility.h"
#include "image_helpers.h"
#include "parsed_image.h"
#include "unit_tests.h"

namespace {

TEST_SUITE_BEGIN("UTEF changes");

static const size_t exampleImageSize = 0x1000;
static const size_t driverSize = 0x100;
static const char* const startLine =
    "{\"kind\":\"start\",\"format\":\"utef\",\"version\":1,\"content\":\"changes\"}\n";
static const char* const endLine = "{\"kind\":\"end\"}\n";

static std::string contentOf(const std::string & name)
{
    std::ifstream file(std::string(UEFITOOL_UTEF_EXAMPLES) + "/" + name, std::ios::binary);
    REQUIRE(file.good());
    return std::string((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
}

static std::string textsOf(const std::vector<ListRemark> & remarks)
{
    std::string text;
    for (const ListRemark & remark : remarks)
        text += std::to_string(remark.line) + " " + str(remark.text) + "\n";
    return text;
}

struct ReadList {
    ChangeList list;
    std::vector<ListRemark> problems;
    std::vector<ListRemark> notes;
    bool isRight;
    explicit ReadList(const std::string & text) : isRight(readChangeList(toBytes(text), list, problems, notes))
    {
        CHECK(isRight == problems.empty());
    }
};

// What a list with this one line is refused for, or nothing
static std::string problemOf(const std::string & line)
{
    const std::string problems = textsOf(ReadList(startLine + line + "\n" + endLine).problems);
    CHECK((problems.empty() || problems.compare(0, 2, "2 ") == 0));
    return problems;
}

static bool holds(const std::string & text, const std::string & part)
{
    return text.find(part) != std::string::npos;
}

TEST_CASE("the changes of the example mean items of its image")
{
    const Parsed parsed(contentOf("tree.utef.data").substr(0, exampleImageSize));
    const ReadList read(contentOf("changes.utef"));
    CHECK(textsOf(read.problems) == "");
    const std::vector<ChangeLine> & lines = read.list.lines;
    REQUIRE(lines.size() == 8);
    const UINT8 kinds[] = { ChangeKinds::ReplaceBody,
                            ChangeKinds::ReplaceBody,
                            ChangeKinds::InsertBehind,
                            ChangeKinds::InsertInto,
                            ChangeKinds::Remove,
                            ChangeKinds::Keep,
                            0,
                            0 };
    const UINT8 types[] = { Types::Section, Types::Section, Types::File,   Types::Volume,
                            Types::Section, Types::File,    Types::Section };
    // The last line patches a section of a type that the file doesn't have
    CHECK(matchesOf(parsed.model, lines[7].item).empty());
    for (size_t i = 0; i + 1 < lines.size(); i++) {
        CAPTURE(i);
        CHECK(lines[i].line == i + 2);
        CHECK(lines[i].kind == kinds[i]);
        const std::vector<UModelIndex> matches = matchesOf(parsed.model, lines[i].item);
        REQUIRE(matches.size() == 1);
        CHECK(parsed.model.type(matches[0]) == types[i]);
    }
    CHECK(lines[0].bytes.size() == 32);
    CHECK((UINT8)lines[0].bytes.at(0) == 0x20);
    CHECK(lines[0].file.isEmpty());
    CHECK(str(lines[1].file) == "ExampleDxe.efi");
    CHECK(str(lines[3].file) == "new files/Another.ffs");
    CHECK(lines[3].item.which == 1);
    CHECK(lines[3].item.count == 1);
    CHECK(lines[4].item.isAll);
    REQUIRE(lines[6].patches.size() == 2);
    CHECK(patchToText(lines[6].patches[0]) == "P:526177:726177");
    CHECK(patchToText(lines[6].patches[1]) == "O:4:4.");
    CHECK(read.list.imageHash == hashOf(TCG_HASH_ALGORITHM_ID_SHA256, parsed.bytes));
}

TEST_CASE("each wrong list of the examples is refused for its own reason")
{
    const Parsed parsed(contentOf("tree.utef.data").substr(0, exampleImageSize));
    const struct {
        const char* name;
        const char* reason;
    } cases[] = {
        { "no_such_item", "2 000000A6-1111-4111-8111-0000000000A6 file isn't in the image" },
        { "other_count", "2 Only one item fits" },
        { "other_guid", "2 the file at 220h isn't in the image" },
        { "other_size", "2 the file at 220h isn't in the image" },
        { "other_type", "2 the padding at 220h isn't in the image" },
        { "unknown_field_in_item", "2 The field \"only_if\" isn't known here" },
        { "unknown_field_in_start", "1 The field \"only_if\" isn't known here" },
        { "unknown_field", "2 The field \"only_if\" isn't known here" },
        { "unknown_kind", "2 A list can't have a line of the kind \"condition\"" },
        { "unknown_name", "2 The field \"do\" has a wrong value" },
        { "without_image", "2 An item can be named by its place only" },
        { "patch_of_a_file", "2 Only the bytes of a section can be patched" },
        { "patch_of_a_volume", "2 Only the bytes of a section can be patched" },
        { "patch_of_no_section", "2 000000A7-1111-4111-8111-0000000000A7 10 isn't in the image" },
        { "exit_without_code", "2 The field \"exit\" has a wrong value" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        const std::string name = std::string("refused/changes_") + cases[i].name + ".utef";
        CAPTURE(name);
        const ReadList read(contentOf(name));
        std::vector<ListRemark> problems = read.problems;
        if (read.isRight) {
            const std::vector<UByteArray> files(read.list.lines.size());
            const ResolvedList resolved = resolveChangeList(parsed.image(), read.list, files);
            CHECK(resolved.changes.empty());
            problems = resolved.problems;
        }
        const std::string texts = textsOf(problems);
        CAPTURE(texts);
        CHECK(texts.find(cases[i].reason) == 0);
        CHECK(problems.size() == 1);
    }
}

// Whether vectors.json says about a file that it is one list and no more, which every reader takes
static bool isOneList(const JsonValue & says)
{
    size_t count = 0;
    for (const JsonValue & answer : says.items) {
        const JsonValue* const accepted = answer.field("accepted"); // Not there for what stands behind the streams
        const JsonValue* const content = answer.field("content");
        if (accepted && (!content || content->text != "changes"))
            return false;
        count += accepted != NULL;
    }
    return count == 1;
}

// The paths of the items that each line means, as vectors.json has them
static std::string foundIn(const JsonValue & answer)
{
    std::string text;
    for (const JsonValue & line : answer.field("found")->items) {
        text += std::to_string(line.field("line")->number) + ":";
        for (const JsonValue & path : line.field("items")->items)
            text += " " + path.text;
        text += "\n";
    }
    return text;
}

static std::string foundIn(const TreeModel & model, const ChangeList & list)
{
    std::string text;
    for (const ChangeLine & line : list.lines) {
        text += std::to_string(line.line) + ":";
        for (const UModelIndex & index : matchesOf(model, line.item))
            text += " " + rowsTo(model, index);
        text += "\n";
    }
    return text;
}

static bool canBeApplied(const Parsed & parsed, const ChangeList & list)
{
    std::vector<UByteArray> files;
    for (const ChangeLine & line : list.lines)
        files.push_back(line.bytes);
    return resolveChangeList(parsed.image(), list, files).problems.empty();
}

TEST_CASE("every example is taken or refused as vectors.json says")
{
    const Parsed parsed(contentOf("tree.utef.data").substr(0, exampleImageSize));
    std::string text = contentOf("../vectors.json");
    std::replace(text.begin(), text.end(), '\n', ' ');
    JsonValue vectors;
    std::string problem;
    REQUIRE(readJson(text.substr(0, text.rfind('}') + 1), vectors, problem));
    size_t taken = 0;
    size_t applied = 0;
    for (size_t i = 0; i < vectors.items.size(); i++) {
        CAPTURE(vectors.names[i]);
        const JsonValue & says = *vectors.items[i].field("says");
        const JsonValue* const tree = vectors.items[i].field("tree");
        const bool isOfImage = tree && tree->text == "tree.utef" && !vectors.items[i].field("no-image");
        ChangeList list;
        std::vector<ListRemark> problems;
        std::vector<ListRemark> notes;
        const bool isTaken = readUtefChanges(toBytes(contentOf(vectors.names[i])), list, problems, notes);
        if (isOneList(says)) {
            CHECK(textsOf(problems) == "");
            CHECK(notes.size() == says.items.size() - 1);
            if (isOfImage)
                CHECK(foundIn(parsed.model, list) == foundIn(says.items[0]));
            taken++;
        }
        // Some are only wrong for a certain image. Of the other trees there is none that the parser knows
        else if (isTaken && (!tree || isOfImage)) {
            CHECK_FALSE(canBeApplied(parsed, list));
            applied++;
        }
    }
    CHECK(taken > 10);
    CHECK(applied > 5);
}

// The first line of a list, with one of the two fields that name its program
static std::string startWith(const std::string & field)
{
    return "{\"kind\":\"start\",\"format\":\"utef\",\"version\":1,\"content\":\"changes\",\""
        + field
        + "\":\"1\"}\n";
}

TEST_CASE("a stream that isn't a whole list of changes is refused")
{
    const std::string start = startLine;
    const std::string endLine = "{\"kind\":\"end\"}\n";
    const std::string change =
        "{\"kind\":\"change\",\"do\":\"keep\",\"item\":{\"guid\":\"" + guidOf('A') + "\"}}\n";
    CHECK(textsOf(ReadList(start + change + endLine).problems) == "");
    const struct {
        std::string text;
        const char* reason;
    } cases[] = {
        { start + change, "2 The list has no end" },
        { start + change + "{\"kind\":\"end\"}", "3 The line has no line feed at its end" },
        { start + start + endLine, "2 Another list begins in front of the end" },
        { start + change + endLine + start + endLine, "0 The file has several lists in it" },
        { change + endLine, "1 The list doesn't begin with a line of the kind" },
        { start + "\n" + endLine, "2 The line doesn't begin with {" },
        { start + " " + change + endLine, "2 The line doesn't begin with {" },
        { start + change.substr(0, change.size() - 1) + "\r\n" + endLine, "2 The line has a carriage return" },
        { start + change + endLine.substr(0, 14) + "\r\n", "3 The line has a carriage return" },
        { start + "{\"kind\":\"problem\",\"text\":\"No\\u001b file\"}\n" + endLine,
          "2 The program that wrote the list couldn't finish it: No\xEF\xBF\xBD file" },
        { start + change + "{\"kind\":\"problem\",\"text\":\"No file\"}\n" + endLine,
          "3 A line of the kind \"problem\" stands only behind the first one" },
        { start + "{\"kind\":\"end\",\"exit\":\"done\"}\n", "2 The field \"exit\" has a wrong value" },
        { start + "{\"kind\":\"end\",\"exit_code\":0}\n", "2 The field \"exit_code\" stands only beside" },
        { start + "{\"kind\":\"message\"}\n" + endLine, "2 A list can't have a line of the kind \"message\"" },
        { start + "{\"kind\":\"change\",\"x-a\":1,\"x-a\":1}\n" + endLine, "2 field \"x-a\" is there twice" },
        { "{\"kind\":\"start\",\"format\":1e2}\n" + change + endLine, "1 a number isn't whole" },
        { start + "{\"a\":\"" + std::string(0x100000, 'a') + "\"}\n" + endLine, "2 The line has more than" },
        { "{}\n" + std::string(endLine), "1 The field \"kind\" is missing" },
        { "{\"kind\":\"start\",\"format\":\"utef\",\"version\":2,\"content\":\"changes\"}\n" + change + endLine,
          "1 The list has a version" },
        { "{\"kind\":\"start\",\"format\":\"other\",\"version\":1,\"content\":\"changes\"}\n" + change + endLine,
          "1 The format" },
        { startWith("program") + change + endLine,
          "1 The fields \"program\" and \"program_version\" stand only together" },
        { startWith("program_version") + change + endLine,
          "1 The fields \"program\" and \"program_version\" stand only together" },
        { contentOf("tree.utef"), "1 The file has no changes in it" },
        { start + "[]\n" + endLine, "2 The line doesn't begin with {" },
        { start + change + "{\"kind\":\"end\",\"exit\":\"wrong-file\"}\n",
          "3 The program that wrote the list didn't finish it" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const ReadList read(cases[i].text);
        CHECK(textsOf(read.problems).find(cases[i].reason) == 0);
        CHECK(read.problems.size() == 1);
    }
}

static std::string imageStart(const UINT64 size)
{
    return "{\"kind\":\"start\",\"format\":\"utef\",\"version\":1,\"content\":\"changes\",\"image\":{\"sha256\":\""
        + std::string(64, 'a')
        + "\",\"size\":"
        + std::to_string(size)
        + "}}\n";
}

TEST_CASE("a line with wrong JSON or over a limit begins and ends no list, and one with a wrong value does")
{
    const std::string whole = std::string(startLine) + "{\"kind\":\"end\"}\n";
    const std::string brokenStart = "{\"kind\":\"start\",\"version\":1e2}\n";
    const std::string brokenEnd = "{\"kind\":\"end\",\"x-a\":1,\"x-a\":1}\n";
    const std::string wrongStart = "{\"kind\":\"start\",\"version\":0}\n";
    const std::string wrongEnd = "{\"kind\":\"end\",\"exit\":5}\n";
    const std::string openStart = "{\"kind\":\"start\",\"x-a\":";
    const std::string deepStart = openStart + std::string(64, '[') + std::string(64, ']') + "}\n";
    const std::string longStart = openStart + '"' + std::string(0x100000, 'a') + "\"}\n";
    const struct {
        std::string text;
        std::vector<std::string> problems;
    } cases[] = {
        { whole + brokenStart + whole, { } }, // Nothing behind such a line is read
        { whole + deepStart + whole, { } },
        { whole + longStart + whole, { } },
        { whole + wrongStart, { "0 The file has several lists" } },
        { startLine + brokenEnd + whole, { "2 field \"x-a\" is there twice", "3 Another list begins in front" } },
        { startLine + wrongEnd + whole,
          { "2 The field \"exit\" has a wrong value", "0 The file has several lists" } },
        { brokenStart + whole, { "1 a number isn't whole", "2 Another list begins in front" } },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const ReadList read(cases[i].text);
        CAPTURE(textsOf(read.problems));
        REQUIRE(read.problems.size() == cases[i].problems.size());
        for (size_t k = 0; k < read.problems.size(); k++)
            CHECK(textsOf(std::vector<ListRemark>(1, read.problems[k])).find(cases[i].problems[k]) == 0);
        CHECK(read.notes.empty() != cases[i].problems.empty());
    }
}

TEST_CASE("what stands behind a whole list is a note, and the list is known by its own bytes")
{
    const std::string whole = std::string(startLine) + endLine;
    // Only a start right behind the end begins another list
    const std::string another = std::string("\r\n") + startLine;
    for (const std::string & behind : { std::string("x"), std::string("\n"), another }) {
        CAPTURE(behind);
        const ReadList read(whole + behind);
        CHECK(textsOf(read.problems) == "");
        CHECK(textsOf(read.notes) == "0 What stands behind the end of the list isn't read\n");
        CHECK(read.list.streamSize == whole.size());
        CHECK(read.list.startCount == 1);
    }
    CHECK(ReadList(whole + startLine).list.startCount == 2);
    CHECK(ReadList(std::string(startLine) + whole).list.startCount == 1);
    CHECK(ReadList(whole).list.isUtef);
    CHECK(ReadList(whole).notes.empty());
    CHECK(ReadList(startLine).list.streamSize == 0);
}

TEST_CASE("lines that no start begins are no stream, so they have no size as one")
{
    const std::string whole = std::string(startLine) + endLine;
    for (const std::string & text : { std::string(endLine), endLine + whole, "{}\n" + whole, "{\n" + whole }) {
        CAPTURE(text);
        const ReadList read(text);
        CHECK(read.list.isUtef);
        CHECK_FALSE(read.problems.empty());
        CHECK(read.list.streamSize == 0);
    }
}

TEST_CASE("an item can be named by a place that is in the image")
{
    const struct {
        const char* place;
        const char* problem;
    } cases[] = {
        { "[{\"at\":0,\"size\":100}]", "" },
        { "[{\"at\":100,\"size\":0}]", "" },
        { "[{\"at\":1,\"size\":100}]", "beyond the end of the image" },
        { "[{\"at\":9007199254740991,\"size\":9007199254740991}]", "beyond the end of the image" },
        { "[{\"at\":0,\"size\":1},{\"at\":9007199254740991,\"size\":1}]", "" },
        { "[{\"at\":0,\"size\":1,\"of\":1}]", "\"of\" isn't known here" },
        { "[1]", "\"place\" has a wrong value" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(cases[i].place);
        const std::string line = "{\"kind\":\"change\",\"do\":\"keep\",\"item\":{\"type\":\"file\",\"place\":"
            + std::string(cases[i].place)
            + "}}\n";
        const std::string problem = textsOf(ReadList(imageStart(100) + line + endLine).problems);
        CHECK(problem.empty() == (cases[i].problem[0] == 0));
        CHECK(holds(problem, cases[i].problem));
    }
    std::string range = "{\"at\":0,\"size\":1}";
    std::string ranges = range;
    for (int i = 1; i < 32; i++)
        ranges += "," + range;
    const std::string front = "{\"kind\":\"change\",\"do\":\"keep\",\"item\":{\"type\":\"file\",\"place\":[";
    CHECK(ReadList(imageStart(100) + front + ranges + "]}}\n" + endLine).isRight);
    CHECK_FALSE(ReadList(imageStart(100) + front + ranges + "," + range + "]}}\n" + endLine).isRight);
    CHECK(ReadList(imageStart(0x100000000ULL) + endLine).isRight);
    CHECK_FALSE(ReadList(imageStart(0x100000001ULL) + endLine).isRight);
}

TEST_CASE("a list has only so many patches, which look for only so many bytes")
{
    const std::string item = "{\"kind\":\"change\",\"do\":\"patch\",\"item\":{\"guid\":\""
        + guidOf('A')
        + "\",\"number\":25},\"patches\":[";
    const auto lineWith = [&](const size_t count, const std::string & patch) {
        std::string patches = patch;
        for (size_t i = 1; i < count; i++)
            patches += "," + patch;
        return item + patches + "]}\n";
    };
    const auto listWith = [&](const size_t lines, const std::string & line) {
        std::string text = startLine;
        for (size_t i = 0; i < lines; i++)
            text += line;
        return text + endLine;
    };
    const std::string atOffset = "{\"offset\":0,\"write\":\"00\"}";
    const auto lookingFor = [&](const size_t size) {
        return "{\"write\":\"00\",\"find\":\"" + std::string(2 * size, 'a') + "\"}";
    };
    CHECK(ReadList(listWith(64, lineWith(64, atOffset))).isRight);
    CHECK(textsOf(ReadList(listWith(1, lineWith(65, atOffset))).problems)
          == "2 The change has more than 64 patches\n");
    CHECK(textsOf(ReadList(listWith(65, lineWith(64, atOffset))).problems)
          == "66 The list has more than 4096 patches\n");
    CHECK(ReadList(listWith(4, lineWith(64, lookingFor(4096)))).isRight);
    CHECK(textsOf(ReadList(listWith(1, lineWith(1, lookingFor(4097)))).problems)
          == "2 A patch looks for more than 4096 bytes\n");
    CHECK(holds(textsOf(ReadList(listWith(5, lineWith(64, lookingFor(4096)))).problems),
                "6 The patches of the list"));
}

TEST_CASE("a list for another size than that of the image is refused")
{
    const Parsed parsed(volumeOf(fileWith('A', driverSize), fileWith('B', driverSize)));
    const std::string hash = sha256Text(parsed.bytes);
    const std::string line =
        "{\"kind\":\"change\",\"do\":\"remove\",\"item\":{\"guid\":\"" + guidOf('A') + "\"}}\n";
    for (const int more : { 0, 1 }) {
        std::string problem;
        if (more > 0)
            problem = "1 The list names the SHA-256 of this image, but another size\n";
        std::string start = imageStart((UINT64)(parsed.bytes.size() + more));
        start.replace(start.find(std::string(64, 'a')), 64, hash);
        const ReadList read(start + line + endLine);
        REQUIRE(read.isRight);
        const ResolvedList resolved = resolveChangeList(parsed.image(), read.list, std::vector<UByteArray>(1));
        CHECK(textsOf(resolved.problems) == problem);
    }
}

TEST_CASE("the work of all patches that look for something is limited, for a list that can come from anywhere")
{
    ChangeList list;
    const Parsed parsed(volumeOf(fileWith('A', 0x8000), padFile(0x200)));
    ChangeLine line;
    line.line = 2;
    line.item.kind = ItemSpecKinds::Section;
    REQUIRE(ustringToGuid(uFromUtf8(guidOf('A')), line.item.guid));
    line.item.sectionType = EFI_SECTION_RAW;
    BytePatch patch = { };
    patch.isPattern = true;
    patch.find = uFromUtf8(std::string(2 * 4096, 'f'));
    patch.replace = UString("00");
    line.patches.assign(64, patch);
    list.lines.assign(9, line); // Each has 8000h bytes to look through 64 times for 1000h, which makes 2^33
    list.isUtef = true;
    const std::vector<UByteArray> files(list.lines.size());
    const std::string tooMuch = "2 The patches of the list have too much to look for in this image\n";
    CHECK(holds(textsOf(resolveChangeList(parsed.image(), list, files).problems), tooMuch));
    list.lines.resize(7);
    CHECK_FALSE(holds(textsOf(resolveChangeList(parsed.image(), list, files).problems), tooMuch));
    list.lines.resize(9, line);
    list.isUtef = false;
    CHECK_FALSE(holds(textsOf(resolveChangeList(parsed.image(), list, files).problems), tooMuch));
}

TEST_CASE("a line with a wrong or missing field is refused")
{
    const std::string file = "\"item\":{\"guid\":\"" + guidOf('A') + "\"}";
    const std::string keep = "{\"kind\":\"change\",\"do\":\"keep\",\"item\":";
    const std::string patch =
        "{\"kind\":\"change\",\"do\":\"patch\",\"item\":{\"guid\":\"" + guidOf('A') + "\",\"number\":25},";
    const std::string replace = "{\"kind\":\"change\",\"do\":\"replace\"," + file;
    const struct {
        std::string line;
        const char* reason; // Empty for a line that is right
    } cases[] = {
        { keep + "{\"guid\":\"" + guidOf('A') + "\",\"x-why\":true},\"x-by\":\"me\"}", "" },
        { keep + "{\"region\":\"me\"}}", "" },
        { keep + "{\"microcode\":\"0x906ea\",\"which\":\"2/3\"}}", "" },
        { keep + "{\"region\":\"unknown\"}}", "\"region\" has a wrong value" },
        { keep + "{\"region\":\"ME\"}}", "\"region\" has a wrong value" },
        { keep + "{\"microcode\":\"906EA\"}}", "\"microcode\" has a wrong value" },
        { keep + "{\"microcode\":\"0x0906ea\"}}", "\"microcode\" has a wrong value" },
        { keep + "{\"microcode\":\"0xffffffffffffffff\"}}", "" }, // Right, though no update has it
        { keep + "{\"microcode\":\"0x10000000000000000\"}}", "\"microcode\" has a wrong value" },
        { keep + "{\"volume\":\"8c8ce578-8a3d-4f1c-9935-896185c32dd3\"}}", "\"volume\" has a wrong value" },
        { keep + "{\"region\":\"me\",\"volume\":\"" + guidOf('A') + "\"}}",
          "\"region\" isn't known here, and could be a condition" },
        { keep + "{\"region\":\"me\",\"which\":\"any\"}}", "\"which\" has a wrong value" },
        { keep + "{\"region\":\"me\",\"which\":\"3/2\"}}", "\"which\" has a wrong value" },
        { keep + "{\"region\":\"me\",\"which\":\"0/2\"}}", "\"which\" has a wrong value" },
        { keep + "{\"region\":\"me\",\"which\":\"02/3\"}}", "\"which\" has a wrong value" },
        { keep + "{\"region\":\"me\",\"which\":\"1/9007199254740992\"}}", "\"which\" has a wrong value" },
        { keep + "{\"region\":\"me\",\"which\":\"1/9007199254740991\"}}", "" },
        { keep + "{\"region\":\"me\",\"which\":{\"number\":1,\"of\":1}}}", "\"which\" has a wrong value" },
        { keep + "{\"guid\":\"" + guidOf('A') + "\",\"section\":16}}", "\"section\" isn't known here" },
        { keep + "{\"guid\":\"" + guidOf('A') + "\",\"number\":256}}", "\"number\" has a wrong value" },
        { keep + "{\"number\":16}}", "nothing that names the item" },
        { keep + "{}}", "nothing that names the item" },
        { keep + "null}", "\"item\" has a wrong value" },
        { keep + "\"me\"}", "\"item\" has a wrong value" },
        { "{\"kind\":\"change\",\"do\":\"keep\"}", "\"item\" is missing" },
        { "{\"kind\":\"change\"," + file + "}", "\"do\" is missing" },
        { "{\"kind\":\"change\",\"do\":\"keep\"," + file + ",\"bytes\":\"00\"}", "\"bytes\" isn't known here" },
        { "{\"kind\":\"change\",\"do\":\"insert\"," + file + ",\"bytes\":\"00\"}", "\"position\" is missing" },
        { "{\"kind\":\"change\",\"do\":\"insert\",\"position\":\"over\"," + file + ",\"bytes\":\"00\"}",
          "\"position\" has a wrong value" },
        { replace + ",\"bytes\":\"0f\"}", "" },
        { replace + "}", "either in \"file\" or in \"bytes\"" },
        { replace + ",\"file\":\"a\",\"bytes\":\"00\"}", "either in \"file\" or in \"bytes\"" },
        { replace + ",\"file\":\"\"}", "\"file\" has a wrong value" },
        { replace + ",\"file\":\"a\\u0001\"}", "The name of the file a\xEF\xBF\xBD has a character" },
        { replace + ",\"file\":\"../a\"}", "The name of the file ../a has a part that leads to no other folder" },
        { replace + ",\"file\":\"a\",\"size\":4294967296}", "" },
        { replace + ",\"file\":\"a\",\"size\":4294967297}", "\"size\" has a wrong value" },
        { replace + ",\"file\":\"a\",\"sha256\":\"" + std::string(64, 'a') + "\"}", "" },
        { replace + ",\"file\":\"a\",\"sha256\":\"" + std::string(64, 'A') + "\"}",
          "\"sha256\" has a wrong value" },
        { replace + ",\"bytes\":\"00\",\"size\":1}", "\"size\" isn't known here" },
        { replace + ",\"bytes\":\"00\",\"x-why\":[null,\"\",[]]}", "" },
        { replace + ",\"bytes\":\"0\"}", "\"bytes\" has a wrong value" },
        { replace + ",\"bytes\":\"0F\"}", "\"bytes\" has a wrong value" },
        { replace + ",\"bytes\":\"0.\"}", "\"bytes\" has a wrong value" },
        { replace + ",\"bytes\":\"00\",\"part\":\"header\"}", "\"part\" has a wrong value" },
        { patch + "\"patches\":[{\"find\":\"0.\",\"write\":\"..\"},{\"offset\":0,\"write\":\"00\"}]}", "" },
        { patch + "\"patches\":[]}", "\"patches\" has a wrong value" },
        { patch + "\"patches\":[1]}", "\"patches\" has a wrong value" },
        { patch + "\"patches\":[{\"find\":\"00\"}]}", "\"write\" is missing" },
        { patch + "\"patches\":[{\"write\":\"00\"}]}", "either \"find\" or \"offset\"" },
        { patch + "\"patches\":[{\"find\":\"00\",\"offset\":0,\"write\":\"00\"}]}",
          "either \"find\" or \"offset\"" },
        { patch + "\"patches\":[{\"at\":0,\"write\":\"00\"}]}", "either \"find\" or \"offset\"" },
        { patch + "\"patches\":[{\"offset\":9007199254740991,\"write\":\"00\"}]}", "" },
        { "{\"kind\":\"change\",\"do\":\"patch\"," + file + ",\"patches\":[{\"offset\":0,\"write\":\"00\"}]}",
          "Only the bytes of a section" },
        { keep + "{\"path\":\"0.1\"}}", "can't be named by its path alone" },
        { keep + "{\"place\":[{\"at\":1,\"size\":2}],\"type\":\"file\",\"path\":\"0.01\"}}",
          "\"path\" has a wrong value" },
        { keep + "{\"place\":[{\"at\":1,\"size\":2}],\"type\":\"file\"}}", "only in a list that names its image" },
        { keep + "{\"place\":[{\"at\":1,\"size\":2}]}}", "\"type\" is missing" },
        { keep + "{\"place\":[{\"at\":1}],\"type\":\"file\"}}", "\"size\" is missing" },
        { keep + "{\"place\":[{\"at\":1,\"size\":2}],\"type\":\"drawer\"}}", "\"type\" has a wrong value" },
        { keep + "{\"place\":[{\"at\":1,\"size\":2}],\"type\":\"file\",\"which\":\"all\"}}",
          "only in a list that names its image" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        CAPTURE(cases[i].line);
        const std::string problem = problemOf(cases[i].line);
        CHECK(problem.empty() == (cases[i].reason[0] == 0));
        CHECK(holds(problem, cases[i].reason));
    }
}

TEST_CASE("bytes in the list are used like those of a file")
{
    const ReadList read(std::string(startLine)
                        + "{\"kind\":\"change\",\"do\":\"replace\",\"item\":{\"guid\":\""
                        + guidOf('A')
                        + "\",\"number\":25},\"part\":\"body\",\"bytes\":\"616263\"}\n"
                        + endLine);
    CHECK(textsOf(read.problems) == "");
    const ListFiles files = readListFiles("list.utef", read.list);
    CHECK(files.unreadable.empty());
    REQUIRE(files.bytes.size() == 1);
    CHECK(files.names[0].empty());
    CHECK(textOf(files.bytes[0]) == "abc");
}

TEST_CASE("a patch follows which section its line means")
{
    const std::string file = fileWith('A', driverSize);
    const Parsed parsed(volumeOf(packedVolume('V', { file }), file));
    const std::string item = "{\"guid\":\"" + guidOf('A') + "\",\"number\":25";
    const std::string patches = "},\"patches\":[{\"offset\":0,\"write\":\"00\"}]}\n";
    const struct {
        const char* which;
        size_t changes;
        const char* problem;
    } cases[] = {
        { "", 2, "" },
        { ",\"which\":\"all\"", 2, "" },
        { ",\"which\":\"2/2\"", 1, "" },
        { ",\"which\":\"1/3\"", 0, "2 2 items fit" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const ReadList read(std::string(startLine)
                            + "{\"kind\":\"change\",\"do\":\"patch\",\"item\":"
                            + item
                            + cases[i].which
                            + patches
                            + endLine);
        CHECK(textsOf(read.problems) == "");
        const ResolvedList resolved =
            resolveChangeList(parsed.image(), read.list, std::vector<UByteArray>(read.list.lines.size()));
        CHECK(resolved.changes.size() == cases[i].changes);
        CHECK(textsOf(resolved.problems).find(cases[i].problem) == 0);
    }
}

TEST_CASE("a text list written as UTEF means the same changes")
{
    const std::string file = fileWith('A', driverSize);
    const Parsed parsed(
        volumeOf(packedVolume('V', { file, fileWith('B', driverSize) }), file + fileWith('C', driverSize)));
    const std::string hash = str(hexBytes(textOf(hashOf(TCG_HASH_ALGORITHM_ID_SHA256, parsed.bytes))));
    const std::string first =
        parsed.model.offset(parsed.file('C')) == 0 ? "" : str(usprintf("%X", parsed.model.base(parsed.file('C'))));
    const std::string text = "image "
        + hash
        + "\n"
        + "replace "
        + guidOf('A')
        + " 19 1/2 body new.bin\n"
        + "keep "
        + guidOf('A')
        + " all\n"
        + "insert after "
        + guidOf('B')
        + " new.ffs\n"
        + "remove at "
        + first
        + "\n"
        + guidOf('B')
        + " 19 P:62:4. O:1:00\n";
    const ReadList before(text);
    CHECK(textsOf(before.problems) == "");
    std::vector<UByteArray> files(before.list.lines.size());
    files[0] = toBytes("new body");
    files[2] = toBytes(fileWith('D', driverSize));
    const std::string stream = textOf(writeUtefChanges(parsed.image(), before.list, "UEFITool", "0.42.0"));
    CAPTURE(stream);
    const ReadList behind(stream);
    CHECK(textsOf(behind.problems) == "");
    CHECK(behind.list.imageHash == before.list.imageHash);
    REQUIRE(behind.list.lines.size() == before.list.lines.size());
    const ResolvedList one = resolveChangeList(parsed.image(), before.list, files);
    const ResolvedList other = resolveChangeList(parsed.image(), behind.list, files);
    CHECK(textsOf(one.problems) == "");
    CHECK(textsOf(other.problems) == "");
    REQUIRE(one.changes.size() == other.changes.size());
    CHECK(one.changes.size() == 6);
    for (size_t i = 0; i < one.changes.size(); i++) {
        CAPTURE(i);
        CHECK(one.changes[i].kind == other.changes[i].kind);
        CHECK(one.changes[i].index == other.changes[i].index);
        CHECK(one.changes[i].bytes == other.changes[i].bytes);
        CHECK(one.changes[i].source == other.changes[i].source);
    }
}

TEST_CASE("a list that was read is written as the same one")
{
    const Parsed parsed(volumeOf(fileWith('A', driverSize), fileWith('B', driverSize)));
    const std::string start = "{\"kind\":\"start\",\"format\":\"utef\",\"version\":1,\"content\":\"changes\","
                              "\"program\":\"me\",\"program_version\":\"1\",\"image\":{\"sha256\":\"";
    const std::string change = "{\"kind\":\"change\",\"do\":";
    const std::string file = "\"item\":{\"guid\":\"" + guidOf('A') + "\"";
    const std::string section = file + ",\"number\":25";
    const std::string lines[] = {
        "\"replace\"," + section + ",\"which\":\"1/1\"},\"part\":\"body\",\"bytes\":\"00abcdef\"}",
        "\"insert\",\"position\":\"after\","
            + file
            + "},\"file\":\"new files/a.ffs\",\"sha256\":\""
            + std::string(64, 'a')
            + "\",\"size\":4294967296}",
        "\"insert\",\"position\":\"into\",\"item\":{\"region\":\"bios\",\"which\":\"all\"},\"file\":\"b\"}",
        "\"patch\","
            + section
            + "},\"patches\":[{\"find\":\"0a.b\",\"write\":\"..ff\"},"
              "{\"offset\":9007199254740991,\"write\":\"00\"}]}",
        "\"remove\",\"item\":{\"microcode\":\"0x906ea\"}}",
    };
    const std::string size = std::to_string(parsed.bytes.size());
    std::string text = start + sha256Text(parsed.bytes) + "\",\"size\":" + size + "}}\n";
    for (const std::string & line : lines)
        text += change + line + "\n";
    text += endLine;
    const ReadList read(text);
    CHECK(textsOf(read.problems) == "");
    CHECK(textOf(writeUtefChanges(parsed.image(), read.list, "me", "1")) == text);
}

TEST_SUITE_END();

} // namespace
