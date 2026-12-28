/* listfiles.h

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#ifndef LISTFILES_H
#define LISTFILES_H

#include <string>
#include <vector>

#include "buildeffects.h"
#include "buildsession.h"
#include "changelist.h"
#include "files.h"
#include "ubytearray.h"

// The files that the lines of a list name, one entry for each line. A line without a file has an empty name
struct ListFiles {
    std::vector<std::string> names; // For the working directory, as those in a list are relative to its folder
    std::vector<UByteArray> bytes;
    std::vector<ListRemark> unreadable;
};

// Reads each file once. A list without a name has its files relative to the working directory. One in the exchange
// format can come from anywhere, so its files have to be below its folder, and to hold what it says they do
ListFiles readListFiles(const std::string & listName, const ChangeList & list);

// A list of changes as a file, behind those it needs that aren't there yet: data that has no file, or whose file
// holds something else by now, gets one beside the list. A name that ends with .utef makes it one in the exchange
// format, which also says which version of UEFITool wrote it
std::vector<NewFile> listToFiles(const ParsedImage & image, const std::vector<ImageChange> & changes,
                                 const std::string & listName, const std::string & version = std::string());

// Why a new file can't have a name, or nothing. Neither the image nor a file the changes come from is written over
std::string outputProblem(const std::string & name, const std::string & image,
                          const std::vector<std::string> & used);

#endif // LISTFILES_H
