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

#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "../../common/changelist.h"
#include "../../common/listfiles.h"
#include "../../common/listresolver.h"
#include "../../common/types.h"
#include "../../common/utef/changes.h"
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
        { "unknown_field_in_item", "2 Nothing is known about the field \"only_if\"" },
        { "unknown_field_in_start", "1 Nothing is known about the field \"only_if\"" },
        { "unknown_field", "2 Nothing is known about the field \"only_if\"" },
        { "unknown_kind", "2 A list can't have a line of the kind \"condition\"" },
        { "unknown_name", "2 The field \"do\" has a wrong value" },
        { "without_image", "2 An item can be named by its place only" },
        { "patch_of_a_file", "2 Only the bytes of a section can be patched" },
        { "patch_of_a_volume", "2 Only the bytes of a section can be patched" },
        { "patch_of_no_section", "2 000000A7-1111-4111-8111-0000000000A7 10 isn't in the image" },
        { "not_finished", "3 The program that wrote the list ended with \"wrong-file\"" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(cases[i].name);
        const ReadList read(contentOf(std::string("refused/changes_") + cases[i].name + ".utef"));
        std::vector<ListRemark> problems = read.problems;
        if (read.isRight) {
            const std::vector<UByteArray> files(read.list.lines.size());
            const ResolvedList resolved = resolveChangeList(parsed.image(), read.list, files);
            CHECK(resolved.changes.empty());
            problems = resolved.problems;
        }
        CHECK(textsOf(problems).find(cases[i].reason) == 0);
        CHECK(problems.size() == 1);
    }
}

