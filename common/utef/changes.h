/* changes.h

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#ifndef CHANGES_H
#define CHANGES_H

#include <string>
#include <vector>

#include "../buildeffects.h"
#include "../changelist.h"
#include "../ubytearray.h"

// Lists of changes as UTEF, whose format is in utef.md. They mean the same as those of changelist.md

// Whether a list is one of UTEF
bool isUtefStream(const UByteArray & text);

// Reads a list to its end, whatever is wrong in it. Returns false if something is. Nothing in it is skipped, as
// anything unknown could be a condition. The lines count from 1, and the line start is one. What stands behind the
// end of the list is no part of it, which is a note
bool readUtefChanges(const UByteArray & text, ChangeList & list, std::vector<ListRemark> & problems,
                     std::vector<ListRemark> & notes);

// Writes a list for this image that reads back as the same. An item that a line names by its address or path is
// written as the place it has here. A line whose item isn't there becomes one that no reader takes
UByteArray writeUtefChanges(const ParsedImage & image, const ChangeList & list, const std::string & program,
                            const std::string & version);

#endif // CHANGES_H
