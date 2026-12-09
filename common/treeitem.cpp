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

TreeItem::TreeItem(const UINT32 offset, const UINT8 type, const UINT8 subtype, const UString & name,
                   const UString & text, const UString & info, const UByteArray & header, const UByteArray & body,
                   const UByteArray & tail, const bool fixed, const bool compressed, TreeItem* parent)
    : itemOffset(offset),
      itemAction(Actions::NoAction),
      itemType(type),
      itemSubtype(subtype),
      itemMarking(0),
      itemName(name),
      itemText(text),
      itemInfo(info),
      itemHeader(header),
      itemBody(body),
      itemTail(tail),
      itemFixed(fixed),
      itemCompressed(compressed),
      parentItem(parent),
      rowHint(0)
{ }

TreeItem::~TreeItem()
{
    for (size_t i = 0; i < childItems.size(); i++)
        delete childItems[i];
}

UINT8 TreeItem::insertChildBefore(TreeItem* item, TreeItem* newItem)
{
    std::vector<TreeItem*>::iterator found = std::find(childItems.begin(), childItems.end(), item);
    if (found == childItems.end())
        return U_ITEM_NOT_FOUND;
    childItems.insert(found, newItem);
    return U_SUCCESS;
}

UINT8 TreeItem::insertChildAfter(TreeItem* item, TreeItem* newItem)
{
    std::vector<TreeItem*>::iterator found = std::find(childItems.begin(), childItems.end(), item);
    if (found == childItems.end())
        return U_ITEM_NOT_FOUND;
    childItems.insert(++found, newItem);
    return U_SUCCESS;
}

UString TreeItem::data(int column) const
{
    switch (column) {
        case 0: // Name
            return itemName;
        case 1: // Action
            return actionTypeToUString(itemAction);
        case 2: // Type
            return itemTypeToUString(itemType);
        case 3: // Subtype
            return itemSubtypeToUString(itemType, itemSubtype);
        case 4: // Text
            return itemText;
        default: return UString();
    }
}

int TreeItem::row() const
{
    if (!parentItem)
        return 0;
    // Items rarely move once added, so the hint is usually right and the search is only a fallback
    const std::vector<TreeItem*> & siblings = parentItem->childItems;
    if (rowHint >= 0 && rowHint < (int)siblings.size() && siblings[rowHint] == this)
        return rowHint;
    std::vector<TreeItem*>::const_iterator found = std::find(siblings.begin(), siblings.end(), this);
    if (found == siblings.end())
        return 0;
    rowHint = (int)(found - siblings.begin());
    return rowHint;
}

TreeItem* TreeItem::child(int row)
{
    if (row < 0 || row >= (int)childItems.size())
        return NULL;
    return childItems[row];
}
