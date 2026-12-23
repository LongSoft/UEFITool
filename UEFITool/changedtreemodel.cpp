/* changedtreemodel.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 */

#include "changedtreemodel.h"

#include <QStringList>

#include <set>

#include "../common/buildreport.h"
#include "../common/files.h"
#include "../common/formats/uefi/uefi_file.h"
#include "../common/types.h"

static bool isInsertion(const UINT8 kind)
{
    return kind == ChangeKinds::InsertBefore
        || kind == ChangeKinds::InsertBehind
        || kind == ChangeKinds::InsertInto;
}

ChangedTreeModel::~ChangedTreeModel()
{
    forget();
}

void ChangedTreeModel::forget()
{
    std::map<const void*, Lines*>::iterator lines;
    for (lines = linesBelow.begin(); lines != linesBelow.end(); ++lines)
        delete lines->second;
    linesBelow.clear();
    marks.clear();
}

void ChangedTreeModel::setImage(TreeModel* model)
{
    beginResetModel();
    forget();
    tree = model;
    setSourceModel(model);
    endResetModel();
}

ChangedTreeModel::Lines* ChangedTreeModel::linesBelowItem(const QModelIndex & sourceParent) const
{
    Lines*& lines = linesBelow[sourceParent.internalPointer()];
    if (!lines) {
        lines = new Lines();
        lines->parent = sourceParent;
    }
    return lines;
}

// The inserted item of a line, or NULL for an item of the tree
const ChangedTreeModel::Inserted* ChangedTreeModel::insertedAt(const QModelIndex & index)
{
    if (!index.isValid())
        return NULL;
    const std::vector<Inserted> & inserted = linesOf(index)->inserted;
    for (size_t i = 0; i < inserted.size(); i++) {
        if (inserted[i].before + (int)i == index.row())
            return &inserted[i];
    }
    return NULL;
}

bool ChangedTreeModel::isInserted(const QModelIndex & index) const
{
    return insertedAt(index) != NULL;
}

QModelIndex ChangedTreeModel::lineOfNew(const UINT32 number) const
{
    std::map<const void*, Lines*>::const_iterator lines;
    for (lines = linesBelow.begin(); lines != linesBelow.end(); ++lines) {
        const std::vector<Inserted> & inserted = lines->second->inserted;
        for (size_t i = 0; i < inserted.size(); i++) {
            if (inserted[i].numbered.number == number)
                return createIndex(inserted[i].before + (int)i, TreeColumns::Name, lines->second);
        }
    }
    return QModelIndex();
}

QModelIndex ChangedTreeModel::mapToSource(const QModelIndex & proxyIndex) const
{
    if (!tree || !proxyIndex.isValid() || isInserted(proxyIndex))
        return QModelIndex();
    const Lines* lines = linesOf(proxyIndex);
    int row = proxyIndex.row();
    for (size_t i = 0; i < lines->inserted.size(); i++) {
        if (lines->inserted[i].before + (int)i < proxyIndex.row())
            row--;
    }
    return tree->index(row, proxyIndex.column(), lines->parent);
}

QModelIndex ChangedTreeModel::mapFromSource(const QModelIndex & sourceIndex) const
{
    if (!tree || !sourceIndex.isValid())
        return QModelIndex();
    Lines* lines = linesBelowItem(sourceIndex.parent());
    int row = sourceIndex.row();
    for (size_t i = 0; i < lines->inserted.size(); i++) {
        if (lines->inserted[i].before <= sourceIndex.row())
            row++;
    }
    return createIndex(row, sourceIndex.column(), lines);
}

QModelIndex ChangedTreeModel::index(int row, int column, const QModelIndex & parent) const
{
    if (row < 0 || column < 0 || row >= rowCount(parent) || column >= columnCount(parent))
        return QModelIndex();
    return createIndex(row, column, linesBelowItem(mapToSource(parent)));
}

QModelIndex ChangedTreeModel::parent(const QModelIndex & index) const
{
    if (!index.isValid())
        return QModelIndex();
    return mapFromSource(linesOf(index)->parent);
}

int ChangedTreeModel::rowCount(const QModelIndex & parent) const
{
    if (!tree || parent.column() > 0 || isInserted(parent))
        return 0;
    const QModelIndex sourceParent = mapToSource(parent);
    return tree->rowCount(sourceParent) + (int)linesBelowItem(sourceParent)->inserted.size();
}

