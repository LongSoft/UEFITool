/* treewriter.h

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#ifndef TREEWRITER_H
#define TREEWRITER_H

#include <map>
#include <ostream>
#include <string>
#include <vector>

#include "../basetypes.h"
#include "../buildeffects.h"
#include "../messages.h"
#include "../treemodel.h"
#include "json.h"
#include "places.h"

// Writes the tree of an image as UTEF, whose format is in utef.md
class UtefTreeWriter {
public:
    UtefTreeWriter(const ParsedImage & image, const std::string & version);

    // The data file: the image, and behind it all unpacked and joined data. It is empty if that is too much for
    // one file
    UByteArray data() const;
    // The stream. It names the data file unless there is none
    void write(std::ostream & out, const UByteArray* data, const bool hasInfo) const;

private:
    const ParsedImage & image;
    std::string version;
    UINT64 dataSize;
    std::vector<UModelIndex> holders;                      // Items whose items lie in data of their own
    std::map<const void*, UINT64> starts;                  // Where these data begin in the data file
    std::map<const void*, std::vector<size_t>> messagesOf; // Of each item, in their order

    // The item, the place in the data file that its offset counts from, and whether the data there is of the image
    struct Item {
        UModelIndex index;
        std::string path;
        UINT64 start;
        bool isInImage;
    };

    void findHolders(const UModelIndex & parent);
    void writeItems(std::ostream & out, const Item & item, const bool hasInfo) const;
    void addData(JsonObject & line, const Item & item) const;
    void addCoverage(JsonObject & line, const UModelIndex & index) const;
    void writeMessage(std::ostream & out, const Message & message, const std::string & path) const;
};

// An address or a value of the processor
std::string utefHex(const UINT64 number);

// An item that a line points to, with its path as a hint
JsonObject utefPointer(const ItemPointer & pointer, const std::string & path);

// What a stream is about, for its first line
JsonObject utefFile(const UByteArray & bytes);
JsonObject utefStart(const std::string & content, const std::string & program, const std::string & version);

// The last line. The result in a word is one of the schema
JsonObject utefEnd(const std::string & exit, const UINT64 exitCode);

// A stream of a tree that couldn't be made, which says why. The image can be missing
void writeUtefProblem(std::ostream & out, const std::string & version, const UByteArray* image,
                      const std::string & problem, const std::string & exit, const UINT64 exitCode);

#endif // TREEWRITER_H
