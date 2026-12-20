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

#include <string>

#include "../../common/basetypes.h"
#include "../../common/ffsbuilder.h"
#include "../../common/ffsparser.h"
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

// A mechanism or result the printer doesn't know prints as its number, so a new one shows in the snapshots
std::string integrityMechanismName(const UINT8 mechanism);
std::string integrityResultName(const UINT8 result);

// A line of a build log, with the items it names as its reason
std::string buildLogLine(const BuildLogEntry & entry);

// The options of a parse, for the image and for those built from its tree
struct ParseOptions {
    bool bruteForce;
    bool findMode;
};
USTATUS parseImage(FfsParser & parser, const ParseOptions & options, const UByteArray & image);

#endif // SNAPSHOTTEXT_H
