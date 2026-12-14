/* treemodel.cpp

 Copyright (c) 2015, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 */

#include "treemodel.h"
#include "records.h"

#include "stack"

#if defined(QT_CORE_LIB)
QVariant TreeModel::data(const UModelIndex & index, int role) const
{
    if (!index.isValid())
        return QVariant();

    TreeItem* item = static_cast<TreeItem*>(index.internalPointer());

    if (role == Qt::DisplayRole) {
        return item->data(index.column()).toLocal8Bit();
    }
#if defined(QT_GUI_LIB)
    else if (role == Qt::BackgroundRole) {
        if (markingEnabledFlag && marking(index) != BootGuardMarking::None) {
            switch (marking(index)) {
                case BootGuardMarking::BootGuardFullyInRange:
                    return QBrush((Qt::GlobalColor)(markingDarkModeFlag ? Qt::darkRed : Qt::red));
                    break;
                case BootGuardMarking::VendorFullyInRange:
                    return QBrush((Qt::GlobalColor)(markingDarkModeFlag ? Qt::darkCyan : Qt::cyan));
                    break;
                case BootGuardMarking::PartiallyInRange:
                    return QBrush((Qt::GlobalColor)(markingDarkModeFlag ? Qt::darkYellow : Qt::yellow));
                    break;
            }
        }
    }
#endif
    else if (role == Qt::UserRole) {
        return item->info().toLocal8Bit();
    }

    return QVariant();
}

Qt::ItemFlags TreeModel::flags(const UModelIndex & index) const
{
    if (!index.isValid())
        return Qt::NoItemFlags;

    return Qt::ItemIsEnabled | Qt::ItemIsSelectable;
}

QVariant TreeModel::headerData(int section, Qt::Orientation orientation, int role) const
{
    if (orientation == Qt::Horizontal && role == Qt::DisplayRole) {
        switch (section) {
            case 0: return tr("Name");
            case 1: return tr("Action");
            case 2: return tr("Type");
            case 3: return tr("Subtype");
            case 4: return tr("Text");
        }
    }

    return QVariant();
}
#else
UString TreeModel::data(const UModelIndex & index, int role) const
{
    if (!index.isValid())
        return UString();

    if (role != 0 && role != 0x0100)
        return UString();

    TreeItem* item = static_cast<TreeItem*>(index.internalPointer());

    if (role == 0)
        return item->data(index.column());
    else
        return item->info();
}

UString TreeModel::headerData(int section, int orientation, int role) const
{
    if (orientation == 1 && role == 0) {
        switch (section) {
            case 0: return UString("Name");
            case 1: return UString("Action");
            case 2: return UString("Type");
            case 3: return UString("Subtype");
            case 4: return UString("Text");
        }
    }

    return UString();
}
#endif

int TreeModel::columnCount(const UModelIndex & parent) const
{
    if (parent.isValid())
        return static_cast<TreeItem*>(parent.internalPointer())->columnCount();
    else
        return rootItem->columnCount();
}

UModelIndex TreeModel::index(int row, int column, const UModelIndex & parent) const
{
    if (!hasIndex(row, column, parent))
        return UModelIndex();

    TreeItem* parentItem;

    if (!parent.isValid())
        parentItem = rootItem;
    else
        parentItem = static_cast<TreeItem*>(parent.internalPointer());

    TreeItem* childItem = parentItem->child(row);
    if (childItem)
        return createIndex(row, column, childItem);
    else
        return UModelIndex();
}

UModelIndex TreeModel::parent(const UModelIndex & index) const
{
    if (!index.isValid())
        return UModelIndex();

    TreeItem* childItem = static_cast<TreeItem*>(index.internalPointer());
    if (childItem == rootItem)
        return UModelIndex();

    TreeItem* parentItem = childItem->parent();

    if (parentItem == rootItem)
        return UModelIndex();

    return createIndex(parentItem->row(), 0, parentItem);
}

int TreeModel::rowCount(const UModelIndex & parent) const
{
    TreeItem* parentItem;
    if (parent.column() > 0)
        return 0;

    if (!parent.isValid())
        parentItem = rootItem;
    else
        parentItem = static_cast<TreeItem*>(parent.internalPointer());

    return parentItem->childCount();
}

