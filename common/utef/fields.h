/* fields.h

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#ifndef FIELDS_H
#define FIELDS_H

#include <set>
#include <string>

#include "json.h"

// Takes the fields of an object one by one. Every one has to be taken, or be somebody's own addition. The first
// thing that is wrong stays the problem of the line
class Fields {
public:
    Fields(const JsonValue & fieldsOf, std::string & firstProblem) : object(fieldsOf), problem(firstProblem) { }

    bool has(const char* name) const { return object.field(name) != NULL; }
    // NULL if the field isn't there, which is a problem too if it is needed, or is of another kind or empty
    const JsonValue* take(const char* name, const UINT8 kind, const bool isNeeded = true);
    std::string text(const char* name, const bool isNeeded = true);
    // A text for people, which the format limits
    std::string words(const char* name, const bool isNeeded = true);
    UINT64 number(const char* name, const bool isNeeded = true);

    void refuse(const std::string & why);
    void refuseForm(const char* name) { refuse("The field \"" + std::string(name) + "\" has a wrong value"); }
    void refuseRest();
    bool isRight() const { return problem.empty(); }

private:
    const JsonValue & object;
    std::string & problem;
    std::set<std::string> taken;
};

#endif // FIELDS_H
