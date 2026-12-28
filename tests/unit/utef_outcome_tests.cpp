/* utef_outcome_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Tests of what UEFIBuild says about changes in UTEF.
 */

#include <algorithm>
#include <fstream>
#include <iterator>
#include <sstream>
#include <string>
#include <vector>

#include "../../UEFIBuild/uefibuild.h"
#include "../../common/buildoutcome.h"
#include "../../common/buildreport.h"
#include "../../common/files.h"
#include "../../common/formats/uefi/uefi_file.h"
#include "../../common/formats/uefi/uefi_section.h"
#include "../../common/utef/json.h"
#include "../../common/utef/outcomewriter.h"
#include "image_helpers.h"
#include "parsed_image.h"
#include "test_folder.h"
#include "unit_tests.h"

namespace {

TEST_SUITE_BEGIN("UTEF outcome");

typedef std::vector<std::string> Words;

static std::string wholeFile(const std::string & path)
{
    std::ifstream file(path.c_str(), std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
}

// The names that the schema allows for a field of a kind of line, in its order
static Words namesInSchema(const std::string & line, const std::string & field)
{
    std::string text = wholeFile(UEFITOOL_UTEF_SCHEMA);
    // A checkout can give the file the line ends of the system
    for (char & letter : text) {
        if (letter == '\n' || letter == '\r')
            letter = ' ';
    }
    JsonValue schema;
    std::string problem;
    REQUIRE(readJson(text, schema, problem));
    const JsonValue* value = &schema;
    for (const std::string & name :
         { std::string("$defs"), line, std::string("properties"), field, std::string("enum") }) {
        value = value->field(name);
        REQUIRE(value != NULL);
    }
    Words names;
    for (const JsonValue & item : value->items)
        names.push_back(item.text);
    return names;
}

TEST_CASE("the schema lists every result of a build, every reason and every error by its name")
{
    const struct {
        const char* line;
        const char* field;
        const char* (*nameOfNumber)(const UINT8 number);
    } lists[] = {
        { "line-log", "result", utefResultName },
        { "line-refusal", "reason", utefReasonName },
        { "line-refusal", "error", utefErrorName },
    };
    for (const auto & list : lists) {
        CAPTURE(list.field);
        const Words names = namesInSchema(list.line, list.field);
        CHECK_FALSE(list.nameOfNumber(0));
        CHECK_FALSE(list.nameOfNumber((UINT8)(names.size() + 1)));
        for (size_t i = 0; i < names.size(); i++) {
            CAPTURE(names[i]);
            REQUIRE(list.nameOfNumber((UINT8)(i + 1)));
            CHECK(names[i] == list.nameOfNumber((UINT8)(i + 1)));
        }
    }
    const Words risks = namesInSchema("line-question", "risk");
    REQUIRE(risks.size() == RiskKinds::Last);
    for (UINT8 risk = 1; risk <= RiskKinds::Last; risk++)
        CHECK(risks[risk - 1] == str(riskName(risk)));
}

struct Stream {
    UINT8 code;
    std::string text;
    std::string err;
    std::vector<JsonValue> lines;

    // The texts of a field in all lines of a kind that have it
    Words texts(const std::string & kind, const std::string & field) const
    {
        Words found;
        for (const JsonValue & line : lines) {
            if (line.field("kind")->text == kind && line.field(field))
                found.push_back(line.field(field)->text);
        }
        return found;
    }
    std::vector<JsonValue> ofKind(const std::string & kind) const
    {
        std::vector<JsonValue> found;
        for (const JsonValue & line : lines) {
            if (line.field("kind")->text == kind)
                found.push_back(line);
        }
        return found;
    }
};

// Runs the tool, and checks what each of its streams has
static Stream streamOf(Words words)
{
    words.push_back("--utef");
    std::ostringstream out;
    std::ostringstream err;
    Stream stream;
    stream.code = runBuilder(words, out, err);
    stream.text = out.str();
    stream.err = err.str();
    CHECK((stream.code == ExitCodes::Done) == stream.err.empty());
    std::istringstream text(stream.text);
    std::string line;
    while (std::getline(text, line)) {
        CAPTURE(line);
        JsonValue value;
        std::string problem;
        REQUIRE(readJson(line, value, problem));
        REQUIRE(value.field("kind"));
        stream.lines.push_back(value);
    }
    REQUIRE(stream.lines.size() >= 2);
    CHECK(stream.text[stream.text.size() - 1] == '\n');
    const JsonValue & start = stream.lines.front();
    CHECK(start.field("kind")->text == "start");
    CHECK(start.field("content")->text == "outcome");
    CHECK(start.field("program")->text == "UEFIBuild");
    CHECK(start.field("program_version")->text.find(' ') == std::string::npos);
    CHECK(start.field("image"));
    const bool isPlan = std::find(words.begin(), words.end(), "--plan") != words.end();
    REQUIRE((start.field("plan") != NULL) == isPlan);
    CHECK((!isPlan || start.field("plan")->isTrue));
    const JsonValue & end = stream.lines.back();
    CHECK(end.field("kind")->text == "end");
    CHECK(end.field("exit_code")->number == stream.code);
    return stream;
}

static std::string exitOf(const Stream & stream)
{
    return stream.lines.back().field("exit")->text;
}

struct OutcomeFolder : TestFolder {
    std::string image;
    std::string output;

    OutcomeFolder() : TestFolder("utef_outcome_tests")
    {
        image = file("image.bin",
                     volumeOf(fileWith('A', 0x20), fileWith('B', 0x20), fileWith('B', 0x30), padFile(0x200)));
        output = file("new.bin");
        file("new.bin.log");
        file("c.ffs", fileWith('C', 0x20));
        file("large.ffs", fileWith('C', 0x4000));
        file("strange.ffs",
             ffsFile('N', EFI_FV_FILETYPE_DRIVER, ffsSection(EFI_SECTION_PE32, std::string(0x40, 'N'))));
    }

    std::string list(const std::string & text) { return file("changes.txt", text); }
};

TEST_CASE("each exit code has its word, for a plan as well")
{
    OutcomeFolder folder;
    const std::string a = guidOf('A');
    const struct {
        std::string list;
        UINT8 code;
        const char* exit;
        const char* kind;
        const char* text;
    } cases[] = {
        { "remove " + a, ExitCodes::Done, "done", "resolved", "" },
        { "delete " + a, ExitCodes::WrongList, "wrong-list", "remark", "delete is neither a change" },
        { "remove " + guidOf('B'), ExitCodes::WrongList, "wrong-list", "remark", "2 items fit " },
        { "replace " + a + " large.ffs", ExitCodes::Refused, "refused", "refusal", "" },
        { "replace " + a + " strange.ffs", ExitCodes::OpenQuestions, "open-questions", "question", "The parser" },
        { a + " 19 P:99:98", ExitCodes::NothingToChange, "nothing-to-change", "remark", "Nothing in " },
        { "keep " + a, ExitCodes::NothingToChange, "nothing-to-change", "resolved", "" },
        { "replace " + a + " missing.ffs", ExitCodes::WrongFile, "wrong-file", "remark",
          "missing.ffs can't be read" },
    };
    for (const auto & example : cases) {
        CAPTURE(example.list);
        const std::string list = folder.list(example.list);
        for (const Words & words :
             { Words { folder.image, list, "--plan" }, Words { folder.image, list, "-o", folder.output } }) {
            const Stream stream = streamOf(words);
            CHECK(stream.code == example.code);
            CHECK(exitOf(stream) == example.exit);
            const std::vector<JsonValue> lines = stream.ofKind(example.kind);
            REQUIRE(!lines.empty());
            const JsonValue* const text = lines[0].field("text");
            if (text && example.kind != std::string("question"))
                CHECK(text->text.find(example.text) != std::string::npos);
            CHECK(stream.ofKind("log").empty());
            // Only an image that was saved is named
            const JsonValue* const newImage = stream.lines.back().field("new_image");
            const bool isNamed = newImage != NULL;
            CHECK(isNamed == isThere(folder.output));
            if (newImage) {
                const std::string saved = wholeFile(folder.output);
                CHECK(newImage->field("size")->number == saved.size());
                CHECK(newImage->field("sha256")->text == sha256Text(toBytes(saved)));
            }
            removeFile(folder.output);
            removeFile(folder.output + ".log");
        }
    }
}

TEST_CASE("what keeps the program from its work is a problem, without the names of folders")
{
    OutcomeFolder folder;
    const std::string list = folder.list("remove " + guidOf('A'));
    const std::string missing = folder.path + "/missing.bin";
    const std::string notes = folder.file("notes.txt", std::string(0x1000, 'n'));
    const struct {
        Words words;
        const char* exit;
        std::string problem;
    } cases[] = {
        { { missing, list, "--plan" }, "wrong-file", "missing.bin can't be read" },
        { { folder.image, missing, "--plan" }, "wrong-file", "missing.bin can't be read" },
        { { notes, list, "--plan" }, "wrong-file", "notes.txt isn't an image, or holds nothing that is known" },
        { { folder.image, list, "-o", folder.image },
          "wrong-file",
          "image.bin is the image the changes are for, which stays as it is" },
        { { folder.image, list, "--force" }, "wrong-arguments", "There is no option --force" },
        { { folder.image, list },
          "wrong-arguments",
          "Say where the new image goes with -o FILE, or ask only for the --plan" },
    };
    for (const auto & example : cases) {
        CAPTURE(example.problem);
        std::ostringstream out;
        std::ostringstream err;
        Words words = example.words;
        words.push_back("--utef");
        const UINT8 code = runBuilder(words, out, err);
        CHECK(code != ExitCodes::Done);
        CHECK(!err.str().empty());
        const std::string text = out.str();
        CAPTURE(text);
        // It stands alone between the first line and the last one
        const std::string line = "{\"kind\":\"problem\",\"text\":\"" + example.problem + "\"}\n";
        CHECK(text.find("\n" + line + "{\"kind\":\"end\"") == text.find('\n'));
        CHECK(text.find("\"exit\":\"" + std::string(example.exit) + "\"") != std::string::npos);
        CHECK(text.find(folder.path) == std::string::npos);
    }
}

TEST_CASE("a refusal has the item, the error and the bytes that are missing")
{
    OutcomeFolder folder;
    const Stream stream =
        streamOf({ folder.image, folder.list("replace " + guidOf('A') + " large.ffs"), "--plan" });
    REQUIRE(stream.ofKind("refusal").size() == 1);
    const JsonValue refusal = stream.ofKind("refusal")[0];
    CHECK(refusal.field("reason")->text == "build");
    REQUIRE(refusal.field("error"));
    CHECK(refusal.field("error")->text == "no-room");
    REQUIRE(refusal.field("missing"));
    CHECK(refusal.field("missing")->number > 0);
    const JsonValue* const tried = refusal.field("tried");
    REQUIRE(tried);
    // The text has the same number, in hex digits
    const std::string missing = str(usprintf("%Xh", (UINT32)refusal.field("missing")->number));
    CHECK(tried->field("text")->text.find(missing) != std::string::npos);
    REQUIRE(tried->field("item"));
    CHECK(tried->field("item")->field("type")->text == "volume");
    CHECK(tried->field("item")->field("path")->text == "0.0");
}

TEST_CASE("a question says whether it was allowed, and points to its items")
{
    OutcomeFolder folder;
    const Words words = { folder.image, folder.list("replace " + guidOf('A') + " strange.ffs"), "--plan" };
    const Stream open = streamOf(words);
    REQUIRE(open.ofKind("question").size() == 1);
    CHECK(open.texts("question", "risk") == Words { "own-file" });
    CHECK_FALSE(open.ofKind("question")[0].field("allowed")->isTrue);
    CHECK(open.ofKind("question")[0].field("items")->items.size() == 1);

    Words allowed = words;
    allowed.push_back("--allow");
    allowed.push_back("own-file");
    const Stream answered = streamOf(allowed);
    CHECK(answered.code == ExitCodes::Done);
    CHECK(answered.ofKind("question")[0].field("allowed")->isTrue);
}

TEST_CASE("a stream has all refusals, and all questions beside them, open or allowed")
{
    TreeModel model;
    BuildOutcome outcome;
    const char* const refused[] = { "First", "Second" };
    for (const char* const text : refused) {
        BuildRefusal refusal = BuildRefusal();
        refusal.kind = RefusalKinds::OtherTree;
        refusal.tried.text = UString(text);
        outcome.refusals.push_back(refusal);
    }
    for (const UINT8 risk : { RiskKinds::Recovery, RiskKinds::StartOrder }) {
        BuildQuestion question = BuildQuestion();
        question.risk = risk;
        question.text = UString("Really?");
        outcome.questions.push_back(question);
    }
    UtefLines lines;
    writeUtefOutcome(lines, model, outcome, std::vector<UINT8>(1, RiskKinds::Recovery));
    CHECK(lines.str()
          == "{\"kind\":\"refusal\",\"reason\":\"other-tree\",\"tried\":{\"text\":\"First\"}}\n"
             "{\"kind\":\"refusal\",\"reason\":\"other-tree\",\"tried\":{\"text\":\"Second\"}}\n"
             "{\"kind\":\"question\",\"risk\":\"recovery\",\"allowed\":true,\"text\":\"Really?\"}\n"
             "{\"kind\":\"question\",\"risk\":\"start-order\",\"allowed\":false,\"text\":\"Really?\"}\n");
}

TEST_CASE("a refusal says how much is missing only when something lacks room")
{
    TreeModel model;
    for (UINT8 error = ReplaceErrors::NoSuchItem; utefErrorName(error); error++) {
        BuildOutcome outcome;
        BuildRefusal refusal = BuildRefusal();
        refusal.kind = RefusalKinds::Build;
        refusal.error = error;
        refusal.missing = 16;
        outcome.refusals.push_back(refusal);
        UtefLines lines;
        writeUtefOutcome(lines, model, outcome, std::vector<UINT8>());
        CAPTURE(lines.str());
        const bool lacksRoom = error == ReplaceErrors::NoRoom || error == ReplaceErrors::SizeTooLarge;
        CHECK((lines.str().find("\"missing\":16") != std::string::npos) == lacksRoom);
    }
}

TEST_CASE("the lines of a list lead to their items, and a single change is line 1")
{
    OutcomeFolder folder;
    const std::string b = guidOf('B');
    const Stream list =
        streamOf({ folder.image, folder.list("# Two\n\nremove " + b + " all\nkeep " + guidOf('A')), "--plan" });
    const std::vector<JsonValue> resolved = list.ofKind("resolved");
    REQUIRE(resolved.size() == 2);
    CHECK(resolved[0].field("line")->number == 3);
    REQUIRE(resolved[0].field("items")->items.size() == 2);
    CHECK(resolved[0].field("items")->items[0].field("path")->text == "0.0.1");
    CHECK(resolved[0].field("items")->items[1].field("path")->text == "0.0.2");
    CHECK(resolved[0].field("items")->items[1].field("guid")->text == b);
    CHECK(resolved[1].field("line")->number == 4);

    const Stream single = streamOf({ folder.image, "remove", guidOf('A'), "--plan" });
    REQUIRE(single.ofKind("resolved").size() == 1);
    CHECK(single.ofKind("resolved")[0].field("line")->number == 1);
    const Stream several = streamOf({ folder.image, "remove", b, "--plan" });
    REQUIRE(several.ofKind("remark").size() == 1);
    CHECK(several.ofKind("remark")[0].field("line")->number == 1);
    CHECK(several.texts("remark", "level") == Words { "error" });
    CHECK(several.ofKind("remark")[0].field("items")->items.size() == 2);
}

TEST_CASE("a line that does nothing is no mistake")
{
    OutcomeFolder folder;
    const std::string a = guidOf('A');
    const Stream stream = streamOf({ folder.image, folder.list(a + " 19 P:99:98"), "--plan" });
    REQUIRE(stream.ofKind("remark").size() == 2);
    CHECK(stream.texts("remark", "level") == Words { "info", "info" });
    CHECK(stream.ofKind("remark")[0].field("line")->number == 1);
    // This one is about the whole list
    CHECK_FALSE(stream.ofKind("remark")[1].field("line"));
}

TEST_CASE("the log has what was done, if it is asked for")
{
    OutcomeFolder folder;
    const Stream stream =
        streamOf({ folder.image, folder.list("replace " + guidOf('A') + " c.ffs"), "--plan", "--log" });
    const std::vector<JsonValue> log = stream.ofKind("log");
    REQUIRE(!log.empty());
    const Words results = stream.texts("log", "result");
    CHECK(results.size() == log.size());
    CHECK(std::find(results.begin(), results.end(), "replaced") != results.end());
    for (const JsonValue & entry : log) {
        CHECK(entry.field("text"));
        // There is no image yet that a place could be in
        CHECK_FALSE(entry.field("written"));
    }

    const Stream saved =
        streamOf({ folder.image, folder.list("replace " + guidOf('A') + " c.ffs"), "-o", folder.output, "--log" });
    size_t replaced = 0;
    for (const JsonValue & entry : saved.ofKind("log")) {
        if (entry.field("result")->text != "replaced")
            continue;
        replaced++;
        CHECK(entry.field("item")->field("path")->text == "0.0.0");
        REQUIRE(entry.field("written"));
        CHECK(entry.field("written")->items[0].field("at")->number == 0x48);
    }
    CHECK(replaced > 0);
}

// What the outcome says about the list it is for
static std::string listOf(const Stream & stream)
{
    const JsonValue* const list = stream.lines.front().field("list");
    if (!list)
        return std::string();
    const JsonValue* const hash = list->field("sha256");
    const std::string text = hash ? hash->text : "without";
    return list->field("form")->text + " " + text;
}

TEST_CASE("an outcome says which list its lines are of")
{
    OutcomeFolder folder;
    const std::string a = guidOf('A');
    const std::string text = "# One\nremove " + a + "\n";
    CHECK(listOf(streamOf({ folder.image, folder.list(text), "--plan" })) == "text " + sha256Text(toBytes(text)));

    const std::string start = "{\"kind\":\"start\",\"format\":\"utef\",\"version\":1,\"content\":\"changes\"}\n";
    const std::string whole =
        start + "{\"kind\":\"change\",\"do\":\"remove\",\"item\":{\"guid\":\"" + a + "\"}}\n{\"kind\":\"end\"}\n";
    const std::string hash = sha256Text(toBytes(whole));
    const Stream stream = streamOf({ folder.image, folder.list(whole), "--plan" });
    CHECK(stream.code == ExitCodes::Done);
    CHECK(listOf(stream) == "utef " + hash);
    CHECK(stream.ofKind("resolved")[0].field("line")->number == 2);
    // What stands behind the end is no part of the list
    const Stream longer = streamOf({ folder.image, folder.list(whole + "x"), "--plan" });
    CHECK(longer.code == ExitCodes::Done);
    CHECK(listOf(longer) == "utef " + hash);
    CHECK(longer.texts("remark", "level") == Words { "info" });
    CHECK_FALSE(longer.ofKind("remark")[0].field("line"));
    CHECK(listOf(streamOf({ folder.image, folder.list(whole + "x\n" + whole), "--plan" })) == "utef " + hash);
    // One without an end has no bytes that are known to be all, and two in one file can only be named as that file
    const Stream cutOff = streamOf({ folder.image, folder.list(start), "--plan" });
    CHECK(cutOff.code == ExitCodes::WrongList);
    CHECK(listOf(cutOff) == "utef without");
    const Stream twice = streamOf({ folder.image, folder.list(whole + whole), "--plan" });
    CHECK(twice.code == ExitCodes::WrongList);
    CHECK(listOf(twice) == "text " + sha256Text(toBytes(whole + whole)));
    CHECK_FALSE(twice.ofKind("remark")[0].field("line"));

    // The words of a change count, and not where the image and the new one are
    const std::string words = "6:remove36:" + a + "5:--log6:--utef";
    CHECK(listOf(streamOf({ folder.image, "remove", a, "-o", folder.output, "--log" }))
          == "text " + sha256Text(toBytes(words)));
    CHECK(listOf(streamOf({ "--log", "--output", folder.output, folder.image, "remove", a }))
          == "text " + sha256Text(toBytes("5:--log6:remove36:" + a + "6:--utef")));
    CHECK(listOf(streamOf({ folder.image, folder.path + "/missing.txt", "--plan" })) == "");
}

TEST_CASE("what can't be written is a mistake behind other lines, as a problem would have to stand alone")
{
    OutcomeFolder folder;
    const std::string list = folder.list(guidOf('B') + "\nremove " + guidOf('A'));
    const Stream stream = streamOf({ folder.image, list, "-o", folder.image });
    CHECK(exitOf(stream) == "wrong-file");
    CHECK(stream.ofKind("problem").empty());
    CHECK(stream.texts("remark", "level") == Words { "info", "error" });
    CHECK_FALSE(stream.ofKind("remark")[1].field("line"));
}

TEST_CASE("an outcome names an empty image that was read, whatever else is wrong")
{
    OutcomeFolder folder;
    const std::string empty = folder.file("empty.bin", "");
    const std::string clean = folder.file("clean.txt", "remove " + guidOf('A'));
    const std::string skipped = folder.file("skipped.txt", guidOf('B') + "\nremove " + guidOf('A'));
    const std::vector<Words> calls = {
        { empty, folder.path + "/missing.txt", "--plan" }, // Nothing is said about the list but that it's missing
        { empty, clean, "-o", empty },
        { empty, skipped, "-o", empty },
        { empty, clean, "--plan" },
    };
    for (const Words & call : calls) {
        const Stream stream = streamOf(call);
        CHECK(exitOf(stream) == "wrong-file");
        const JsonValue* const image = stream.lines.front().field("image");
        REQUIRE(image);
        CHECK(image->field("size")->number == 0);
    }
}

TEST_CASE("lines that go beyond the limits of the format are left out, but for the needed ones")
{
    UtefLines lines;
    JsonObject line;
    line.form("bytes", std::string(0x100000 - 12, '0'));
    REQUIRE(line.str().size() == 0x100000);
    CHECK(lines.add(line));
    JsonObject longer;
    longer.form("bytes", std::string(0x100000 - 11, '0'));
    CHECK_FALSE(lines.add(longer, true));
    size_t count = 1;
    while (lines.add(line))
        count++;
    CHECK(count < 256);
    CHECK(count > 240);
    CHECK(lines.add(line, true));
    CHECK(lines.str().size() == (count + 1) * 0x100001);

    UtefLines small;
    JsonObject empty;
    for (count = 0; small.add(empty);)
        count++;
    CHECK(count < 1000000 - 2);
    while (small.add(empty, true))
        count++;
    CHECK(count == 1000000 - 2);
}

TEST_CASE("lines that have no room are told with the one code for whatever is missing")
{
    UtefLines lines;
    lines.tellLeftOut();
    CHECK(lines.isEmpty());
    JsonObject tooLong;
    tooLong.form("bytes", std::string(0x100000, '0'));
    const std::string front =
        "{\"kind\":\"message\",\"level\":\"warning\",\"code\":\"items-left-out\",\"text\":\"";
    CHECK_FALSE(lines.add(tooLong));
    lines.tellLeftOut();
    CHECK(lines.str() == front + "1 line has no room here\"}\n");

    UtefLines several;
    CHECK_FALSE(several.add(tooLong));
    CHECK_FALSE(several.add(tooLong));
    several.tellLeftOut();
    CHECK(several.str() == front + "2 lines have no room here\"}\n");
}

TEST_CASE("a line has only as many items as fit into it")
{
    JsonObject item;
    item.form("bytes", std::string(1000, '0'));
    UtefLines lines;
    CHECK(lines.listForLine(std::vector<JsonObject>(3, item)).size() == 3);
    const std::vector<JsonObject> some = lines.listForLine(std::vector<JsonObject>(1000, item));
    CHECK(some.size() > 200);
    CHECK(some.size() < 300);
    lines.tellLeftOut();
    const std::string missing = std::to_string(1000 - some.size()) + " of what lines list have no room here";
    CHECK(lines.str().find(missing) != std::string::npos);

    UtefLines both;
    JsonObject tooLong;
    tooLong.form("bytes", std::string(0x100000, '0'));
    CHECK_FALSE(both.add(tooLong));
    CHECK(both.listForLine(std::vector<JsonObject>(1, tooLong)).empty());
    both.tellLeftOut();
    CHECK(both.str().find("\"1 line and 1 of what lines list have no room here\"") != std::string::npos);
}

TEST_CASE("a stream says that a line has only the first ones of its items")
{
    const Parsed parsed(volumeOf(fileWith('A', 0x20), fileWith('B', 0x20)));
    const UModelIndex root = parsed.model.index(0, 0);
    const ResolvedLine few = { 1, std::vector<UModelIndex>(3, root) };
    const ResolvedLine many = { 2, std::vector<UModelIndex>(10000, root) };

    UtefLines lines;
    writeUtefResolved(lines, parsed.model, { few });
    const std::string whole = lines.str();
    lines.tellLeftOut();
    CHECK(lines.str() == whole);

    writeUtefResolved(lines, parsed.model, { many });
    lines.tellLeftOut();
    CHECK(lines.str().find("items-left-out") != std::string::npos);
}

TEST_SUITE_END();

}