// The item above whose split data the given one lies in, if there is one. The offset is counted from there, or
// from the start of the image
static UModelIndex splitItemAbove(const TreeModel* model, const UModelIndex & index,
                                  SPLIT_ITEM_RECORD & splitRecord, UINT32 & offset)
{
    offset = 0;
    for (UModelIndex current = index; current.isValid(); current = current.parent()) {
        offset += model->offset(current);
        const UModelIndex parent = current.parent();
        if (model->type(parent) == Types::CpdPartition && model->record(parent, splitRecord))
            return parent;
    }
    return UModelIndex();
}

UINT32 TreeModel::base(const UModelIndex & current) const
{
    SPLIT_ITEM_RECORD splitRecord = { };
    UINT32 offset = 0;
    const UModelIndex splitItem = splitItemAbove(this, current, splitRecord, offset);
    if (!splitItem.isValid())
        return offset;
    return offset < splitRecord.firstSize ? base(splitItem) + offset
                                          : splitRecord.restBase + (offset - splitRecord.firstSize);
}

UByteArray TreeModel::wholeBody(const UModelIndex & index) const
{
    SPLIT_ITEM_RECORD splitRecord = { };
    return type(index) == Types::CpdPartition && record(index, splitRecord) ? uncompressedData(index)
                                                                            : body(index);
}

std::vector<std::pair<UINT32, UINT32>> TreeModel::imageRanges(const UModelIndex & index) const
{
    SPLIT_ITEM_RECORD splitRecord = { };
    UINT32 offset = 0;
    const UModelIndex splitItem = splitItemAbove(this, index, splitRecord, offset);
    const UINT32 size = fullSize(index);
    UINT32 firstSize = size;
    if (splitItem.isValid() && offset < splitRecord.firstSize && (UINT64)offset + size > splitRecord.firstSize)
        firstSize = splitRecord.firstSize - offset;

    std::vector<std::pair<UINT32, UINT32>> ranges(1, std::make_pair(base(index), firstSize));
    if (firstSize < size)
        ranges.push_back(std::make_pair(splitRecord.restBase, size - firstSize));
    return ranges;
}

UINT32 TreeModel::offset(const UModelIndex & index) const
{
    if (!index.isValid())
        return 0;
    TreeItem* item = static_cast<TreeItem*>(index.internalPointer());
    return item->offset();
}

UINT8 TreeModel::type(const UModelIndex & index) const
{
    if (!index.isValid())
        return 0;
    TreeItem* item = static_cast<TreeItem*>(index.internalPointer());
    return item->type();
}

UINT8 TreeModel::subtype(const UModelIndex & index) const
{
    if (!index.isValid())
        return 0;
    TreeItem* item = static_cast<TreeItem*>(index.internalPointer());
    return item->subtype();
}

UINT8 TreeModel::marking(const UModelIndex & index) const
{
    if (!index.isValid())
        return 0;
    TreeItem* item = static_cast<TreeItem*>(index.internalPointer());
    return item->marking();
}

UByteArray TreeModel::full(const UModelIndex & index) const
{
    if (!index.isValid())
        return UByteArray();
    TreeItem* item = static_cast<TreeItem*>(index.internalPointer());
    return item->full();
}

UINT32 TreeModel::fullSize(const UModelIndex & index) const
{
    if (!index.isValid())
        return 0;
    TreeItem* item = static_cast<TreeItem*>(index.internalPointer());
    return item->fullSize();
}

UByteArray TreeModel::header(const UModelIndex & index) const
{
    if (!index.isValid())
        return UByteArray();
    TreeItem* item = static_cast<TreeItem*>(index.internalPointer());
    return item->header();
}

bool TreeModel::hasEmptyHeader(const UModelIndex & index) const
{
    if (!index.isValid())
        return true;
    TreeItem* item = static_cast<TreeItem*>(index.internalPointer());
    return item->hasEmptyHeader();
}

UINT32 TreeModel::headerSize(const UModelIndex & index) const
{
    if (!index.isValid())
        return 0;
    TreeItem* item = static_cast<TreeItem*>(index.internalPointer());
    return item->headerSize();
}

