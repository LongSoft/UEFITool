/* utef_json_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Tests of reading and writing lines of JSON.
 */

#include <string>

#include "../../common/utef/json.h"
#include "unit_tests.h"

namespace {

TEST_SUITE_BEGIN("UTEF JSON");

// What is wrong with a line, or nothing
static std::string faultOf(const std::string & line)
{
    JsonValue value;
    std::string problem;
    const bool isRead = readJson(line, value, problem);
    CHECK(isRead == problem.empty());
    return problem;
}

TEST_CASE("a line is read with all it holds")
{
    JsonValue value;
    std::string problem;
    REQUIRE(readJson("{\"kind\":\"item\", \"at\":9007199254740991,\"list\":[1,{\"size\":0}],"
                     "\"allowed\":true,\"no\":false,\"none\":null\t}",
                     value, problem));
    REQUIRE(value.kind == JsonKinds::Object);
    REQUIRE(value.field("kind"));
    CHECK(value.field("kind")->text == "item");
    CHECK(value.field("at")->number == 9007199254740991ULL);
    REQUIRE(value.field("list")->items.size() == 2);
    CHECK(value.field("list")->items[1].field("size")->kind == JsonKinds::Number);
    CHECK(value.field("allowed")->isTrue);
    CHECK_FALSE(value.field("no")->isTrue);
    CHECK(value.field("none")->kind == JsonKinds::Null);
    CHECK_FALSE(value.field("other"));
    CHECK_FALSE(value.items[0].field("kind")); // A text has no fields
}

TEST_CASE("escaped characters are read as UTF-8")
{
    JsonValue value;
    std::string problem;
    REQUIRE(
        readJson("[\"\\\"\\\\\\/\\b\\f\\n\\r\\t\\u0041\\u00e9\\u20AC\\ud83d\\ude00\\u0000\"]", value, problem));
    CHECK(value.items[0].text == std::string("\"\\/\b\f\n\r\tA\xC3\xA9\xE2\x82\xAC\xF0\x9F\x98\x80\0", 19));
}

TEST_CASE("what isn't JSON is refused")
{
    static const char* const lines[] = {
        "",          " ",    "{",     "}",          "{\"a\"}",     "{\"a\":}", "{\"a\":1,}", "{\"a\":1 \"b\":2}",
        "{a:1}",     "[1,]", "[1 2]", "{\"a\":1}{", "{\"a\":1} x", "\"a",      "\"\\x\"",    "\"\\u12G4\"",
        "\"\\u12\"", "tru",  "01",    "+1",         "'a'",         "\"a\nb\"", "nul",        "[1,\r2]",
        "[1,\n2]"
    };
    for (size_t i = 0; i < sizeof(lines) / sizeof(lines[0]); i++) {
        CAPTURE(lines[i]);
        CHECK_FALSE(faultOf(lines[i]).empty());
    }
}

TEST_CASE("what JSON allows and the format doesn't is refused with the reason")
{
    CHECK(faultOf("{\"a\":1,\"a\":1}") == "field \"a\" is there twice");
    CHECK(faultOf("{\"a\":-1}") == "a number is negative");
    CHECK(faultOf("{\"a\":1.0}") == "a number isn't whole");
    CHECK(faultOf("{\"a\":1e3}") == "a number isn't whole");
    CHECK(faultOf("{\"a\":9007199254740992}") == "a number is too large");
    CHECK(faultOf("{\"a\":99999999999999999999999}") == "a number is too large");
}

TEST_CASE("text that is no whole characters is refused")
{
    static const char* const texts[] = { "\\ud800",
                                         "\\udc00",
                                         "\\ud800\\u0041",
                                         "\\ud800x", // Halves of a character
                                         "\xFF",
                                         "\xC3",
                                         "\xC3(",
                                         "\xC0\x80",
                                         "\xE0\x80\x80",
                                         "\xED\xA0\x80",
                                         "\xF4\x90\x80\x80",
                                         "\xF8\x88\x80\x80\x80" };
    for (size_t i = 0; i < sizeof(texts) / sizeof(texts[0]); i++) {
        CAPTURE(i);
        CHECK(faultOf("\"" + std::string(texts[i]) + "\"") == "a text has something that is no character");
    }
}

TEST_CASE("values that lie too deep are refused before they take the stack")
{
    CHECK(faultOf(std::string(64, '[') + std::string(64, ']')).empty());
    CHECK(faultOf(std::string(65, '[') + std::string(65, ']')) == "values lie too deep in each other");
    CHECK(faultOf(std::string(1000000, '[')) == "values lie too deep in each other");
}

TEST_CASE("a line that is written has its fields in their order, and is read back as the same")
{
    JsonObject inner;
    inner.number("at", 5).number("size", 0);
    std::vector<JsonObject> list(2, inner);
    JsonObject object;
    object.text("kind", "item").text("empty", "").number("large", 9007199254740991ULL).boolean("allowed", false);
    object.object("inner", inner).list("place", list).list("none", std::vector<JsonObject>());
    CHECK(object.str()
          == "{\"kind\":\"item\",\"large\":9007199254740991,\"allowed\":false,\"inner\":{\"at\":5,\"size\":0},"
             "\"place\":[{\"at\":5,\"size\":0},{\"at\":5,\"size\":0}]}");
    CHECK(faultOf(object.str()).empty());
}

TEST_CASE("a text for people is written up to a length, and a value of another kind as a whole")
{
    // Two bytes in each character
    std::string longest;
    for (int i = 0; i < 0x10000; i++)
        longest += "\xC3\xA9";
    JsonObject object;
    object.text("fits", longest).text("long", longest + "a").form("bytes", longest + "a");
    JsonValue value;
    std::string problem;
    REQUIRE(readJson(object.str(), value, problem));
    CHECK(value.field("fits")->text == longest);
    CHECK(value.field("long")->text == longest.substr(0, 2 * 0xFFFD) + "...");
    CHECK(value.field("bytes")->text == longest + "a");
}

TEST_CASE("any bytes become text that can be read")
{
    std::string all;
    for (int i = 0; i < 256; i++)
        all += (char)i;
    JsonObject object;
    object.text("a", all).text("b", "\xC3\xA9\xE2\x82\xAC\xF0\x9F\x98\x80").text("c", "x\xE2\x82y");
    JsonValue value;
    std::string problem;
    REQUIRE(readJson(object.str(), value, problem));
    CHECK(value.field("a")->text.substr(0, 128) == all.substr(0, 128));
    CHECK(value.field("a")->text.size() == 128 + 128 * 3); // Each other byte is a character that can't be read
    CHECK(value.field("b")->text == "\xC3\xA9\xE2\x82\xAC\xF0\x9F\x98\x80");
    CHECK(value.field("c")->text == "x\xEF\xBF\xBDy");
    CHECK(object.str().find('\n') == std::string::npos);
}

TEST_SUITE_END();

}
