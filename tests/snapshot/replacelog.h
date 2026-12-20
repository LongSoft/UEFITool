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

#include "../../common/buildeffects.h"
#include "snapshottext.h"

// Changes the last byte in the body of one item of each kind in one build, parses the result, and puts the bytes
// back. Writes the items, the log of the build, all bytes that changed, the effects the builder tells, the hashes
// that aren't valid any more, and what is left after the bytes are back. Then replaces one file, section and
// volume of each kind by its own bytes, where only wrong fields may change
void dumpReplacements(std::ostream & out, const ParsedImage & image, const ParseOptions & options);

// Replaces the item with the given rows from the top, such as 0.3.1, or only its body. Writes the log of the build
// and the effects of the change. Returns false when that can't be done, and says why
bool replaceItem(std::ostream & out, const ParsedImage & image, const ParseOptions & options,
                 const std::string & itemPath, const UByteArray & bytes, const bool isBody, UByteArray & result);

#endif // REPLACELOG_H
