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

#define MAX_DEPTH             16 // The format has three levels, and unknown fields can have a few more
#define LARGEST_NUMBER        9007199254740991ULL // 2^53 - 1, up to which every reader of JSON is exact
#define REPLACEMENT_CHARACTER "\xEF\xBF\xBD"      // U+FFFD in UTF-8

#define UNIT_DIGITS      4
#define HEX_DIGITS       "0123456789abcdefABCDEF"
#define HEX_BASE         16
#define DECIMAL_BASE     10
#define DELETE_CHARACTER 0x7F

// In UTF-8, each byte of a character but the first one has these two bits, and six of the character
#define NEXT_BYTE      0x80
#define NEXT_BYTE_MASK 0xC0
#define NEXT_BYTE_BITS 6

// In UTF-16, characters from this one on have two halves with ten bits each
#define FIRST_LARGE_CHARACTER 0x10000
#define FIRST_HALF            0xD800
#define SECOND_HALF           0xDC00
#define HALVES_END            0xE000
#define HALF_BITS             10

struct ByteLimits {
    UINT8 lowest;
    UINT8 highest;
};

// The bytes that characters of one, two, three and four bytes begin with
static const ByteLimits firstBytes[] = { { 0x00, 0x7F }, { 0xC2, 0xDF }, { 0xE0, 0xEF }, { 0xF0, 0xF4 } };
// The first bytes that not every byte can follow, and those that can. The others would make a form longer than
// needed, half of a character in UTF-16, or one over U+10FFFF
static const UINT8 choosyBytes[] = { 0xE0, 0xED, 0xF0, 0xF4 };
static const ByteLimits secondBytes[] = { { 0xA0, 0xBF }, { 0x80, 0x9F }, { 0x90, 0xBF }, { 0x80, 0x8F } };

static bool isIn(const ByteLimits & limits, const UINT8 byte)
{
    return byte >= limits.lowest && byte <= limits.highest;
}

static bool isSecondByte(const UINT8 first, const UINT8 second)
{
    for (size_t i = 0; i < sizeof(choosyBytes); i++) {
        if (first == choosyBytes[i])
            return isIn(secondBytes[i], second);
    }
    return true;
}

// How many bytes a character has that begins with this one, or 0 if none does
static size_t characterSize(const UINT8 first)
{
    for (size_t i = 0; i < sizeof(firstBytes) / sizeof(firstBytes[0]); i++) {
        if (isIn(firstBytes[i], first))
            return i + 1;
    }
    return 0;
}

// The size of the character at the offset, or 0 if there is none. Then badSize is how many bytes of one are there
static size_t characterSizeAt(const std::string & text, const size_t offset, size_t & badSize)
{
    const UINT8 first = (UINT8)text[offset];
    const size_t size = characterSize(first);
    badSize = 1; // Of a whole character it is never larger than the size
    for (size_t i = 1; i < size; i++) {
        if (offset + i >= text.size())
            return 0;
        const UINT8 next = (UINT8)text[offset + i];
        if ((next & NEXT_BYTE_MASK) != NEXT_BYTE || (i == 1 && !isSecondByte(first, next)))
            return 0;
        badSize = i + 1;
    }
    return size;
}

std::string wholeCharacters(const std::string & text)
{
    std::string whole;
    size_t badSize = 0;
    for (size_t offset = 0; offset < text.size();) {
        const size_t size = characterSizeAt(text, offset, badSize);
        if (size == 0)
            whole += REPLACEMENT_CHARACTER;
        else
            whole.append(text, offset, size);
        offset += std::max(size, badSize);
    }
    return whole;
}

static std::string characterToUtf8(const UINT32 character)
{
    // The first characters that need two, three and four bytes, and what the first byte has besides its bits
    static const UINT32 limits[] = { 0x80, 0x800, FIRST_LARGE_CHARACTER };
    static const UINT8 marks[] = { 0x00, 0xC0, 0xE0, 0xF0 };
    size_t last = 0;
    while (last < sizeof(limits) / sizeof(limits[0]) && character >= limits[last])
        last++;
    std::string text(last + 1, '\0');
    UINT32 rest = character;
    for (size_t i = last; i > 0; i--, rest >>= NEXT_BYTE_BITS)
        text[i] = (char)(NEXT_BYTE | (rest & (UINT8)~NEXT_BYTE_MASK));
    text[0] = (char)(marks[last] | rest);
    return text;
}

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
        while (offset < line.size() && strchr(" \t\r\n", line[offset]) && line[offset] != '\0')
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
            if (depth == MAX_DEPTH)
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
        if (takeWord("null"))
            return fail("a value is null");
        return fail("there is something that is no value");
    }

    bool readNumber(JsonValue & value)
    {
        value.kind = JsonKinds::Number;
        const bool beginsWithZero = line[offset] == '0';
        const size_t start = offset;
        for (; isDigit(); offset++) {
            // Larger ones don't get any larger, so nothing overflows
            if (value.number <= LARGEST_NUMBER)
                value.number = value.number * DECIMAL_BASE + (UINT64)(line[offset] - '0');
        }
        if (offset < line.size() && strchr(".eE", line[offset]) && line[offset] != '\0')
            return fail("a number isn't whole");
        if (beginsWithZero && offset - start > 1)
            return fail("a number begins with a zero");
        return value.number <= LARGEST_NUMBER || fail("a number is too large");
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
        text += characterToUtf8(character);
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
