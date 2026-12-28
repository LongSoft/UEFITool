/* utef_names_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Tests of the fixed names of types and subtypes.
 */

#include <fstream>
#include <iterator>
#include <set>
#include <string>
#include <vector>

#include "../../common/types.h"
#include "../../common/utef/json.h"
#include "../../common/utef/names.h"
#include "unit_tests.h"

namespace {

TEST_SUITE_BEGIN("UTEF names");

static const int numNumbers = 256;

static JsonValue readSchema()
{
    std::ifstream file(UEFITOOL_UTEF_SCHEMA);
    std::string text((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    for (char & c : text) {
        if (c == '\n')
            c = ' ';
    }
    JsonValue schema;
    std::string problem;
    readJson(text, schema, problem);
    CHECK(problem == "");
    return schema;
}

// What the fields lead to one after the other, such as a definition
static const JsonValue & inside(const JsonValue & value, const std::vector<std::string> & fields)
{
    const JsonValue* found = &value;
    for (const std::string & field : fields) {
        found = found->field(field);
        INFO(field);
        REQUIRE(found);
    }
    return *found;
}

static std::set<std::string> textsOf(const JsonValue & list)
{
    std::set<std::string> texts;
    for (const JsonValue & item : list.items)
        texts.insert(item.text);
    CHECK(texts.size() == list.items.size());
    return texts;
}

TEST_CASE("the schema lists the types there are")
{
    const JsonValue schema = readSchema();
    std::set<std::string> names;
    for (int type = 0; type < numNumbers; type++) {
        const char* name = utefTypeName(static_cast<UINT8>(type));
        // The root is no item, and every other type has a text in the window
        CHECK((name != NULL)
              == (type != Types::Root && itemTypeToUString(static_cast<UINT8>(type)).left(7) != "Unknown"));
        if (!name)
            continue;
        CHECK(names.insert(name).second);
        CHECK(utefTypeOfName(name) == type);
    }
    CHECK(names == textsOf(inside(schema, { "$defs", "type", "enum" })));
    CHECK(utefTypeOfName("root") == 0);
    CHECK(utefTypeOfName("") == 0);
}

TEST_CASE("the schema lists the subtypes of each type")
{
    const JsonValue schema = readSchema();
    std::set<std::string> typesWithSubtypes;
    for (const JsonValue & rule : inside(schema, { "$defs", "line-item", "allOf" }).items) {
        const JsonValue* const then = rule.field("then");
        const JsonValue* const properties = then ? then->field("properties") : NULL;
        if (!properties || !properties->field("subtype"))
            continue;
        const std::set<std::string> listed = textsOf(inside(*properties, { "subtype", "enum" }));
        for (const std::string & type : textsOf(inside(rule, { "if", "properties", "type", "enum" }))) {
            INFO(type);
            CHECK(typesWithSubtypes.insert(type).second);
            std::set<std::string> names;
            for (int subtype = 0; subtype < numNumbers; subtype++) {
                const char* name = utefSubtypeName(utefTypeOfName(type), static_cast<UINT8>(subtype));
                REQUIRE(name);
                CHECK((names.insert(name).second || std::string(name) == "unknown"));
            }
            CHECK(names == listed);
        }
    }
    for (int type = 0; type < numNumbers; type++) {
        const char* name = utefTypeName(static_cast<UINT8>(type));
        const bool isListed = name && typesWithSubtypes.count(name) != 0;
        CHECK((utefSubtypeName(static_cast<UINT8>(type), 0) != NULL) == isListed);
    }
}

TEST_CASE("the schema lists the ways of packing")
{
    std::set<std::string> names;
    for (int number = 0; number < numNumbers; number++) {
        INFO(number);
        const UINT8 algorithm = static_cast<UINT8>(number);
        const char* name = utefPackingName(algorithm);
        CHECK((name == NULL) == (algorithm == COMPRESSION_ALGORITHM_NONE));
        if (!name)
            continue;
        const bool isKnown = compressionTypeToUString(algorithm).left(7) != "Unknown";
        CHECK((std::string(name) != "unknown") == isKnown);
        CHECK((names.insert(name).second || !isKnown));
    }
    CHECK(names == textsOf(inside(readSchema(), { "$defs", "line-item", "properties", "packing", "enum" })));
}

TEST_CASE("the name of a subtype leads back to it")
{
    UINT8 subtype = 0;
    REQUIRE(utefSubtypeOfName(Types::Region, "me", subtype));
    CHECK(subtype == Subtypes::MeRegion);
    REQUIRE(utefSubtypeOfName(Types::Region, "bios-l2", subtype));
    CHECK(std::string(utefSubtypeName(Types::Region, subtype)) == "bios-l2");
    CHECK_FALSE(utefSubtypeOfName(Types::Region, "unknown", subtype));
    CHECK_FALSE(utefSubtypeOfName(Types::Region, "pe32", subtype));
    CHECK_FALSE(utefSubtypeOfName(Types::FreeSpace, "me", subtype));
    CHECK_FALSE(utefSubtypeOfName(0, "me", subtype));
}

TEST_CASE("names of subtypes leave out what the type says")
{
    CHECK(std::string(utefSubtypeName(Types::Volume, Subtypes::Ffs2Volume)) == "ffs2");
    CHECK(std::string(utefSubtypeName(Types::Region, Subtypes::PspL2DirectoryRegion)) == "psp-l2");
    CHECK(std::string(utefSubtypeName(Types::File, 0x07)) == "dxe-driver");
    const UINT8 unknownSegment = Subtypes::UnknownCbfsPayloadSegment;
    CHECK(std::string(utefSubtypeName(Types::CbfsPayloadSegment, unknownSegment)) == "unknown");
    CHECK(std::string(utefSubtypeName(Types::Section, 0x1A)) == "phoenix-pe32");
    CHECK(std::string(utefSubtypeName(Types::Section, 0xEE)) == "unknown");
    CHECK_FALSE(utefSubtypeName(Types::FreeSpace, 0));
}

TEST_SUITE_END();

} // namespace
