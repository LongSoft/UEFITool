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

#include <cstddef>
#include <fstream>
#include <iterator>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#include "../../common/formats/amd/amd_microcode.h"
#include "../../common/types.h"
#include "../../common/utef/json.h"
#include "../../common/utef/lines.h"
#include "../../common/utef/treewriter.h"
#include "image_helpers.h"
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
          writer(image, "UEFIExtract", "0.42.0", hasInfo),
          data(writer.data())
    {
        std::ostringstream out;
        writer.write(out, &data);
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
    UtefTreeWriter(image, "UEFIExtract", "0.42.0").write(out, NULL);
    const std::vector<JsonValue> lines = linesOf(out.str());
    CHECK_FALSE(lines.front().field("data"));
    CHECK(lines.front().field("image"));
    CHECK(textIn(lines.front(), "program") == "UEFIExtract");
    CHECK(textIn(lines.front(), "program_version") == "0.42.0");
}

// An image with a partition whose data goes on in front of it, and an item in it that lies in both parts
struct SplitImage {
    TreeModel model;
    UModelIndex root;
    UModelIndex rest;
    UModelIndex partition;
    std::vector<Message> messages;
    UByteArray bytes;

    explicit SplitImage(const bool isPacked = false)
    {
        const UByteArray first(0x40, 'a');
        const UByteArray second(0x20, 'b');
        const UByteArray whole = first + second;
        bytes = second + UByteArray(0x10, 'c') + first;
        root = model.addItem(0, Types::Image, Subtypes::IntelImage, UString("image"), UString(), UString(),
                             UByteArray(), bytes, UByteArray());
        if (isPacked) {
            model.setCompressed(root, true);
            model.setUncompressedData(root, bytes);
        }
        rest = addPartition(0, second, root);
        partition = addPartition(0x30, first, root);
        model.setUncompressedData(partition, whole);
        SPLIT_ITEM_RECORD splitRecord = { };
        splitRecord.firstSize = 0x40;
        splitRecord.restBase = 0;
        CHECK(model.addRecord(partition, splitRecord));
        SPLIT_ITEM_REST_RECORD restRecord = { };
        restRecord.itemBase = 0x30;
        CHECK(model.addRecord(rest, restRecord));
        addPartition(0, whole.mid(0, 0x30), partition);
        addPartition(0x30, whole.mid(0x30, 0x20), partition);
        addPartition(0x50, whole.mid(0x50, 0x10), partition);
    }

    UModelIndex addPartition(const UINT32 offset, const UByteArray & data, const UModelIndex & parent)
    {
        return model.addItem(offset, Types::CpdPartition, Subtypes::CodeCpdPartition, UString("code"), UString(),
                             UString(), UByteArray(), data, UByteArray(), parent);
    }

    std::vector<JsonValue> lines() const
    {
        const ParsedImage image = { bytes, model, messages };
        std::ostringstream out;
        UtefTreeWriter(image, "UEFIExtract", "0.42.0").write(out, NULL);
        return linesOf(out.str());
    }
};

TEST_CASE("items of joined data say where in the image they are, in the order of the image")
{
    const std::vector<JsonValue> items = ofKind(SplitImage().lines(), "item");
    REQUIRE(items.size() == 6);
    const JsonValue & rest = items[1];
    const JsonValue & partition = items[2];
    CHECK_FALSE(rest.field("inner"));
    CHECK_FALSE(rest.field("image_ranges"));
    REQUIRE(rest.field("continues"));
    CHECK(textIn(*rest.field("continues"), "path") == "0.1");
    CHECK(textIn(*rest.field("continues"), "type") == "cpd-partition");
    CHECK(numberIn(rest.field("continues")->field("place")->items[0], "at") == 0x30);
    REQUIRE(partition.field("inner"));
    CHECK(numberIn(*partition.field("inner"), "at") == 0x70);
    CHECK(numberIn(*partition.field("inner"), "size") == 0x60);
    CHECK_FALSE(partition.field("packing"));
    CHECK_FALSE(partition.field("image_ranges"));
    CHECK_FALSE(partition.field("continues"));

    const struct {
        UINT64 at;
        std::vector<UINT64> ranges;
    } inner[] = {
        { 0x70, { 0x30, 0x30 } },
        { 0xA0, { 0, 0x10, 0x60, 0x10 } }, // Its second part comes first in the image
        { 0xC0, { 0x10, 0x10 } },
    };
    for (size_t i = 0; i < sizeof(inner) / sizeof(inner[0]); i++) {
        CAPTURE(i);
        CHECK(numberIn(items[3 + i], "at") == inner[i].at);
        const JsonValue* const ranges = items[3 + i].field("image_ranges");
        REQUIRE(ranges);
        std::vector<UINT64> found;
        for (const JsonValue & range : ranges->items) {
            found.push_back(numberIn(range, "at"));
            found.push_back(numberIn(range, "size"));
        }
        CHECK(found == inner[i].ranges);
    }
}

