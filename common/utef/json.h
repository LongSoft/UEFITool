/* json.h

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#ifndef JSON_H
#define JSON_H

#include <string>
#include <vector>

#include "../basetypes.h"

// The JSON of UTEF, the exchange format that utef.md describes. It allows less than others do: no field twice,
// only whole numbers from 0 to 2^53 - 1, only whole characters, and no spaces but tabs and spaces

namespace JsonKinds {
enum : UINT8 { Boolean = 1, Number = 2, Text = 3, List = 4, Object = 5, Null = 6 };
}

struct JsonValue {
    UINT8 kind;
    bool isTrue;
    UINT64 number;
    std::string text;               // In UTF-8. It can hold any character, zero too
    std::vector<JsonValue> items;   // Of a list, or the values of an object
    std::vector<std::string> names; // Those of an object's fields, one for each item

    JsonValue() : kind(0), isTrue(false), number(0) { }
    // The value of a field, or NULL if there is none
    const JsonValue* field(const std::string & name) const;
};

// Reads the one value of a line. If it isn't as it has to be, returns false and says what is wrong
bool readJson(const std::string & line, JsonValue & value, std::string & problem);

// Writes an object, with its fields in the order they are added. Empty texts and lists are left out, and texts for
// people that are too long for the format are shortened
class JsonObject {
public:
    JsonObject & text(const char* name, const std::string & value);
    // For values that stand for something else, such as bytes in hex digits, which stay as long as they are
    JsonObject & form(const char* name, const std::string & value);
    JsonObject & number(const char* name, const UINT64 value);
    JsonObject & boolean(const char* name, const bool value);
    JsonObject & object(const char* name, const JsonObject & value);
    JsonObject & list(const char* name, const std::vector<JsonObject> & values);
    std::string str() const { return "{" + fields + "}"; }

private:
    std::string fields;
    void add(const char* name, const std::string & value);
};

#endif // JSON_H
