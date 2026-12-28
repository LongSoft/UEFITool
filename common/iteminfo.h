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
    // Vendor: Acme
    void text(const char* label, const UString & value);
    // Entries: 12
    void number(const char* label, const UINT64 value);
    // Flags: 1Ah, with zeros in front for a value of more digits
    void hex(const char* label, const UINT64 value, const UINT32 digits = 0);
    // Data size: 20h (32)
    void size(const char* label, const UINT32 value);
    // Flash range: 00001000h-0001FFFFh
    void range(const char* label, const UINT32 first, const UINT32 last);
    // Compressed: Yes
    void yesNo(const char* label, const bool value);
    // Kind: 1h (hash)
    void named(const char* label, const UINT64 value, const UString & name, const UINT32 digits = 0);
    // Flags: read, write
    void names(const char* label, const std::vector<UString> & values);
    // Flags: 03h (read, locked), for values whose names don't follow from single bits
    void names(const char* label, const UINT64 value, const std::vector<UString> & values, const UINT32 digits);
    // Differences: 10h, 20h, for rows of numbers too long for a line each
    void numbers(const char* label, const std::vector<UString> & values);
    // Size: 80h (10000h bytes), cut short, where the commas stand between the phrases
    void phrases(const char* label, const UString & value);
    // Protection: 03h (read, write), with the names of the bits from the lowest one on, NULL for an unknown one
    void bits(const char* label, const UINT64 value, const std::vector<const char*> & bitNames,
              const UINT32 digits = 0);
    // The same with the bits given by their masks. A name of its own, because a list of two names converts to a
    // vector of either kind (as a range of two pointers) in some standard libraries, which makes a call ambiguous
    struct BitName {
        UINT64 mask;
        const char* name;
    };
    void bitsByMask(const char* label, const UINT64 value, const std::vector<BitName> & bitNames,
                    const UINT32 digits);

    // Signature: valid
    void result(const char* label, const bool valid);
    // Signature: not verified, the key can't be read. A reason too long for the line goes below it
    void notVerified(const char* label, const char* reason);
    // Header checksum: 12h, valid
    // Returns whether it is valid, for the message that a wrong one needs
    bool checksum(const char* label, const UINT64 stored, const UINT64 computed, const UINT32 digits);
    // Image hash: valid, or invalid with both values below
    void hash(const char* label, const std::string & stored, const std::string & computed);
    // BIOS access table:
    //       Read  Write
    // Desc  Yes   No
    // with the rows of a table whose columns line up, or of a list, as they are below the heading
    void rows(const char* heading, const std::vector<UString> & rows);

    void add(const ItemInfo & lines) { info += lines.info; }
    const UString & toString() const { return info; }
    // The same without the last line break, and with one in front, to add it to an info whose last line has none
    UString lines() const;
    UString below() const;

private:
    void list(const char* label, const UString & value, const std::vector<UString> & values);

    UString info;
};

// The rows of a list whose length comes from the image. A few packed bytes can hold millions of them, so a list
// shows its first ones and how many more there are, and all lists of an image share a budget
class RowLimit {
public:
    explicit RowLimit(UINT32 & rowBudget) : budget(rowBudget), shown(0), leftOut(0) { }

    // Whether the list has room for one more row, which is counted otherwise
    bool take();
    // "and 12 more", or an empty text when all rows are shown
    UString rest() const;

private:
    UINT32 & budget;
    UINT32 shown;
    UINT32 leftOut;
};

// The rows that all lists of an image can have together, far more than real images need
static const UINT32 MAX_LISTED_ROWS = 1000000;

// A label of an info with what it says, on one line
struct InfoLine {
    UString label;
    UString value;
};

// The checksums that an info calls invalid. A format without a message for them says so nowhere else
std::vector<InfoLine> wrongChecksums(const UString & info);

// An info whose checksums, hashes and signatures that are wrong are said to be not verified instead, for an item
// with bytes that aren't known
UString withoutWrongResults(const UString & info);

#endif // ITEMINFO_H
