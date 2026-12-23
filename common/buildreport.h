/* buildreport.h

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#ifndef BUILDREPORT_H
#define BUILDREPORT_H

#include <string>
#include <vector>

#include "basetypes.h"
#include "buildeffects.h"
#include "buildoutcome.h"
#include "buildsession.h"
#include "changelist.h"
#include "ffsbuilder.h"
#include "itemcopies.h"
#include "treemodel.h"
#include "ubytearray.h"
#include "ustring.h"

// Changes and what they lead to, in lines of text for users

// A text that names something from an image, for a line of its own. Names there can hold line ends, and characters
// that a terminal obeys, which become question marks
UString inOneLine(const UString & text);

// Where an item is: its rows in the tree, and its offset if it isn't in packed data
UString positionOf(const TreeModel & model, const UModelIndex & index);

// The first word of what a change does, such as "Replace"
UString actionWord(const ImageChange & change);

// What a change does, such as "Replace CpuDxe with cpu.ffs", and where
UString changeToText(const TreeModel & model, const ImageChange & change);

// A remark on a line of a list, and below it the items that the line can mean. The number of the line is left out
// if there is only one
std::vector<UString> remarkToText(const TreeModel & model, const ListRemark & remark, const bool hasNumber);

// Where an item is found in the image, itself first, and the files that have only its GUID
std::vector<UString> copiesToText(const TreeModel & model, const UModelIndex & index, const ItemCopies & copies);

// As many lines as a message has room for. The last one says how many are left out, if there are more
std::vector<UString> firstLines(const std::vector<UString> & lines, const size_t limit);

// All that is said about an outcome. What belongs to a line follows it, indented. Of the questions, those about
// the allowed risks are answered, and the others are open
std::vector<UString> outcomeToText(const BuildOutcome & outcome, const std::vector<UINT8> & allowed);

// What the build did and decided, a line for each entry of its log
std::vector<UString> buildLogToText(const TreeModel & model, const std::vector<BuildLogEntry> & log);

// The end of such a line: the items that are the reason for the entry, or nothing
UString causesToText(const BuildLogEntry & entry);

// The parts of what a program says about changes, in UTF-8: lines below a heading, or nothing without lines
std::string partText(const std::string & heading, const std::vector<UString> & lines);
// A log can be passed on, so it has the files without their folders
std::string changesPart(const TreeModel & model, const std::vector<ImageChange> & changes, const bool hasFolders);
std::string effectsPart(const BuildOutcome & outcome, const std::vector<UINT8> & allowed);
std::string donePart(const TreeModel & model, const std::vector<BuildLogEntry> & log);

std::string sha256Text(const UByteArray & bytes);

// All of a log file. The program has its version behind its name, and what wasn't applied are the remarks on lines
// of a list that did nothing
std::string logFileText(const std::string & program, const ParsedImage & image,
                        const std::vector<ImageChange> & changes, const BuildOutcome & outcome,
                        const std::vector<UINT8> & allowed, const std::vector<UString> & notApplied);

// Whether the new image can be saved, and if not, why
UString verdictOf(const BuildOutcome & outcome);

// A line of the report a window shows
struct ReportLine {
    UINT8 level; // 0 for a heading, which has only a word
    UString word;
    UString text;
    UModelIndex index; // The item it is about, if there is one
    UINT32 change;     // The number of the change it is about, or 0
};

// What is in the way of changes, the changes, and what they lead to. Without an outcome there are only the changes
std::vector<ReportLine> reportOf(const TreeModel & model, const std::vector<NumberedChange> & changes,
                                 const BuildOutcome & outcome);

#endif // BUILDREPORT_H
