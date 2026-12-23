/* changedtreemodel.h

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

The tree of an image together with the changes to it.
*/

#ifndef CHANGEDTREEMODEL_H
#define CHANGEDTREEMODEL_H

#include <QAbstractProxyModel>

#include <map>
#include <vector>

#include "../common/basetypes.h"
#include "../common/buildsession.h"
#include "../common/treemodel.h"

// The tree of the opened image as the window shows it: with the changes in the Action column, and a line for each
// inserted item. The engine's tree stays as it is, and its indexes never mix with those of this one
class ChangedTreeModel : public QAbstractProxyModel {
public:
    explicit ChangedTreeModel(QObject* parent = NULL) : QAbstractProxyModel(parent), tree(NULL) { }
    ~ChangedTreeModel();

    // The tree has to be complete, and to stay until another one or NULL takes its place. Forgets the changes
    void setImage(TreeModel* model);
    void setChanges(const std::vector<NumberedChange> & changes);

    // These take an index of this model
    bool isInserted(const QModelIndex & index) const;
    // The line of the new item of a change, or none if the change inserts nothing
    QModelIndex lineOfNew(const UINT32 number) const;
    std::vector<UINT32> changesAt(const QModelIndex & index) const; // Their numbers

    // Gives an invalid index for an inserted item
    QModelIndex mapToSource(const QModelIndex & proxyIndex) const;
    QModelIndex mapFromSource(const QModelIndex & sourceIndex) const;

    QModelIndex index(int row, int column, const QModelIndex & parent = QModelIndex()) const;
    QModelIndex parent(const QModelIndex & index) const;
    int rowCount(const QModelIndex & parent = QModelIndex()) const;
    int columnCount(const QModelIndex & parent = QModelIndex()) const;
    bool hasChildren(const QModelIndex & parent = QModelIndex()) const;
    QVariant data(const QModelIndex & index, int role) const;
    QVariant headerData(int section, Qt::Orientation orientation, int role) const;
    Qt::ItemFlags flags(const QModelIndex & index) const;
    QModelIndex buddy(const QModelIndex & index) const { return index; }

private:
    struct Inserted {
        int before;  // The row in the tree of the item it comes before, or their number behind the last one
        UINT8 order; // Among those with the same one, as the builder sorts them
        NumberedChange numbered;
    };
    // The lines below an item. Every index of such a line holds them, so no line has to be searched for
    struct Lines {
        QModelIndex parent; // In the tree
        std::vector<Inserted> inserted;
    };
    typedef std::map<const void*, std::vector<NumberedChange>> Marks;

    const TreeModel emptyTree; // Has the titles of the columns when there is no other one
    TreeModel* tree;
    mutable std::map<const void*, Lines*> linesBelow; // By the item of the tree they are below
    Marks marks;                                      // The changes to an item of the tree

    static Lines* linesOf(const QModelIndex & index) { return static_cast<Lines*>(index.internalPointer()); }
    static const Inserted* insertedAt(const QModelIndex & index);
    Lines* linesBelowItem(const QModelIndex & sourceParent) const;
    static std::vector<UINT32> numbersIn(const Marks & marks, const void* item);
    Inserted placeOfNew(const NumberedChange & numbered, const QModelIndex & sourceParent) const;
    void forget();
    void setInserted(Lines* lines, const std::vector<Inserted> & wanted);
    void setMarks(const Marks & wanted);
    QVariant insertedData(const ImageChange & change, const int column, const int role) const;
};

#endif // CHANGEDTREEMODEL_H