int ChangedTreeModel::columnCount(const QModelIndex &) const
{
    return TreeColumns::Count; // Also without a tree, or a view would forget the widths of its columns
}

bool ChangedTreeModel::hasChildren(const QModelIndex & parent) const
{
    return rowCount(parent) > 0;
}

Qt::ItemFlags ChangedTreeModel::flags(const QModelIndex & index) const
{
    if (!index.isValid())
        return Qt::NoItemFlags;
    return Qt::ItemIsEnabled | Qt::ItemIsSelectable;
}

QVariant ChangedTreeModel::headerData(int section, Qt::Orientation orientation, int role) const
{
    return emptyTree.headerData(section, orientation, role);
}

// The numbers of the changes to an item of the tree
std::vector<UINT32> ChangedTreeModel::numbersIn(const Marks & marks, const void* item)
{
    std::vector<UINT32> numbers;
    const Marks::const_iterator found = marks.find(item);
    for (size_t i = 0; found != marks.end() && i < found->second.size(); i++)
        numbers.push_back(found->second[i].number);
    return numbers;
}

std::vector<UINT32> ChangedTreeModel::changesAt(const QModelIndex & index) const
{
    const Inserted* inserted = insertedAt(index);
    if (inserted)
        return std::vector<UINT32>(1, inserted->numbered.number);
    const QModelIndex item = mapToSource(index);
    return item.isValid() ? numbersIn(marks, item.internalPointer()) : std::vector<UINT32>();
}

// Its line has the words of the tree for what it is, and those of the report for what happens to it
QVariant ChangedTreeModel::insertedData(const ImageChange & change, const int column, const int role) const
{
    if (role == Qt::ToolTipRole)
        return changeToText(*tree, change);
    if (role != Qt::DisplayRole)
        return QVariant();
    UINT8 type = tree->type(change.index);
    if (change.kind == ChangeKinds::InsertInto)
        type = type == Types::Volume ? (UINT8)Types::File : (UINT8)Types::Section;
    switch (column) {
        case TreeColumns::Name:   return inOneLine(uFromUtf8(nameAlone(uToUtf8(change.source))));
        case TreeColumns::Action: return actionWord(change);
        case TreeColumns::Type:   return itemTypeToUString(type);
    }
    return QVariant();
}

QVariant ChangedTreeModel::data(const QModelIndex & index, int role) const
{
    const Inserted* inserted = insertedAt(index);
    if (inserted)
        return insertedData(inserted->numbered.change, index.column(), role);
    const QModelIndex item = mapToSource(index);
    if (!item.isValid())
        return QVariant();
    const Marks::const_iterator found = marks.find(item.internalPointer());
    const bool isAboutChanges = role == Qt::DisplayRole || role == Qt::ToolTipRole;
    if (found == marks.end() || index.column() != TreeColumns::Action || !isAboutChanges)
        return tree->data(item, role);

    QStringList words;
    QStringList sentences;
    for (size_t i = 0; i < found->second.size(); i++) {
        const ImageChange & change = found->second[i].change;
        words.append(actionWord(change));
        sentences.append(changeToText(*tree, change));
    }
    words.removeDuplicates();
    if (role == Qt::ToolTipRole)
        return sentences.join("\n");
    return words.join(", ");
}

namespace {

// New items at the same place, in the order of the builder: those for a pad file with room are right behind it,
// and those for free space, or for the end of an item, come last
enum : UINT8 { IntoPad = 0, BehindItem = 1, BeforeItem = 2, IntoRest = 3 };

} // namespace

