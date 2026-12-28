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
#include <set>
#include <string>
#include <vector>

#include "../basetypes.h"
#include "../buildeffects.h"
#include "../messages.h"
#include "../treemodel.h"
#include "json.h"
#include "lines.h"
#include "places.h"

// Writes the tree of an image as UTEF, whose format is in utef.md. What goes beyond the limits of the format is
// left out, with a message about it
class UtefTreeWriter {
public:
    UtefTreeWriter(const ParsedImage & image, const std::string & program, const std::string & version,
                   const bool hasInfo = false);

    // The data file: the image, and behind it all unpacked and joined data. It is empty if that is too much for
    // one file
    UByteArray data() const;
    // The stream. It names the data file unless there is none
    void write(std::ostream & out, const UByteArray* data) const;

private:
    // What a walk through the tree gives, which ends in front of an item or when a limit is reached
    struct Walk {
        UModelIndex end;
        UtefLines lines;
        UINT64 dataSize;
        std::vector<UModelIndex> holders; // Items whose items lie in data of their own
        std::set<const void*> written;    // Of the items that go together with another one
        bool isCut;
        UModelIndex cutBelow; // The last item above what is left out
    };

    // The item, the place in the data file that its offset counts from, and whether it lies in joined data
    struct Item {
        UModelIndex index;
        std::string path;
        UINT64 start;
        bool isInJoinedData;
    };

    // An item whose data goes on at another place of the image, and the item that is there
    struct SplitItem {
        UModelIndex start;
        UModelIndex rest;
    };

    const ParsedImage & image;
    std::string program;
    std::string version;
    bool hasInfo;
    std::map<const void*, std::vector<size_t>> messagesOf; // Of each item, in their order
    std::map<const void*, SplitItem> splitItems;           // By the item with the rest
    Walk walk;

    void findSplitItems();
    Walk walkTo(const UModelIndex & end) const;
    UModelIndex itemWithoutOther(const Walk & walked) const;
    bool writeItem(Walk & walked, const Item & item) const;
    bool writeItemsBelow(Walk & walked, const Item & item, const UINT64 start) const;
    bool writeMessages(Walk & walked, const UModelIndex & index, const std::string & path) const;
    JsonObject lineOf(const Walk & walked, const Item & item, const ItemPlace & place) const;
    void addImageRanges(JsonObject & line, const UModelIndex & index) const;
    void addCoverage(JsonObject & line, const UModelIndex & index) const;
    JsonObject lineOf(const Message & message, const std::string & path) const;
};

#endif // TREEWRITER_H
