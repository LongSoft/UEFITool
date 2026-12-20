/* snapshottext.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 How the snapshot tool writes values as text, and parses images, in all of its outputs.
 */

#ifndef SNAPSHOTTEXT_H
#define SNAPSHOTTEXT_H

#include <ostream>
#include <string>

#include "../../common/basetypes.h"
#include "../../common/ffsbuilder.h"
#include "../../common/ffsparser.h"
#include "../../common/messages.h"
#include "../../common/treemodel.h"
#include "../../common/ubytearray.h"
#include "../../common/ustring.h"

// Same conversion on both backends
std::string str(const UString & s);
// Escapes control characters so every record stays on one line
std::string esc(const std::string & s);
std::string hex(UINT64 v);
// Rows from the top, e.g. 0.3.1; "-" for an invalid index
std::string path(const UModelIndex & index);

// All lines a snapshot has about an item, without the items in it, and the one about a message
void dumpItem(std::ostream & out, const TreeModel & model, const UModelIndex & index);
std::string messageLine(const Message & message);

// A line of a build log, with the items it names as its reason
std::string buildLogLine(const BuildLogEntry & entry);

// The options of a parse, for the image and for those built from its tree
struct ParseOptions {
    bool bruteForce;
    bool findMode;
};
USTATUS parseImage(FfsParser & parser, const ParseOptions & options, const UByteArray & image);

#endif // SNAPSHOTTEXT_H