// Where the builder puts a new item. In a volume that is where the room is: the free space, or else the largest
// pad file
ChangedTreeModel::Inserted ChangedTreeModel::placeOfNew(const NumberedChange & numbered,
                                                        const QModelIndex & sourceParent) const
{
    Inserted item = { numbered.change.index.row(), BeforeItem, numbered };
    if (numbered.change.kind == ChangeKinds::InsertBefore)
        return item;
    if (numbered.change.kind == ChangeKinds::InsertBehind) {
        item.before++;
        item.order = BehindItem;
        return item;
    }
    item.before = tree->rowCount(sourceParent);
    item.order = IntoRest;
    if (tree->type(sourceParent) != Types::Volume)
        return item;
    UINT32 mostRoom = 0;
    for (int row = 0; row < tree->rowCount(sourceParent); row++) {
        const QModelIndex other = tree->index(row, 0, sourceParent);
        if (tree->type(other) == Types::FreeSpace) {
            item.before = row;
            item.order = IntoRest;
            return item;
        }
        const bool isPad = tree->type(other) == Types::File && tree->subtype(other) == EFI_FV_FILETYPE_PAD;
        if (isPad && tree->fullSize(other) > mostRoom) {
            mostRoom = tree->fullSize(other);
            item.before = row + 1;
            item.order = IntoPad;
        }
    }
    return item;
}

// Lines come and go one by one, so that a view keeps what is selected and open. A change always has the same place
// among the others, so the lines that stay keep their order
void ChangedTreeModel::setInserted(Lines* lines, const std::vector<Inserted> & wanted)
{
    const QModelIndex parent = mapFromSource(lines->parent);
    std::vector<Inserted> & shown = lines->inserted;
    std::set<UINT32> numbers;
    for (size_t i = 0; i < wanted.size(); i++)
        numbers.insert(wanted[i].numbered.number);
    for (size_t i = shown.size(); i > 0; i--) {
        const Inserted & last = shown[i - 1];
        if (numbers.count(last.numbered.number) > 0)
            continue;
        const int row = last.before + (int)i - 1;
        beginRemoveRows(parent, row, row);
        shown.erase(shown.begin() + (std::ptrdiff_t)i - 1);
        endRemoveRows();
    }
    for (size_t i = 0; i < wanted.size(); i++) {
        if (i < shown.size() && shown[i].numbered.number == wanted[i].numbered.number)
            continue;
        const int row = wanted[i].before + (int)i;
        beginInsertRows(parent, row, row);
        shown.insert(shown.begin() + (std::ptrdiff_t)i, wanted[i]);
        endInsertRows();
    }
}

void ChangedTreeModel::setMarks(const Marks & wanted)
{
    const Marks older = marks;
    marks = wanted;
    std::map<const void*, QModelIndex> items;
    Marks::const_iterator mark;
    for (mark = older.begin(); mark != older.end(); ++mark)
        items[mark->first] = mark->second[0].change.index;
    for (mark = wanted.begin(); mark != wanted.end(); ++mark)
        items[mark->first] = mark->second[0].change.index;

    std::map<const void*, QModelIndex>::const_iterator item;
    for (item = items.begin(); item != items.end(); ++item) {
        if (numbersIn(older, item->first) == numbersIn(wanted, item->first))
            continue;
        const QModelIndex cell = mapFromSource(item->second.sibling(item->second.row(), TreeColumns::Action));
        emit dataChanged(cell, cell);
    }
}

static bool comesFirst(const int before, const UINT8 order, const int otherBefore, const UINT8 otherOrder)
{
    return before < otherBefore || (before == otherBefore && order < otherOrder);
}

void ChangedTreeModel::setChanges(const std::vector<NumberedChange> & changes)
{
    if (!tree)
        return;
    std::map<const void*, std::vector<Inserted>> wanted;
    Marks wantedMarks;
    for (size_t i = 0; i < changes.size(); i++) {
        const ImageChange & change = changes[i].change;
        if (!isInsertion(change.kind)) {
            wantedMarks[change.index.internalPointer()].push_back(changes[i]);
            continue;
        }
        QModelIndex holder = change.index;
        if (change.kind != ChangeKinds::InsertInto)
            holder = change.index.parent();
        (void)linesBelowItem(holder);
        const Inserted item = placeOfNew(changes[i], holder);
        std::vector<Inserted> & items = wanted[holder.internalPointer()];
        size_t place = items.size();
        while (place > 0 && comesFirst(item.before, item.order, items[place - 1].before, items[place - 1].order))
            place--;
        items.insert(items.begin() + (std::ptrdiff_t)place, item);
    }
    std::map<const void*, Lines*>::const_iterator lines;
    for (lines = linesBelow.begin(); lines != linesBelow.end(); ++lines)
        setInserted(lines->second, wanted[lines->first]);
    setMarks(wantedMarks);
}
