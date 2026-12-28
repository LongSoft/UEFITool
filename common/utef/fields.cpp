/* fields.cpp

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#include "fields.h"

#include "characters.h"
#include "limits.h"

const JsonValue* Fields::take(const char* name, const UINT8 kind, const bool isNeeded)
{
    const JsonValue* const value = object.field(name);
    taken.insert(name);
    if (!value) {
        if (isNeeded)
            refuse("The field \"" + std::string(name) + "\" is missing");
        return NULL;
    }
    const bool isEmpty =
        (kind == JsonKinds::Text && value->text.empty()) || (kind == JsonKinds::List && value->items.empty());
    if (value->kind == kind && !isEmpty)
        return value;
    refuseForm(name);
    return NULL;
}

std::string Fields::text(const char* name, const bool isNeeded)
{
    const JsonValue* const value = take(name, JsonKinds::Text, isNeeded);
    return value ? value->text : std::string();
}

std::string Fields::words(const char* name, const bool isNeeded)
{
    const std::string value = text(name, isNeeded);
    if (characterCount(value) > UtefLimits::Characters)
        refuse("The field \"" + std::string(name) + "\" is too long");
    return value;
}

UINT64 Fields::number(const char* name, const bool isNeeded)
{
    const JsonValue* const value = take(name, JsonKinds::Number, isNeeded);
    return value ? value->number : 0;
}

void Fields::refuse(const std::string & why)
{
    if (problem.empty())
        problem = why;
}

void Fields::refuseRest()
{
    for (const std::string & name : object.names) {
        if (taken.count(name) == 0 && name.compare(0, 2, "x-") != 0)
            refuse("The field \"" + printable(name) + "\" isn't known here, and could be a condition");
    }
}