UByteArray TreeModel::body(const UModelIndex & index) const
{
    if (!index.isValid())
        return UByteArray();
    TreeItem* item = static_cast<TreeItem*>(index.internalPointer());
    return item->body();
}

bool TreeModel::hasEmptyBody(const UModelIndex & index) const
{
    if (!index.isValid())
        return true;
    TreeItem* item = static_cast<TreeItem*>(index.internalPointer());
    return item->hasEmptyBody();
}

UINT32 TreeModel::bodySize(const UModelIndex & index) const
{
    if (!index.isValid())
        return 0;
    TreeItem* item = static_cast<TreeItem*>(index.internalPointer());
    return item->bodySize();
}

UByteArray TreeModel::tail(const UModelIndex & index) const
{
    if (!index.isValid())
        return UByteArray();
    TreeItem* item = static_cast<TreeItem*>(index.internalPointer());
    return item->tail();
}

bool TreeModel::hasEmptyTail(const UModelIndex & index) const
{
    if (!index.isValid())
        return true;
    TreeItem* item = static_cast<TreeItem*>(index.internalPointer());
    return item->hasEmptyTail();
}

UINT32 TreeModel::tailSize(const UModelIndex & index) const
{
    if (!index.isValid())
        return 0;
    TreeItem* item = static_cast<TreeItem*>(index.internalPointer());
    return item->tailSize();
}

UString TreeModel::name(const UModelIndex & index) const
{
    if (!index.isValid())
        return UString();
    TreeItem* item = static_cast<TreeItem*>(index.internalPointer());
    return item->name();
}

UString TreeModel::text(const UModelIndex & index) const
{
    if (!index.isValid())
        return UString();
    TreeItem* item = static_cast<TreeItem*>(index.internalPointer());
    return item->text();
}

UString TreeModel::info(const UModelIndex & index) const
{
    if (!index.isValid())
        return UString();
    TreeItem* item = static_cast<TreeItem*>(index.internalPointer());
    return item->info();
}

UINT8 TreeModel::action(const UModelIndex & index) const
{
    if (!index.isValid())
        return Actions::NoAction;
    TreeItem* item = static_cast<TreeItem*>(index.internalPointer());
    return item->action();
}

bool TreeModel::fixed(const UModelIndex & index) const
{
    if (!index.isValid())
        return false;
    TreeItem* item = static_cast<TreeItem*>(index.internalPointer());
    return item->fixed();
}

bool TreeModel::compressed(const UModelIndex & index) const
{
    if (!index.isValid())
        return false;
    TreeItem* item = static_cast<TreeItem*>(index.internalPointer());
    return item->compressed();
}

bool TreeModel::inImage(const UModelIndex & index) const
{
    if (!index.isValid())
        return false;
    const UModelIndex parent = index.parent();
    return !compressed(index) || !parent.isValid() || !compressed(parent);
}

bool TreeModel::hasFixedAddress(const UModelIndex & index) const
{
    if (inImage(index))
        return true;
    if (!index.isValid())
        return false;
    // The nearest item above that holds decompressed data is where the data the item is in begins
    for (UModelIndex parent = index.parent(); parent.isValid(); parent = parent.parent()) {
        if (!hasEmptyUncompressedData(parent))
            return inImage(parent) && !records(parent, RecordKinds::PspDecompression, true).empty();
    }
    return false;
}

void TreeModel::setFixed(const UModelIndex & index, const bool fixed)
{
    if (!index.isValid())
        return;

    TreeItem* item = static_cast<TreeItem*>(index.internalPointer());
    item->setFixed(fixed);

    if (!item->parent())
        return;

    if (fixed) {
        // Special handling for uncompressed to compressed boundary
        if (item->compressed() && item->parent()->compressed() == FALSE) {
            item->setFixed(item->parent()->fixed());
            return;
        }

        // Propagate fixed flag until root
        setFixed(index.parent(), true);
    }

    emit dataChanged(index, index);
}

void TreeModel::setCompressed(const UModelIndex & index, const bool compressed)
{
    if (!index.isValid())
        return;

    TreeItem* item = static_cast<TreeItem*>(index.internalPointer());
    item->setCompressed(compressed);

    emit dataChanged(index, index);
}

