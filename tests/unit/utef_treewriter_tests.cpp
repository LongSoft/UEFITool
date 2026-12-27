/* utef_treewriter_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Tests of writing the tree of an image as UTEF.
 */

#include <fstream>
#include <iterator>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#include "../../common/types.h"
#include "../../common/utef/json.h"
#include "../../common/utef/treewriter.h"
#include "parsed_image.h"
#include "unit_tests.h"

namespace {

TEST_SUITE_BEGIN("UTEF tree writer");

static const size_t exampleImageSize = 0x1000;
static const size_t driverSize = 0x100;

static std::string contentOf(const std::string & path)
{
    std::ifstream file(path, std::ios::binary);
    REQUIRE(file.good());
    return std::string((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
}

static std::vector<JsonValue> linesOf(const std::string & stream)
{
    std::vector<JsonValue> lines;
    std::istringstream text(stream);
    std::string line;
    while (std::getline(text, line)) {
        JsonValue value;
        std::string problem;
        readJson(line, value, problem);
        CHECK(problem == "");
        lines.push_back(value);
    }
    CHECK((!stream.empty() && stream.back() == '\n'));
    return lines;
}

static std::string textIn(const JsonValue & line, const std::string & name)
{
    const JsonValue* value = line.field(name);
    return value ? value->text : std::string();
}

static UINT64 numberIn(const JsonValue & line, const std::string & name)
{
    const JsonValue* value = line.field(name);
    REQUIRE(value);
    return value->number;
}

static std::vector<JsonValue> ofKind(const std::vector<JsonValue> & lines, const std::string & kind)
{
    std::vector<JsonValue> found;
    for (const JsonValue & line : lines) {
        if (textIn(line, "kind") == kind)
            found.push_back(line);
    }
    return found;
}

// The stream of a tree, and what is in its data file
struct Written {
    ParsedImage image;
    UtefTreeWriter writer;
    UByteArray data;
    std::string stream;
    std::vector<JsonValue> lines;
    explicit Written(const Parsed & parsed, const bool hasInfo = false)
        : image(parsed.image()),
          writer(image, "0.42.0"),
          data(writer.data())
    {
        std::ostringstream out;
        writer.write(out, &data, hasInfo);
        stream = out.str();
        lines = linesOf(stream);
    }
};

TEST_CASE("the tree of the example's image is that of the example")
{
    const std::string folder = UEFITOOL_UTEF_EXAMPLES;
    const std::string data = contentOf(folder + "/tree.utef.data");
    const Parsed parsed(data.substr(0, exampleImageSize));
    const Written written(parsed);
    CHECK(textOf(written.data) == data);

    // The example has one message more
    std::string example = contentOf(folder + "/tree.utef");
    const size_t message = example.find("{\"kind\":\"message\"");
    REQUIRE(message != std::string::npos);
    CHECK(example.find("VOL-999", message) != std::string::npos);
    example.erase(message, example.find('\n', message) + 1 - message);
    CHECK(written.stream == example);
    CHECK(ofKind(written.lines, "item").size() == 17);
}

TEST_CASE("the bytes of every item are at its place in the data file")
{
    const Parsed parsed(volumeOf(packedVolume('V', { fileWith('A', driverSize), fileWith('B', driverSize) }),
                                 fileWith('C', driverSize)));
    const Written written(parsed);
    std::map<std::string, UModelIndex> items;
    for (const JsonValue & line : ofKind(written.lines, "item")) {
        const std::string path = textIn(line, "path");
        CAPTURE(path);
        const size_t lastDot = path.rfind('.');
        const UModelIndex parent = lastDot == std::string::npos ? UModelIndex() : items[path.substr(0, lastDot)];
        const UModelIndex index = parsed.model.index(std::stoi(path.substr(lastDot + 1)), 0, parent);
        REQUIRE(index.isValid());
        items[path] = index;
        const UINT64 at = numberIn(line, "at");
        const UByteArray bytes = parsed.model.full(index);
        CHECK(written.data.mid((int)at, (int)bytes.size()) == bytes);
        CHECK(numberIn(line, "header") == parsed.model.headerSize(index));
        CHECK(numberIn(line, "body") == parsed.model.bodySize(index));
        const bool isPacked = parsed.model.holdsUnpackedData(index);
        CHECK((line.field("inner") != NULL) == isPacked);
        CHECK((textIn(line, "packing") == "efi11") == isPacked);
        CHECK((line.field("packing") != NULL) == isPacked);
        CHECK_FALSE(line.field("image_ranges"));
        CHECK_FALSE(line.field("info"));
    }
    CHECK(items.size() > 10);
}

TEST_CASE("a message comes behind the item it is about")
{
    const Parsed parsed(volumeOf(fileWith('A', driverSize), fileWith('A', driverSize)));
    const Written written(parsed);
    REQUIRE_FALSE(parsed.parserMessages.empty());
    CHECK(ofKind(written.lines, "message").size() == parsed.parserMessages.size());
    std::string lastItem;
    for (const JsonValue & line : written.lines) {
        if (textIn(line, "kind") == "item")
            lastItem = textIn(line, "path");
        if (textIn(line, "kind") != "message" || !line.field("item"))
            continue;
        CHECK(textIn(*line.field("item"), "path") == lastItem);
        CHECK_FALSE(textIn(line, "code").empty());
        CHECK_FALSE(textIn(line, "text").empty());
    }
}

TEST_CASE("info texts are written if asked for")
{
    const Parsed parsed(volumeOf(fileWith('A', driverSize), fileWith('B', driverSize)));
    const Written written(parsed, true);
    for (const JsonValue & line : ofKind(written.lines, "item"))
        CHECK_FALSE(textIn(line, "info").empty());
}

TEST_CASE("without a data file the stream names none")
{
    const Parsed parsed(volumeOf(fileWith('A', driverSize), fileWith('B', driverSize)));
    const ParsedImage image = parsed.image();
    std::ostringstream out;
    UtefTreeWriter(image, "0.42.0").write(out, NULL, false);
    const std::vector<JsonValue> lines = linesOf(out.str());
    CHECK_FALSE(lines.front().field("data"));
    CHECK(lines.front().field("image"));
    CHECK(textIn(lines.front(), "program") == "UEFIExtract");
    CHECK(textIn(lines.front(), "program_version") == "0.42.0");
}

TEST_CASE("items of joined data say where in the image they are")
{
    TreeModel model;
    const UByteArray first(0x40, 'a');
    const UByteArray rest(0x20, 'b');
    const UByteArray whole = first + rest;
    const UModelIndex root =
        model.addItem(0, Types::Image, Subtypes::IntelImage, UString("image"), UString(), UString(), UByteArray(),
                      first + UByteArray(0x10, 'c') + rest, UByteArray());
    const UModelIndex partition =
        model.addItem(0, Types::CpdPartition, Subtypes::CodeCpdPartition, UString("code"), UString(), UString(),
                      UByteArray(), first, UByteArray(), root);
    model.setUncompressedData(partition, whole);
    SPLIT_ITEM_RECORD splitRecord = { };
    splitRecord.firstSize = 0x40;
    splitRecord.restBase = 0x50;
    CHECK(model.addRecord(partition, splitRecord));
    model.addItem(0x30, Types::CpdPartition, Subtypes::MetadataCpdPartition, UString("across"), UString(),
                  UString(), UByteArray(), whole.mid(0x30, 0x20), UByteArray(), partition);
    const std::vector<Message> messages;
    const UByteArray bytes = model.body(root);
    const ParsedImage image = { bytes, model, messages };
    std::ostringstream out;
    UtefTreeWriter(image, "0.42.0").write(out, NULL, false);
    const std::vector<JsonValue> items = ofKind(linesOf(out.str()), "item");
    REQUIRE(items.size() == 3);
    CHECK(items[1].field("inner"));
    CHECK_FALSE(items[1].field("packing"));
    CHECK_FALSE(items[1].field("image_ranges"));
    CHECK(numberIn(items[2], "at") == 0x70 + 0x30);
    const JsonValue* ranges = items[2].field("image_ranges");
    REQUIRE(ranges);
    REQUIRE(ranges->items.size() == 2);
    CHECK(numberIn(ranges->items[0], "at") == 0x30);
    CHECK(numberIn(ranges->items[0], "size") == 0x10);
    CHECK(numberIn(ranges->items[1], "at") == 0x50);
    CHECK(numberIn(ranges->items[1], "size") == 0x10);
}

TEST_CASE("addresses and coverage are told in fixed words")
{
    TreeModel model;
    const UModelIndex root = model.addItem(0, Types::Image, Subtypes::UefiImage, UString("image"), UString(),
                                           UString(), UByteArray(), UByteArray(0x10, 'a'), UByteArray());
    model.setAddress(root, 0xFFF0B760);
    const struct {
        UINT8 amount;
        UINT8 result;
        UINT8 kind;
        const char* text;
    } cases[] = {
        { ItemCoverage::Full, IntegrityResults::Valid, CoverageKinds::Signature,
          "\"coverage\":{\"amount\":\"full\",\"by\":\"signature\",\"result\":\"valid\"}" },
        { ItemCoverage::Partial, IntegrityResults::Invalid, CoverageKinds::Hash,
          "\"coverage\":{\"amount\":\"partial\",\"by\":\"hash\",\"result\":\"invalid\"}" },
        { ItemCoverage::Partial, IntegrityResults::NotVerified, CoverageKinds::Hash,
          "\"coverage\":{\"amount\":\"partial\",\"by\":\"hash\",\"result\":\"not-verified\"}" },
    };
    const std::vector<Message> messages;
    const UByteArray bytes = model.body(root);
    const ParsedImage image = { bytes, model, messages };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        model.setCoverage(root, cases[i].amount, cases[i].result, cases[i].kind);
        std::ostringstream out;
        UtefTreeWriter(image, "0.42.0").write(out, NULL, false);
        CHECK(out.str().find(cases[i].text) != std::string::npos);
        CHECK(out.str().find("\"address\":\"0xfff0b760\"") != std::string::npos);
    }
}

TEST_CASE("a tree that couldn't be made says why")
{
    std::ostringstream out;
    writeUtefProblem(out, "0.42.0", NULL, "The file can't be read", "wrong-file", 38);
    const std::vector<JsonValue> lines = linesOf(out.str());
    REQUIRE(lines.size() == 3);
    CHECK_FALSE(lines[0].field("image"));
    CHECK(textIn(lines[1], "kind") == "problem");
    CHECK(textIn(lines[1], "text") == "The file can't be read");
    CHECK(textIn(lines[2], "exit") == "wrong-file");
    CHECK(numberIn(lines[2], "exit_code") == 38);
    const UByteArray bytes("abc", 3);
    out.str("");
    writeUtefProblem(out, "0.42.0", &bytes, "It is no image", "wrong-file", 1);
    CHECK(linesOf(out.str())[0].field("image"));
}

TEST_SUITE_END();

} // namespace
