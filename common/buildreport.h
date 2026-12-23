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

#include <vector>

#include "basetypes.h"
#include "buildoutcome.h"
#include "buildsession.h"
#include "ffsbuilder.h"
#include "treemodel.h"
#include "ustring.h"

// Changes and what they lead to, in lines of text for users

// A text that names something from an image, for a line of its own. Names there can hold line ends, and characters
// that a terminal obeys, which become question marks
UString inOneLine(const UString & text);

// Where an item is: its rows in the tree, and its offset if it isn't in packed data
UString positionOf(const TreeModel & model, const UModelIndex & index);

// What a change does, such as "Replace CpuDxe with cpu.ffs", and where
UString changeToText(const TreeModel & model, const ImageChange & change);

// All that is said about an outcome. What belongs to a line follows it, indented. Of the questions, those about
// the allowed risks are answered, and the others are open
std::vector<UString> outcomeToText(const BuildOutcome & outcome, const std::vector<UINT8> & allowed);

// What the build did and decided, a line for each entry of its log
std::vector<UString> buildLogToText(const TreeModel & model, const std::vector<BuildLogEntry> & log);

// The end of such a line: the items that are the reason for the entry, or nothing
UString causesToText(const BuildLogEntry & entry);

#endif // BUILDREPORT_H