// Marking changes the colors of every item, the layout signals make views repaint all of them,
// while dataChanged() must not be given invalid indexes
void TreeModel::TreeModel::setMarkingEnabled(const bool enabled)
{
    markingEnabledFlag = enabled;

    emit layoutAboutToBeChanged();
    emit layoutChanged();
}

void TreeModel::TreeModel::setMarkingDarkMode(const bool enabled)
{
    markingDarkModeFlag = enabled;

    emit layoutAboutToBeChanged();
    emit layoutChanged();
}

void TreeModel::setMarking(const UModelIndex & index, const UINT8 marking)
{
    if (!index.isValid())
        return;

    TreeItem* item = static_cast<TreeItem*>(index.internalPointer());
    item->setMarking(marking);

    emit dataChanged(index, index);
}

void TreeModel::setOffset(const UModelIndex & index, const UINT32 offset)
{
    if (!index.isValid())
        return;

    TreeItem* item = static_cast<TreeItem*>(index.internalPointer());
    item->setOffset(offset);
    emit dataChanged(index, index);
}

void TreeModel::setType(const UModelIndex & index, const UINT8 data)
{
    if (!index.isValid())
        return;

    TreeItem* item = static_cast<TreeItem*>(index.internalPointer());
    item->setType(data);
    emit dataChanged(index, index);
}

void TreeModel::setSubtype(const UModelIndex & index, const UINT8 subtype)
{
    if (!index.isValid())
        return;

    TreeItem* item = static_cast<TreeItem*>(index.internalPointer());
    item->setSubtype(subtype);
    emit dataChanged(index, index);
}

void TreeModel::setName(const UModelIndex & index, const UString & data)
{
    if (!index.isValid())
        return;

    TreeItem* item = static_cast<TreeItem*>(index.internalPointer());
    item->setName(data);
    emit dataChanged(index, index);
}

void TreeModel::setText(const UModelIndex & index, const UString & data)
{
    if (!index.isValid())
        return;

    TreeItem* item = static_cast<TreeItem*>(index.internalPointer());
    item->setText(data);
    emit dataChanged(index, index);
}

void TreeModel::setInfo(const UModelIndex & index, const UString & data)
{
    if (!index.isValid())
        return;

    TreeItem* item = static_cast<TreeItem*>(index.internalPointer());
    item->setInfo(data);
    emit dataChanged(index, index);
}

void TreeModel::addInfo(const UModelIndex & index, const UString & data, const bool append)
{
    if (!index.isValid())
        return;

    TreeItem* item = static_cast<TreeItem*>(index.internalPointer());
    item->addInfo(data, append);
    emit dataChanged(index, index);
}

void TreeModel::addInfoLine(const UModelIndex & index, const UString & line)
{
    if (!index.isValid())
        return;

    const UString current = info(index);
    // bstrlib's endsWith isn't marked const, though it doesn't change the string
    const bool endsInBreak = const_cast<UString &>(current).endsWith("\n");
    addInfo(index, (current.isEmpty() || endsInBreak ? UString() : UString("\n")) + line);
}

void TreeModel::setAction(const UModelIndex & index, const UINT8 action)
{
    if (!index.isValid())
        return;

    TreeItem* item = static_cast<TreeItem*>(index.internalPointer());
    item->setAction(action);
    emit dataChanged(index, index);
}

bool TreeModel::addRecord(const UModelIndex & index, const UINT16 kind, const UByteArray & data)
{
    if (!index.isValid())
        return false;

    TreeItem* item = static_cast<TreeItem*>(index.internalPointer());
    if (!item->addRecord(kind, data))
        return false;
    emit dataChanged(index, index);
    return true;
}

std::vector<ItemRecord> TreeModel::records(const UModelIndex & index) const
{
    if (!index.isValid())
        return std::vector<ItemRecord>();

    TreeItem* item = static_cast<TreeItem*>(index.internalPointer());
    return item->records();
}

std::vector<ItemRecord> TreeModel::records(const UModelIndex & index, const UINT16 kind,
                                           const bool firstOnly) const
{
    if (!index.isValid())
        return std::vector<ItemRecord>();

    TreeItem* item = static_cast<TreeItem*>(index.internalPointer());
    return item->records(kind, firstOnly);
}

