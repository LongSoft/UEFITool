/* lines.h

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#ifndef LINES_H
#define LINES_H

#include <string>
#include <vector>

#include "../basetypes.h"
#include "../ubytearray.h"
#include "json.h"
#include "places.h"

// The parts that lines of UTEF have in common, whatever their stream is about

// The type of an item in a word, "unknown" for one that has none
std::string utefTypeText(const UINT8 type);

// An address or a value of the processor
std::string utefHex(const UINT64 number);

JsonObject utefRange(const UINT64 at, const UINT64 size);
std::vector<JsonObject> utefRanges(const ItemPlace & place);

// An item that a line points to, with its path as a hint
JsonObject utefPointer(const ItemPointer & pointer, const std::string & path);
JsonObject utefPointer(const TreeModel & model, const UModelIndex & index);

// The version of a program without the date behind it, so that the same input always gives the same text
std::string utefVersion(const std::string & programVersion);

// The hash and size of a file
JsonObject utefFile(const UByteArray & bytes);

// The lines between the first one of a stream and the last one, which a reader refuses if there are too many
class UtefLines {
public:
    UtefLines() : count(0), leftOut(0), leftOutOfLists(0) { }

    // Returns false for a line that has no room, and leaves it out. There is always room for a few needed ones
    bool add(const JsonObject & line, const bool isNeeded = false);
    // As many of the values, from the first one on, as fit into a line with another such list and a long text
    std::vector<JsonObject> listForLine(const std::vector<JsonObject> & values);
    bool isEmpty() const { return count == 0; }
    void tellLeftOut(); // With a line about what had no room, if there is anything
    const std::string & str() const { return text; }

private:
    std::string text;
    UINT64 count;
    UINT64 leftOut;
    UINT64 leftOutOfLists;
};
JsonObject utefStart(const std::string & content, const std::string & program, const std::string & version);

// Says that something isn't here. The format has one code for whatever a stream lacks, so that a program can look
// for it
JsonObject utefLeftOut(const std::string & text);

// What kept a program from its work
JsonObject utefProblem(const std::string & text);

// The last line. The result in a word is one of the schema
JsonObject utefEnd(const std::string & exit, const UINT64 exitCode);

#endif // LINES_H