TEST_CASE("a partition in two parts that lies in unpacked data is written with its first part alone")
{
    const std::vector<JsonValue> lines = SplitImage(true).lines();
    const std::vector<JsonValue> items = ofKind(lines, "item");
    // The first item in the partition is wholly in the first part, and the other two aren't
    REQUIRE(items.size() == 4);
    CHECK(textIn(items[3], "path") == "0.1.0");
    CHECK(numberIn(items[3], "at") == 0x70 + 0x30);
    for (const JsonValue & item : items) {
        CHECK_FALSE(item.field("continues"));
        CHECK_FALSE(item.field("image_ranges"));
        CHECK((item.field("inner") != NULL) == (textIn(item, "path") == "0"));
    }
    const std::vector<JsonValue> messages = ofKind(lines, "message");
    REQUIRE(messages.size() == 1);
    CHECK(textIn(messages[0], "code") == "joined-data-left-out");
    CHECK(textIn(*messages[0].field("item"), "path") == "0.1");
}

// An image of items in each other, one below the last one each
static std::vector<JsonValue> nested(const int depth, const size_t messageSize)
{
    TreeModel model;
    const UByteArray bytes(depth, 'a');
    UModelIndex index;
    std::vector<Message> messages;
    for (int i = 0; i < depth; i++) {
        const UINT8 type = i == 0 ? Types::Image : Types::Padding;
        // Each is a byte shorter than the one around it, as two of a type can't have the same place
        index = model.addItem(0, type, 0, UString("item"), UString(), UString(), UByteArray(),
                              bytes.left(depth - i), UByteArray(), index);
        if (messageSize > 0) {
            const UString text = uFromUtf8(std::string(messageSize, 'm'));
            const Message message = { MessageLevels::Info, 1, text, index };
            messages.push_back(message);
        }
    }
    const ParsedImage image = { bytes, model, messages };
    std::ostringstream out;
    UtefTreeWriter(image, "UEFIExtract", "0.42.0").write(out, NULL);
    return linesOf(out.str());
}

TEST_CASE("a padding that fills another one is written with it as one item")
{
    TreeModel model;
    const UByteArray bytes(0x20, 'a');
    const UModelIndex root = model.addItem(0, Types::Image, 0, UString("image"), UString(), UString(),
                                           UByteArray(), bytes, UByteArray());
    const UModelIndex outer = model.addItem(0, Types::Padding, 0, UString("outer"), UString(), UString(),
                                            UByteArray(), bytes, UByteArray(), root);
    const UModelIndex inner = model.addItem(0, Types::Padding, 0, UString("inner"), UString(), UString(),
                                            UByteArray(), bytes, UByteArray(), outer);
    model.addItem(0, Types::Padding, 0, UString("first"), UString(), UString(), UByteArray(), bytes.left(8),
                  UByteArray(), inner);
    const UModelIndex last = model.addItem(8, Types::Padding, 0, UString("last"), UString(), UString(),
                                           UByteArray(), bytes.mid(8), UByteArray(), inner);
    const std::vector<Message> messages = { { MessageLevels::Info, 1, UString("of the outer"), outer },
                                            { MessageLevels::Info, 1, UString("of the inner"), inner },
                                            { MessageLevels::Info, 1, UString("of the last"), last } };
    const ParsedImage image = { bytes, model, messages };
    std::ostringstream out;
    UtefTreeWriter(image, "UEFIExtract", "0.42.0").write(out, NULL);

    std::string found;
    for (const JsonValue & line : linesOf(out.str())) {
        if (textIn(line, "kind") == "item")
            found += textIn(line, "path") + " " + textIn(line, "name") + "\n";
        if (textIn(line, "kind") == "message")
            found += textIn(*line.field("item"), "path") + ": " + textIn(line, "text") + "\n";
    }
    CHECK(found
          == "0 image\n0.0 outer\n0.0: of the outer\n0.0: of the inner\n"
             "0.0.0 first\n0.0.1 last\n0.0.1: of the last\n");
    // Lines of other streams name them by the same paths
    CHECK(utefPointer(model, inner).str() == utefPointer(model, outer).str());
    CHECK(utefPointer(model, last).str().find("\"path\":\"0.0.1\"") != std::string::npos);
}

