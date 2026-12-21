/* replacelog.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Items of an image replaced, and what that changes.
 */

#ifndef REPLACELOG_H
#define REPLACELOG_H

#include <ostream>
#include <string>
#include <vector>

#include "../../common/buildeffects.h"
#include "snapshottext.h"

// Changes the last byte in the body of one item of each kind in one build, parses the result, and puts the bytes
// back. Writes the items, the log of the build, all bytes that changed, the effects the builder tells, the hashes
// that aren't valid any more, and what is left after the bytes are back. Then replaces one file, section and
// volume of each kind by its own bytes, where only wrong fields may change
void dumpReplacements(std::ostream & out, const ParsedImage & image, const ParseOptions & options);

// One change of an image: what to do, to the item with the given rows from the top, such as 0.3.1, and the new
// bytes
struct ItemCommand {
    std::string option; // As on the command line, such as --replace-body
    std::string itemPath;
    UByteArray bytes;
};

// How many arguments an option of the command line for such a change takes: the path of the item, and the file
// with the new bytes unless it removes the item. 0 for any other option
int itemCommandArguments(const std::string & option);

// Builds the image with all changes at once. Writes the log of the build and the effects of the changes. Returns
// false when that can't be done, and says why
bool changeItems(std::ostream & out, const ParsedImage & image, const ParseOptions & options,
                 const std::vector<ItemCommand> & commands, UByteArray & result);

#endif // REPLACELOG_H
