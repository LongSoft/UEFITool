/* iteminfo.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

  The info of a tree item, built line by line.
 */

#ifndef ITEMINFO_H
#define ITEMINFO_H

#include <string>
#include <vector>

#include "basetypes.h"
#include "ustring.h"

// Every line has a label, and a label that starts with two spaces belongs to the line above it. The words for
// results and the length of lines are looked after here, so parsers only name what they show
class ItemInfo {
public:
    void text(const char* label, const UString & value); // Vendor: Acme
    void number(const char* label, const UINT64 value);  // Entries: 12
    void size(const char* label, const UINT32 value);    // Data size: 20h (32)
    void yesNo(const char* label, const bool value);     // Compressed: Yes
    // Flags: 1Ah, with zeros in front for a value of more digits
    void hex(const char* label, const UINT64 value, const UINT32 digits = 0);
    // Header checksum: 12h, valid
    void checksum(const char* label, const UINT64 stored, const UINT64 computed, const UINT32 digits);
    // Image hash: valid, or invalid with both values below
    void hash(const char* label, const std::string & stored, const std::string & computed);
    // Flags: read, write. A list that is too long for one line has a line per name below the label
    void names(const char* label, const std::vector<UString> & values);

    const UString & toString() const { return info; }

private:
    UString info;
};

#endif // ITEMINFO_H