UINT32 TreeModel::recordCount(const UModelIndex & index) const
{
    if (!index.isValid())
        return 0;

    TreeItem* item = static_cast<TreeItem*>(index.internalPointer());
    return item->recordCount();
}

UByteArray TreeModel::alignmentBytes(const UModelIndex & index) const
{
    if (!index.isValid())
        return UByteArray();

    TreeItem* item = static_cast<TreeItem*>(index.internalPointer());
    return item->alignmentBytes();
}

bool TreeModel::hasEmptyAlignmentBytes(const UModelIndex & index) const
{
    if (!index.isValid())
        return true;

    TreeItem* item = static_cast<TreeItem*>(index.internalPointer());
    return item->hasEmptyAlignmentBytes();
}

void TreeModel::setAlignmentBytes(const UModelIndex & index, const UByteArray & data)
{
    if (!index.isValid())
        return;

    TreeItem* item = static_cast<TreeItem*>(index.internalPointer());
    item->setAlignmentBytes(data);
    emit dataChanged(index, index);
}

UByteArray TreeModel::uncompressedData(const UModelIndex & index) const
{
    if (!index.isValid())
        return UByteArray();

    TreeItem* item = static_cast<TreeItem*>(index.internalPointer());
    return item->uncompressedData();
}

bool TreeModel::hasEmptyUncompressedData(const UModelIndex & index) const
{
    if (!index.isValid())
        return true;

    TreeItem* item = static_cast<TreeItem*>(index.internalPointer());
    return item->hasEmptyUncompressedData();
}

void TreeModel::setUncompressedData(const UModelIndex & index, const UByteArray & data)
{
    if (!index.isValid())
        return;

    TreeItem* item = static_cast<TreeItem*>(index.internalPointer());
    item->setUncompressedData(data);
    emit dataChanged(index, index);
}

UModelIndex TreeModel::addItem(const UINT32 offset, const UINT8 type, const UINT8 subtype, const UString & name,
                               const UString & text, const UString & info, const UByteArray & header,
                               const UByteArray & body, const UByteArray & tail, const ItemFixedState fixed,
                               const UModelIndex & parent, const UINT8 requestedMode)
{
    TreeItem* item = 0;
    TreeItem* parentItem = 0;
    int parentColumn = 0;
    UINT8 mode = requestedMode;

    if (!parent.isValid())
        parentItem = rootItem;
    else {
        // Appending to the parent of the insertion point puts the item before it
        if (mode == CREATE_MODE_APPEND
            && insertionPoint
            && insertionPoint->parent() == static_cast<TreeItem*>(parent.internalPointer())) {
            mode = CREATE_MODE_BEFORE;
        }
        if (mode == CREATE_MODE_BEFORE && requestedMode == CREATE_MODE_APPEND) {
            item = insertionPoint;
            parentItem = item->parent();
            parentColumn = parent.column();
        }
        else if (mode == CREATE_MODE_BEFORE || mode == CREATE_MODE_AFTER) {
            item = static_cast<TreeItem*>(parent.internalPointer());
            parentItem = item->parent();
            parentColumn = parent.parent().column();
        }
        else {
            parentItem = static_cast<TreeItem*>(parent.internalPointer());
            parentColumn = parent.column();
        }
    }

    // Verify that the item has at least a single byte between its header, body and tail
    if (header.isEmpty() && body.isEmpty() && tail.isEmpty()) {
        return UModelIndex();
    }

    // The row of the new item is announced with the insertion signals, so views and persistent indexes follow it
    int row;
    if (mode == CREATE_MODE_APPEND)
        row = parentItem->childCount();
    else if (mode == CREATE_MODE_PREPEND)
        row = 0;
    else if ((mode == CREATE_MODE_BEFORE || mode == CREATE_MODE_AFTER) && item)
        row = item->row() + (mode == CREATE_MODE_AFTER ? 1 : 0);
    else
        return UModelIndex();

    TreeItem* newItem = new TreeItem(offset, type, subtype, name, text, info, header, body, tail, Movable,
                                     this->compressed(parent), parentItem);
    const UModelIndex parentIndex =
        parentItem == rootItem ? UModelIndex() : createIndex(parentItem->row(), 0, parentItem);
    beginInsertRows(parentIndex, row, row);
    if (mode == CREATE_MODE_APPEND)
        parentItem->appendChild(newItem);
    else if (mode == CREATE_MODE_PREPEND)
        parentItem->prependChild(newItem);
    else if (mode == CREATE_MODE_BEFORE)
        parentItem->insertChildBefore(item, newItem);
    else
        parentItem->insertChildAfter(item, newItem);
    endInsertRows();

    UModelIndex created = createIndex(newItem->row(), parentColumn, newItem);
    setFixed(created, (bool)fixed); // Non-trivial logic requires additional call
    return created;
}

