/* json.cpp

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#include "json.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <set>

#include "characters.h"
#include "limits.h"

#define UNIT_DIGITS      4
#define HEX_DIGITS       "0123456789abcdefABCDEF"
#define HEX_BASE         16
#define DECIMAL_BASE     10
#define DELETE_CHARACTER 0x7F

// In UTF-16, characters from this one on have two halves with ten bits each
#define FIRST_LARGE_CHARACTER 0x10000
#define FIRST_HALF            0xD800
#define SECOND_HALF           0xDC00
#define HALVES_END            0xE000
#define HALF_BITS             10

namespace {

class JsonReader {
public:
    explicit JsonReader(const std::string & readLine) : line(readLine), offset(0) { }

    bool read(JsonValue & value)
    {
        if (!readValue(value, 0))
            return false;
        skipSpaces();
        return offset == line.size() || fail("there is something behind the end of the value");
    }

    std::string problem;

private:
    const std::string & line;
    size_t offset;

    bool fail(const std::string & text)
    {
        problem = text;
        return false;
    }

    void skipSpaces()
    {
        while (offset < line.size() && (line[offset] == ' ' || line[offset] == '\t'))
            offset++;
    }

    // Steps over the character if it is the next one behind spaces
    bool take(const char character)
    {
        skipSpaces();
        if (offset >= line.size() || line[offset] != character)
            return false;
        offset++;
        return true;
    }

    bool takeWord(const char* word)
    {
        const size_t size = strlen(word);
        if (line.compare(offset, size, word) != 0)
            return false;
        offset += size;
        return true;
    }

    bool isDigit() const { return offset < line.size() && line[offset] >= '0' && line[offset] <= '9'; }

    bool readValue(JsonValue & value, const UINT32 depth)
    {
        skipSpaces();
        if (offset >= line.size())
            return fail("a value is missing");
        const char first = line[offset];
        if (first == '{' || first == '[') {
            if (depth == UtefLimits::Depth)
                return fail("values lie too deep in each other");
            return first == '{' ? readObject(value, depth) : readList(value, depth);
        }
        if (first == '"') {
            value.kind = JsonKinds::Text;
            return readText(value.text);
        }
        if (first == '-')
            return fail("a number is negative");
        if (isDigit())
            return readNumber(value);
        value.kind = JsonKinds::Boolean;
        value.isTrue = takeWord("true");
        if (value.isTrue || takeWord("false"))
            return true;
        value.kind = JsonKinds::Null;
        return takeWord("null") || fail("there is something that is no value");
    }

    bool readNumber(JsonValue & value)
    {
        value.kind = JsonKinds::Number;
        const bool beginsWithZero = line[offset] == '0';
        const size_t start = offset;
        for (; isDigit(); offset++) {
            // Larger ones don't get any larger, so nothing overflows
            if (value.number <= UtefLimits::Number)
                value.number = value.number * DECIMAL_BASE + (UINT64)(line[offset] - '0');
        }
        if (offset < line.size() && strchr(".eE", line[offset]) && line[offset] != '\0')
            return fail("a number isn't whole");
        if (beginsWithZero && offset - start > 1)
            return fail("a number begins with a zero");
        return value.number <= UtefLimits::Number || fail("a number is too large");
    }

    // The four digits of a character in UTF-16
    bool readUnit(UINT32 & unit)
    {
        const std::string digits = line.substr(offset, UNIT_DIGITS);
        if (digits.size() != UNIT_DIGITS || digits.find_first_not_of(HEX_DIGITS) != std::string::npos)
            return fail("a text has an unknown escaped character");
        unit = (UINT32)strtoul(digits.c_str(), NULL, HEX_BASE);
        offset += UNIT_DIGITS;
        return true;
    }

    bool readEscaped(std::string & text)
    {
        static const std::string escaped = "\"\\/bfnrt";
        static const std::string meant = std::string("\"\\/\b\f") + "\n" + "\r\t";
        const char letter = offset < line.size() ? line[offset] : '\0';
        const size_t found = escaped.find(letter);
        offset++;
        if (found != std::string::npos) {
            text += meant[found];
            return true;
        }
        if (letter != 'u')
            return fail("a text has an unknown escaped character");

        static const char* const HALF_CHARACTER = "a text has something that is no character";
        UINT32 character = 0;
        if (!readUnit(character))
            return false;
        if (character >= SECOND_HALF && character < HALVES_END)
            return fail(HALF_CHARACTER);
        if (character >= FIRST_HALF && character < SECOND_HALF) {
            UINT32 second = 0;
            if (!takeWord("\\u"))
                return fail(HALF_CHARACTER);
            if (!readUnit(second))
                return false;
            if (second < SECOND_HALF || second >= HALVES_END)
                return fail(HALF_CHARACTER);
            character = FIRST_LARGE_CHARACTER + ((character - FIRST_HALF) << HALF_BITS) + (second - SECOND_HALF);
        }
        text += utf8Of(character);
        return true;
    }

    bool readText(std::string & text)
    {
        offset++; // The quotation mark
        size_t badSize = 0;
        while (offset < line.size() && line[offset] != '"') {
            if (line[offset] == '\\') {
                offset++;
                if (!readEscaped(text))
                    return false;
                continue;
            }
            if ((UINT8)line[offset] < ' ')
                return fail("a text has a control character");
            const size_t size = characterSizeAt(line, offset, badSize);
            if (size == 0)
                return fail("a text has something that is no character");
            text.append(line, offset, size);
            offset += size;
        }
        if (offset >= line.size())
            return fail("a text has no end");
        offset++;
        return true;
    }

    bool readList(JsonValue & value, const UINT32 depth)
    {
        value.kind = JsonKinds::List;
        offset++;
        if (take(']'))
            return true;
        do {
            value.items.push_back(JsonValue());
            if (!readValue(value.items.back(), depth + 1))
                return false;
        } while (take(','));
        return take(']') || fail("a list has no end");
    }

    bool readObject(JsonValue & value, const UINT32 depth)
    {
        value.kind = JsonKinds::Object;
        offset++;
        if (take('}'))
            return true;
        std::set<std::string> names;
        do {
            skipSpaces();
            if (offset >= line.size() || line[offset] != '"')
                return fail("a field has no name");
            std::string name;
            if (!readText(name))
                return false;
            if (!names.insert(name).second)
                return fail("field \"" + name + "\" is there twice");
            if (!take(':'))
                return fail("field \"" + name + "\" has no value");
            value.names.push_back(name);
            value.items.push_back(JsonValue());
            if (!readValue(value.items.back(), depth + 1))
                return false;
        } while (take(','));
        return take('}') || fail("an object has no end");
    }
};

}

const JsonValue* JsonValue::field(const std::string & name) const
{
    for (size_t i = 0; i < names.size(); i++) {
        if (names[i] == name)
            return &items[i];
    }
    return NULL;
}

bool readJson(const std::string & line, JsonValue & value, std::string & problem)
{
    value = JsonValue();
    JsonReader reader(line);
    const bool isRead = reader.read(value);
    problem = reader.problem;
    return isRead;
}

static std::string quoted(const std::string & text)
{
    const std::string whole = wholeCharacters(text);
    std::string result = "\"";
    for (size_t i = 0; i < whole.size(); i++) {
        const UINT8 byte = (UINT8)whole[i];
        if (byte == '"' || byte == '\\') {
            result += '\\';
            result += (char)byte;
        }
        else if (byte < ' ' || byte == DELETE_CHARACTER) {
            char escaped[sizeof("\\u0000")];
            snprintf(escaped, sizeof(escaped), "\\u%04x", byte);
            result += escaped;
        }
        else {
            result += (char)byte;
        }
    }
    return result + "\"";
}

void JsonObject::add(const char* name, const std::string & value)
{
    if (!fields.empty())
        fields += ',';
    fields += quoted(name) + ":" + value;
}

JsonObject & JsonObject::text(const char* name, const std::string & value)
{
    return form(name, shortened(value, UtefLimits::Characters));
}

JsonObject & JsonObject::form(const char* name, const std::string & value)
{
    if (!value.empty())
        add(name, quoted(value));
    return *this;
}

JsonObject & JsonObject::number(const char* name, const UINT64 value)
{
    add(name, std::to_string(value));
    return *this;
}

JsonObject & JsonObject::boolean(const char* name, const bool value)
{
    static const char* const words[] = { "false", "true" };
    add(name, words[value]);
    return *this;
}

JsonObject & JsonObject::object(const char* name, const JsonObject & value)
{
    add(name, value.str());
    return *this;
}

JsonObject & JsonObject::list(const char* name, const std::vector<JsonObject> & values)
{
    std::string all;
    for (size_t i = 0; i < values.size(); i++)
        all += "," + values[i].str();
    if (!all.empty())
        add(name, "[" + all.substr(1) + "]");
    return *this;
}
