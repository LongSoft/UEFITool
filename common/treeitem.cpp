/* treeitem.cpp

 Copyright (c) 2015, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution. The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 */

#include <algorithm>

#include "treeitem.h"
#include "types.h"
#include "bytereader.h"

// Each record in an item's store is this header followed by the record's data
#pragma pack(push, 1)
typedef struct ITEM_RECORD_HEADER_ {
    UINT16 kind;
    UINT16 size;
} ITEM_RECORD_HEADER;
#pragma pack(pop)

TreeItem::TreeItem(const UINT32 offset, const UINT8 type, const UINT8 subtype, const UString & name,
                   const UString & text, const UString & info, const UByteArray & header, const UByteArray & body,
                   const UByteArray & tail, const bool compressed, TreeItem* parent)
    : childrenInOrder(true),
      itemOffset(offset),
      itemAction(Actions::NoAction),
      itemType(type),
      itemSubtype(subtype),
      itemCoverage(ItemCoverage::None),
      itemCoverageResult(0),
      itemCoverageKind(0),
      itemName(name),
      itemText(text),
      itemInfo(info),
      itemHeader(header),
      itemBody(body),
      itemTail(tail),
      itemCompressed(compressed),
      itemPacking(COMPRESSION_ALGORITHM_NONE),
      itemAddress(NO_ITEM_ADDRESS),
      itemRecordCount(0),
      parentItem(parent),
      rowHint(0)
{ }

TreeItem::~TreeItem()
{
    for (size_t i = 0; i < childItems.size(); i++)
        delete childItems[i];
}

bool TreeItem::addRecord(const UINT16 kind, const UByteArray & data)
{
    if (itemRecordCount >= MAX_ITEM_RECORDS || (UINT64)data.size() > UINT16_MAX)
        return false;
    ITEM_RECORD_HEADER header;
    header.kind = kind;
    header.size = (UINT16)data.size();
    itemRecords += UByteArray(reinterpret_cast<const char*>(&header), (int)sizeof(header));
    itemRecords += data;
    itemRecordCount++;
    return true;
}

// Copies the records of a store, of every kind or of one, stopping after the first copy when asked to
static std::vector<ItemRecord> readRecords(const UByteArray & store, const bool anyKind, const UINT16 kind,
                                           const bool firstOnly)
{
    std::vector<ItemRecord> out;
    const ByteReader reader(store);
    UINT64 offset = 0;
    ITEM_RECORD_HEADER header;
    while (reader.read(offset, header)) {
        if (anyKind || header.kind == kind) {
            ItemRecord record;
            record.kind = header.kind;
            record.data = store.mid((int)(offset + sizeof(header)), header.size);
            out.push_back(record);
            if (firstOnly)
                break;
        }
        offset += sizeof(header) + header.size;
    }
    return out;
}

std::vector<ItemRecord> TreeItem::records() const
{
    return readRecords(itemRecords, true, 0, false);
}

std::vector<ItemRecord> TreeItem::records(const UINT16 kind, const bool firstOnly) const
{
    return readRecords(itemRecords, false, kind, firstOnly);
}

// Whether an item starts behind the end of another one
static bool isBehind(const TreeItem* item, const TreeItem* other)
{
    return item->offset() >= (UINT64)other->offset() + other->fullSize();
}

void TreeItem::insertChild(const size_t row, TreeItem* item)
{
    const bool fitsBehind = row == 0 || isBehind(item, childItems[row - 1]);
    const bool fitsInFront = row == childItems.size() || isBehind(childItems[row], item);
    childrenInOrder = childrenInOrder && fitsBehind && fitsInFront;
    childItems.insert(childItems.begin() + (std::ptrdiff_t)row, item);
}

static bool startsBehind(const UINT32 offset, const TreeItem* item)
{
    return offset < item->offset();
}

static bool holdsOffset(const TreeItem* item, const UINT32 offset)
{
    return offset >= item->offset() && offset - item->offset() < item->fullSize();
}

int TreeItem::childRowAt(const UINT32 offset) const
{
    if (childrenInOrder) {
        const std::vector<TreeItem*>::const_iterator next =
            std::upper_bound(childItems.begin(), childItems.end(), offset, startsBehind);
        const int row = (int)(next - childItems.begin()) - 1;
        return row >= 0 && holdsOffset(childItems[(size_t)row], offset) ? row : -1;
    }
    for (size_t i = 0; i < childItems.size(); i++) {
        if (holdsOffset(childItems[i], offset))
            return (int)i;
    }
    return -1;
}

UINT8 TreeItem::insertChildBefore(TreeItem* item, TreeItem* newItem)
{
    std::vector<TreeItem*>::iterator found = std::find(childItems.begin(), childItems.end(), item);
    if (found == childItems.end())
        return U_ITEM_NOT_FOUND;
    insertChild((size_t)(found - childItems.begin()), newItem);
    return U_SUCCESS;
}

UINT8 TreeItem::insertChildAfter(TreeItem* item, TreeItem* newItem)
{
    std::vector<TreeItem*>::iterator found = std::find(childItems.begin(), childItems.end(), item);
    if (found == childItems.end())
        return U_ITEM_NOT_FOUND;
    insertChild((size_t)(found - childItems.begin()) + 1, newItem);
    return U_SUCCESS;
}

UString TreeItem::data(int column) const
{
    switch (column) {
        case TreeColumns::Name:    return itemName;
        case TreeColumns::Action:  return actionTypeToUString(itemAction);
        case TreeColumns::Type:    return itemTypeToUString(itemType);
        case TreeColumns::Subtype: return itemSubtypeToUString(itemType, itemSubtype);
        case TreeColumns::Text:    return itemText;
        default:                   return UString(); // The coverage shows as an icon, and in words as its tooltip
    }
}

int TreeItem::row() const
{
    if (!parentItem)
        return 0;
    // Items rarely move once added, so the hint is usually right and the search is only a fallback
    const std::vector<TreeItem*> & siblings = parentItem->childItems;
    const int hint = rowHint.load(std::memory_order_relaxed);
    if (hint >= 0 && hint < (int)siblings.size() && siblings[hint] == this)
        return hint;
    std::vector<TreeItem*>::const_iterator found = std::find(siblings.begin(), siblings.end(), this);
    if (found == siblings.end())
        return 0;
    const int foundRow = (int)(found - siblings.begin());
    rowHint.store(foundRow, std::memory_order_relaxed);
    return foundRow;
}

TreeItem* TreeItem::child(int row)
{
    if (row < 0 || row >= (int)childItems.size())
        return NULL;
    return childItems[row];
}
