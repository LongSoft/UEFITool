/* treeitem.h

Copyright (c) 2015, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#ifndef TREEITEM_H
#define TREEITEM_H

#include <atomic>
#include <vector>

#include "basetypes.h"
#include "ubytearray.h"
#include "ustring.h"

// Records are the facts the parser found about an item for the builder, kept in the order they were added.
// The size of a record's data is stored in 16 bits, and the count is bounded, as input decides both
#define MAX_ITEM_RECORDS 4096

// Addresses have 32 bits
#define NO_ITEM_ADDRESS UINT64_MAX

// The columns of the tree. A new one goes last, as other programs and the saved settings of the window know the
// others by their numbers; the window can show it anywhere
namespace TreeColumns {
enum : int { Name, Action, Type, Subtype, Text, Coverage, Count };
}

struct ItemRecord {
    UINT16 kind;
    UByteArray data;
};

class TreeItem {
public:
    TreeItem(const UINT32 offset, const UINT8 type, const UINT8 subtype, const UString & name,
             const UString & text, const UString & info, const UByteArray & header, const UByteArray & body,
             const UByteArray & tail, const bool compressed, TreeItem* parent = 0);
    ~TreeItem(); // Non-trivial implementation in CPP file

    // Operations with items
    void appendChild(TreeItem* item)
    {
        item->rowHint.store((int)childItems.size(), std::memory_order_relaxed);
        insertChild(childItems.size(), item);
    }
    void prependChild(TreeItem* item) { insertChild(0, item); }
    UINT8 insertChildBefore(TreeItem* item, TreeItem* newItem); // Non-trivial implementation in CPP file
    UINT8 insertChildAfter(TreeItem* item, TreeItem* newItem);  // Non-trivial implementation in CPP file

    // Model support operations
    TreeItem* child(int row); // Non-trivial implementation in CPP file
    int childCount() const { return (int)childItems.size(); }
    // The row of the first child that holds the byte at the offset, or -1
    int childRowAt(const UINT32 offset) const;
    int columnCount() const { return TreeColumns::Count; }
    UString data(int column) const; // Non-trivial implementation in CPP file
    int row() const;                // Non-trivial implementation in CPP file
    TreeItem* parent() { return parentItem; }

    // Getters and setters for item parameters
    UINT32 offset() const { return itemOffset; }
    void setOffset(const UINT32 offset)
    {
        itemOffset = offset;
        if (parentItem)
            parentItem->childrenInOrder = false;
    }

    UINT8 type() const { return itemType; }
    void setType(const UINT8 type) { itemType = type; }

    UINT8 subtype() const { return itemSubtype; }
    void setSubtype(const UINT8 subtype) { itemSubtype = subtype; }

    UString name() const { return itemName; }
    void setName(const UString & text) { itemName = text; }

    UString text() const { return itemText; }
    void setText(const UString & text) { itemText = text; }

    const UByteArray & header() const { return itemHeader; }
    bool hasEmptyHeader() const { return itemHeader.isEmpty(); }
    UINT32 headerSize() const { return (UINT32)itemHeader.size(); }

    const UByteArray & body() const { return itemBody; };
    bool hasEmptyBody() const { return itemBody.isEmpty(); }
    UINT32 bodySize() const { return (UINT32)itemBody.size(); }

    const UByteArray & tail() const { return itemTail; };
    bool hasEmptyTail() const { return itemTail.isEmpty(); }
    UINT32 tailSize() const { return (UINT32)itemTail.size(); }

    UByteArray full() const { return itemHeader + itemBody + itemTail; }
    UINT32 fullSize() const { return (UINT32)(itemHeader.size() + itemBody.size() + itemTail.size()); }

    UString info() const { return itemInfo; }
    void addInfo(const UString & info, const bool append)
    {
        if (append)
            itemInfo += info;
        else
            itemInfo = info + itemInfo;
    }
    void setInfo(const UString & info) { itemInfo = info; }

    UINT8 action() const { return itemAction; }
    void setAction(const UINT8 action) { itemAction = action; }

    bool compressed() const { return itemCompressed; }
    void setCompressed(const bool compressed) { itemCompressed = compressed; }

    UByteArray uncompressedData() const { return itemUncompressedData; };
    bool hasEmptyUncompressedData() const { return itemUncompressedData.isEmpty(); }
    void setUncompressedData(const UByteArray & ucdata) { itemUncompressedData = ucdata; }

    // One of COMPRESSION_ALGORITHM_*
    UINT8 packing() const { return itemPacking; }
    void setPacking(const UINT8 algorithm) { itemPacking = algorithm; }

    // Where the processor sees the first byte, or NO_ITEM_ADDRESS
    UINT64 address() const { return itemAddress; }
    void setAddress(const UINT64 address) { itemAddress = address; }

    UByteArray alignmentBytes() const { return itemAlignmentBytes; };
    bool hasEmptyAlignmentBytes() const { return itemAlignmentBytes.isEmpty(); }
    void setAlignmentBytes(const UByteArray & abytes) { itemAlignmentBytes = abytes; }

    // False when the item holds MAX_ITEM_RECORDS records already or the data is too large for a record
    bool addRecord(const UINT16 kind, const UByteArray & data);
    std::vector<ItemRecord> records() const;
    // The records of one kind, reading only the headers of the others; with firstOnly, the first one. A volume
    // can hold thousands of records, and every item in it reads the volume's facts
    std::vector<ItemRecord> records(const UINT16 kind, const bool firstOnly = false) const;
    UINT32 recordCount() const { return itemRecordCount; }

    UINT8 coverage() const { return itemCoverage; }
    UINT8 coverageResult() const { return itemCoverageResult; }
    UINT8 coverageKind() const { return itemCoverageKind; }
    void setCoverage(const UINT8 coverage, const UINT8 result, const UINT8 kind)
    {
        itemCoverage = coverage;
        itemCoverageResult = result;
        itemCoverageKind = kind;
    }

private:
    void insertChild(const size_t row, TreeItem* item);

    std::vector<TreeItem*> childItems;
    bool childrenInOrder; // Each child starts behind the end of the one before it, so one can be searched for
    UINT32 itemOffset;
    UINT8 itemAction;
    UINT8 itemType;
    UINT8 itemSubtype;
    UINT8 itemCoverage;
    UINT8 itemCoverageResult;
    UINT8 itemCoverageKind;
    UString itemName;
    UString itemText;
    UString itemInfo;
    UByteArray itemHeader;
    UByteArray itemBody;
    UByteArray itemTail;
    bool itemCompressed;
    UINT8 itemPacking;
    UINT64 itemAddress;
    UByteArray itemUncompressedData;
    UByteArray itemAlignmentBytes;
    UByteArray itemRecords;
    UINT32 itemRecordCount;
    TreeItem* parentItem;
    // Last known position in the parent's children, checked before searching for it. Atomic, as asking for a row
    // sets it, and several threads can read a tree
    mutable std::atomic<int> rowHint;
};

#endif // TREEITEM_H