TEST_CASE("items that lie too deep are left out with all that would follow, and a message says so")
{
    const std::vector<JsonValue> whole = nested(128, 0);
    CHECK(ofKind(whole, "item").size() == 128);
    CHECK(ofKind(whole, "message").empty());
    const std::vector<JsonValue> cut = nested(130, 0);
    CHECK(ofKind(cut, "item").size() == 128);
    const std::vector<JsonValue> messages = ofKind(cut, "message");
    REQUIRE(messages.size() == 1);
    CHECK(textIn(messages[0], "code") == "items-left-out");
    CHECK(textIn(messages[0], "level") == "warning");
    CHECK(textIn(*messages[0].field("item"), "path") == textIn(ofKind(cut, "item").back(), "path"));
    CHECK(textIn(cut.back(), "exit") == "done");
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
        UtefTreeWriter(image, "UEFIExtract", "0.42.0").write(out, NULL);
        CHECK(out.str().find(cases[i].text) != std::string::npos);
        CHECK(out.str().find("\"address\":\"0xfff0b760\"") != std::string::npos);
    }
}

TEST_CASE("microcode updates name the processor they are for")
{
    TreeModel model;
    const UModelIndex root = model.addItem(0, Types::Image, Subtypes::UefiImage, UString("image"), UString(),
                                           UString(), UByteArray(), UByteArray(0x1000, 'a'), UByteArray());
    const std::string intel = microcodeFor(0x906EA, 0x400);
    std::string amd(0x400, '\0');
    put(amd, offsetof(AMD_MICROCODE_HEADER, ProcessorSignature), 0xA210, 2);
    const struct {
        UINT8 type;
        std::string body;
        const char* text;
    } cases[] = {
        { Types::IntelMicrocode, intel, ",\"microcode\":\"0x906ea\"," },
        { Types::AmdMicrocode, amd, ",\"microcode\":\"0xa210\"," },
        { Types::Padding, intel, NULL },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        const UByteArray body(cases[i].body.data(), (int)cases[i].body.size());
        model.addItem((UINT32)(i * 0x400), cases[i].type, 0, UString("item"), UString(), UString(), UByteArray(),
                      body, UByteArray(), root);
    }
    const std::vector<Message> messages;
    const UByteArray bytes = model.body(root);
    const ParsedImage image = { bytes, model, messages };
    std::ostringstream out;
    UtefTreeWriter(image, "UEFIExtract", "0.42.0").write(out, NULL);
    const std::string stream = out.str();
    std::istringstream lines(stream);
    std::string line;
    std::getline(lines, line); // The start
    std::getline(lines, line); // The image
    CHECK(line.find("\"microcode\"") == std::string::npos);
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::getline(lines, line);
        if (cases[i].text)
            CHECK(line.find(cases[i].text) != std::string::npos);
        else
            CHECK(line.find("\"microcode\"") == std::string::npos);
    }
}

TEST_CASE("a stream says who wrote it, by a version without its date")
{
    CHECK(utefVersion("0.42.0 (Jan 01 2026)") == "0.42.0");
    CHECK(utefVersion("0.42.0") == "0.42.0");
    const Parsed parsed(volumeOf(fileWith('A', 0x20), fileWith('B', 0x20), padFile(0x200)));
    const ParsedImage image = parsed.image();
    std::ostringstream out;
    UtefTreeWriter(image, "UEFITool", "0.42.0").write(out, NULL);
    const JsonValue start = linesOf(out.str())[0];
    CHECK(textIn(start, "program") == "UEFITool");
    CHECK(textIn(start, "program_version") == "0.42.0");
}

TEST_SUITE_END();

} // namespace