TEST_CASE("a stream that isn't a whole list of changes is refused")
{
    const std::string start = startLine;
    const std::string change =
        "{\"kind\":\"change\",\"do\":\"keep\",\"item\":{\"guid\":\"" + guidOf('A') + "\"}}\n";
    CHECK(textsOf(ReadList(start + change + endLine).problems) == "");
    const struct {
        std::string text;
        const char* reason;
    } cases[] = {
        { start + change, "2 The list has no end" },
        { start + change + "{\"kind\":\"end\"}", "3 The line is cut off" },
        { start + change + endLine + change, "4 There is something behind the end" },
        { start + start + endLine, "2 A list has to begin with one line" },
        { change + endLine, "1 A list has to begin with one line" },
        { "{}\n", "1 The field \"kind\" is missing" },
        { "{\"kind\":\"start\",\"format\":\"utef\",\"version\":2,\"content\":\"changes\"}\n" + change + endLine,
          "1 The list has a version" },
        { "{\"kind\":\"start\",\"format\":\"other\",\"version\":1,\"content\":\"changes\"}\n", "1 The format" },
        { contentOf("tree.utef"), "1 The file has no changes in it" },
        { start + "[]\n" + endLine, "2 " },
        { start + change + "{\"kind\":\"end\",\"exit\":\"wrong-file\"}\n",
          "3 The program that wrote the list ended" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const ReadList read(cases[i].text);
        CHECK(textsOf(read.problems).find(cases[i].reason) == 0);
        CHECK(read.problems.size() == 1);
    }
}

TEST_CASE("a line with a wrong or missing field is refused")
{
    const std::string file = "\"item\":{\"guid\":\"" + guidOf('A') + "\"}";
    const std::string keep = "{\"kind\":\"change\",\"do\":\"keep\",\"item\":";
    const std::string patch =
        "{\"kind\":\"change\",\"do\":\"patch\",\"item\":{\"guid\":\"" + guidOf('A') + "\",\"section\":25},";
    const std::string replace = "{\"kind\":\"change\",\"do\":\"replace\"," + file;
    const struct {
        std::string line;
        const char* reason; // Empty for a line that is right
    } cases[] = {
        { keep + "{\"guid\":\"" + guidOf('A') + "\",\"x-why\":true},\"x-by\":\"me\"}", "" },
        { keep + "{\"region\":\"me\"}}", "" },
        { keep + "{\"microcode\":\"0x906ea\",\"which\":{\"number\":2,\"of\":3}}}", "" },
        { keep + "{\"region\":\"unknown\"}}", "\"region\" has a wrong value" },
        { keep + "{\"region\":\"ME\"}}", "\"region\" has a wrong value" },
        { keep + "{\"microcode\":\"906EA\"}}", "\"microcode\" has a wrong value" },
        { keep + "{\"microcode\":\"0x0906ea\"}}", "\"microcode\" has a wrong value" },
        { keep + "{\"microcode\":\"0x1000906ea\"}}", "\"microcode\" has a wrong value" },
        { keep + "{\"volume\":\"8c8ce578-8a3d-4f1c-9935-896185c32dd3\"}}", "\"volume\" has a wrong value" },
        { keep + "{\"region\":\"me\",\"volume\":\"" + guidOf('A') + "\"}}",
          "\"region\", which could be a condition" },
        { keep + "{\"region\":\"me\",\"which\":\"any\"}}", "\"which\" has a wrong value" },
        { keep + "{\"region\":\"me\",\"which\":{\"number\":3,\"of\":2}}}", "\"which\" has a wrong value" },
        { keep + "{\"region\":\"me\",\"which\":{\"number\":0,\"of\":2}}}", "\"which\" has a wrong value" },
        { keep + "{\"region\":\"me\",\"which\":{\"number\":1}}}", "\"of\" is missing" },
        { keep + "{\"guid\":\"" + guidOf('A') + "\",\"section\":256}}", "\"section\" has a wrong value" },
        { keep + "{\"section\":16}}", "\"guid\" is missing" },
        { keep + "{}}", "\"guid\" is missing" },
        { keep + "\"me\"}", "\"item\" has a wrong value" },
        { "{\"kind\":\"change\",\"do\":\"keep\"}", "\"item\" is missing" },
        { "{\"kind\":\"change\"," + file + "}", "\"do\" is missing" },
        { "{\"kind\":\"change\",\"do\":\"keep\"," + file + ",\"bytes\":\"00\"}",
          "\"bytes\", which could be a condition" },
        { "{\"kind\":\"change\",\"do\":\"insert\"," + file + ",\"bytes\":\"00\"}", "\"place\" is missing" },
        { "{\"kind\":\"change\",\"do\":\"insert\",\"place\":\"over\"," + file + ",\"bytes\":\"00\"}",
          "\"place\" has a wrong value" },
        { replace + ",\"bytes\":\"0f\"}", "" },
        { replace + "}", "either in \"file\" or in \"bytes\"" },
        { replace + ",\"file\":\"a\",\"bytes\":\"00\"}", "either in \"file\" or in \"bytes\"" },
        { replace + ",\"file\":\"\"}", "\"file\" has a wrong value" },
        { replace + ",\"file\":\"a\\u0001\"}", "\"file\" has a wrong value" },
        { replace + ",\"bytes\":\"0\"}", "\"bytes\" has a wrong value" },
        { replace + ",\"bytes\":\"0F\"}", "\"bytes\" has a wrong value" },
        { replace + ",\"bytes\":\"0.\"}", "\"bytes\" has a wrong value" },
        { replace + ",\"bytes\":\"00\",\"part\":\"header\"}", "\"part\" has a wrong value" },
        { patch + "\"patches\":[{\"find\":\"0.\",\"write\":\"..\"},{\"at\":0,\"write\":\"00\"}]}", "" },
        { patch + "\"patches\":[]}", "\"patches\" has a wrong value" },
        { patch + "\"patches\":[1]}", "\"patches\" has a wrong value" },
        { patch + "\"patches\":[{\"find\":\"00\"}]}", "\"write\" is missing" },
        { patch + "\"patches\":[{\"write\":\"00\"}]}", "\"at\" is missing" },
        { patch + "\"patches\":[{\"find\":\"00\",\"at\":0,\"write\":\"00\"}]}",
          "\"at\", which could be a condition" },
        { patch + "\"patches\":[{\"at\":4294967296,\"write\":\"00\"}]}", "\"at\" has a wrong value" },
        { "{\"kind\":\"change\",\"do\":\"patch\"," + file + ",\"patches\":[{\"at\":0,\"write\":\"00\"}]}",
          "Only the bytes of a section" },
        { keep + "{\"path\":\"0.1\"}}", "only in a list that names its image" },
        { keep + "{\"path\":\"0.01\"}}", "\"path\" has a wrong value" },
        { keep + "{\"place\":[{\"at\":1,\"size\":2}]}}", "\"type\" is missing" },
        { keep + "{\"place\":[{\"at\":1}],\"type\":\"file\"}}", "\"size\" is missing" },
        { keep + "{\"place\":[{\"at\":4294967296,\"size\":1}],\"type\":\"file\"}}",
          "\"place\" has a wrong value" },
        { keep + "{\"place\":[{\"at\":1,\"size\":2}],\"type\":\"drawer\"}}", "\"type\" has a wrong value" },
        { keep + "{\"place\":[{\"at\":1,\"size\":2}],\"type\":\"file\",\"which\":\"all\"}}",
          "\"which\", which could be a condition" },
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
                        + "\",\"section\":25},\"part\":\"body\",\"bytes\":\"616263\"}\n"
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
    const std::string item = "{\"guid\":\"" + guidOf('A') + "\",\"section\":25";
    const std::string patches = "},\"patches\":[{\"at\":0,\"write\":\"00\"}]}\n";
    const struct {
        const char* which;
        size_t changes;
        const char* problem;
    } cases[] = {
        { "", 2, "" },
        { ",\"which\":\"all\"", 2, "" },
        { ",\"which\":{\"number\":2,\"of\":2}", 1, "" },
        { ",\"which\":{\"number\":1,\"of\":3}", 0, "2 2 items fit" },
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

TEST_SUITE_END();

} // namespace