UModelIndex TreeModel::findParentOfType(const UModelIndex & index, UINT8 type) const
{
    if (!index.isValid() || !index.parent().isValid())
        return UModelIndex();

    TreeItem* item;
    UModelIndex parent = index.parent();

    for (item = static_cast<TreeItem*>(parent.internalPointer());
         item != NULL && item != rootItem && item->type() != type;
         item = static_cast<TreeItem*>(parent.internalPointer()))
        parent = parent.parent();
    if (item != NULL && item != rootItem)
        return parent;

    return UModelIndex();
}

UModelIndex TreeModel::findLastParentOfType(const UModelIndex & index, UINT8 type) const
{
    if (!index.isValid())
        return UModelIndex();

    UModelIndex lastParentOfType = findParentOfType(index, type);

    if (!lastParentOfType.isValid())
        return UModelIndex();

    UModelIndex currentParentOfType = findParentOfType(lastParentOfType, type);
    while (currentParentOfType.isValid()) {
        lastParentOfType = currentParentOfType;
        currentParentOfType = findParentOfType(lastParentOfType, type);
    }

    return lastParentOfType;
}

UModelIndex TreeModel::findByBase(const UINT32 base, const UModelIndex & parent, UINT32* offsetInItem) const
{
    UModelIndex parentIndex = parent.isValid() ? parent : index(0, 0);
    // The base of a child is the base of its parent plus its offset, computing it from the root
    // for every child made searches in wide trees quadratic
    UINT32 parentBase = this->base(parentIndex);
    UINT32 position = base;

goDeeper:
    int n = rowCount(parentIndex);
    for (int i = 0; i < n; i++) {
        UModelIndex currentIndex = parentIndex.model()->index(i, 0, parentIndex);

        UINT32 currentBase = parentBase + offset(currentIndex);
        UINT32 fullSize = this->fullSize(currentIndex);
        if ((compressed(currentIndex) == false
             || (compressed(currentIndex) == true
                 && compressed(currentIndex.parent())
                     == false)) // Base is meaningful only for true uncompressed items
            && currentBase <= position
            && position < currentBase + fullSize) { // It must be in range [currentBase, currentBase + fullSize)
            // Found a better candidate
            parentIndex = currentIndex;
            parentBase = currentBase;

            // The items in the rest of split data are below the item that shows the whole, and the offsets there
            // count on from its first part
            SPLIT_ITEM_REST_RECORD restRecord = { };
            if (type(currentIndex) == Types::CpdPartition && record(currentIndex, restRecord)) {
                SPLIT_ITEM_RECORD splitRecord = { };
                UModelIndex splitItem = findByBase(restRecord.itemBase);
                while (splitItem.isValid() && !record(splitItem, splitRecord))
                    splitItem = splitItem.parent();
                if (splitItem.isValid() && rowCount(splitItem) > 0) {
                    parentIndex = splitItem;
                    parentBase = restRecord.itemBase;
                    position = parentBase + splitRecord.firstSize + (position - currentBase);
                }
            }
            goto goDeeper;
        }
    }

    if (offsetInItem != NULL)
        *offsetInItem = position - parentBase;
    return (parentIndex == index(0, 0) ? UModelIndex() : parentIndex);
}

UModelIndex TreeModel::updatedIndex(const UModelIndex* oldIndex) const
{
    if (!oldIndex || !oldIndex->isValid())
        return UModelIndex();

    return index(static_cast<TreeItem*>(oldIndex->internalPointer())->row(), 0, oldIndex->parent());
}
