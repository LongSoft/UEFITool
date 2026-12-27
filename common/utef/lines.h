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

// What a stream is about, for its first line
JsonObject utefFile(const UByteArray & bytes);
JsonObject utefStart(const std::string & content, const std::string & program, const std::string & version);

// What kept a program from its work
JsonObject utefProblem(const std::string & text);

// The last line. The result in a word is one of the schema
JsonObject utefEnd(const std::string & exit, const UINT64 exitCode);

#endif // LINES_H
