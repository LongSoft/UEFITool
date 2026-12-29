/* treemodel.h

Copyright (c) 2016, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#ifndef TREEMODEL_H
#define TREEMODEL_H

#if defined(QT_CORE_LIB)
// Use Qt classes
#include <QAbstractItemModel>
#include <QModelIndex>
#include <QVariant>
#include <QObject>

#include "ustring.h"
#include "ubytearray.h"
#include "basetypes.h"
#include "types.h"
#include "treeitem.h"
#include "bytereader.h"

#define UModelIndex QModelIndex
#else
// Use own implementation
#include "ustring.h"
#include "ubytearray.h"
#include "basetypes.h"
#include "types.h"
#include "treeitem.h"
#include "bytereader.h"

class TreeModel;

class UModelIndex {
    friend class TreeModel;

public:
    inline UModelIndex() : r(-1), c(-1), i(0), m(0) { }
    // compiler-generated copy/move ctors/assignment operators are fine!
    inline int row() const { return r; }
    inline int column() const { return c; }
    inline uint64_t internalId() const { return i; }
    inline void* internalPointer() const { return reinterpret_cast<void*>(i); }
    inline UModelIndex parent() const;
    inline UModelIndex child(int row, int column) const;
    inline UString data(int role) const;
    inline const TreeModel* model() const { return m; }
    inline bool isValid() const { return (r >= 0) && (c >= 0) && (m != 0); }
    inline bool operator==(const UModelIndex & other) const
    {
        return (other.r == r) && (other.i == i) && (other.c == c) && (other.m == m);
    }
    inline bool operator!=(const UModelIndex & other) const { return !(*this == other); }
    inline bool operator<(const UModelIndex & other) const
    {
        return r < other.r
            || (r == other.r && (c < other.c || (c == other.c && (i < other.i || (i == other.i && m < other.m)))));
    }

private:
    inline UModelIndex(int arow, int acolumn, void* ptr, const TreeModel* amodel)
        : r(arow),
          c(acolumn),
          i(reinterpret_cast<uint64_t>(ptr)),
          m(amodel)
    { }
    inline UModelIndex(int arow, int acolumn, uint64_t id, const TreeModel* amodel)
        : r(arow),
          c(acolumn),
          i(id),
          m(amodel)
    { }
    int r, c;
    uint64_t i;
    const TreeModel* m;
};
#endif

#if defined(QT_CORE_LIB)
class TreeModel : public QAbstractItemModel {
private:
    TreeItem* rootItem;
    TreeItem* insertionPoint;
    size_t addedItems;

public:
    QVariant data(const UModelIndex & index, int role) const;
    Qt::ItemFlags flags(const UModelIndex & index) const;
    QVariant headerData(int section, Qt::Orientation orientation, int role = Qt::DisplayRole) const;
    TreeModel(QObject* parent = 0) : QAbstractItemModel(parent), insertionPoint(NULL), addedItems(0)
    {
        rootItem = new TreeItem(0, Types::Root, 0, UString(), UString(), UString(), UByteArray(), UByteArray(),
                                UByteArray(), false);
    }

#else
#define emit

class TreeModel {
private:
    TreeItem* rootItem;
    TreeItem* insertionPoint;
    size_t addedItems;

    void dataChanged(const UModelIndex &, const UModelIndex &) { }
    void layoutAboutToBeChanged() { }
    void layoutChanged() { }
    void beginInsertRows(const UModelIndex &, int, int) { }
    void endInsertRows() { }

public:
    UString data(const UModelIndex & index, int role) const;
    UString headerData(int section, int orientation, int role = 0) const;

    TreeModel() : insertionPoint(NULL), addedItems(0)
    {
        rootItem = new TreeItem(0, Types::Root, 0, UString(), UString(), UString(), UByteArray(), UByteArray(),
                                UByteArray(), false);
    }

    bool hasIndex(int row, int column, const UModelIndex & parent = UModelIndex()) const
    {
        if (row < 0 || column < 0)
            return false;
        return row < rowCount(parent) && column < columnCount(parent);
    }

    UModelIndex createIndex(int row, int column, void* data) const { return UModelIndex(row, column, data, this); }
#endif

    ~TreeModel() { delete rootItem; }

    UModelIndex index(int row, int column, const UModelIndex & parent = UModelIndex()) const;
    UModelIndex parent(const UModelIndex & index) const;
    int rowCount(const UModelIndex & parent = UModelIndex()) const;
    size_t itemCount() const { return addedItems; } // In the whole tree, which never loses one
    int columnCount(const UModelIndex & parent = UModelIndex()) const;

    UINT8 action(const UModelIndex & index) const;
    void setAction(const UModelIndex & index, const UINT8 action);

    UINT32 base(const UModelIndex & index) const;
    // The bytes an item's children lie in: its body, or its unpacked data, or the whole of its data when that is
    // split over two places of the image
    UByteArray wholeBody(const UModelIndex & index) const;
    // The places in the image of an item's bytes, as base and size: two for an item across the cut of split data
    std::vector<std::pair<UINT32, UINT32>> imageRanges(const UModelIndex & index) const;
    UINT32 offset(const UModelIndex & index) const;
    void setOffset(const UModelIndex & index, const UINT32 offset);

    UINT8 type(const UModelIndex & index) const;
    void setType(const UModelIndex & index, const UINT8 type);

    UINT8 subtype(const UModelIndex & index) const;
    void setSubtype(const UModelIndex & index, const UINT8 subtype);

    UString name(const UModelIndex & index) const;
    void setName(const UModelIndex & index, const UString & name);

    UString text(const UModelIndex & index) const;
    void setText(const UModelIndex & index, const UString & text);

    UString info(const UModelIndex & index) const;
    void setInfo(const UModelIndex & index, const UString & info);
    void addInfo(const UModelIndex & index, const UString & info, const bool append = true);
    // Appends a line, with a line break before it unless the info is empty or already ends in one: two breaks
    // in a row show as an empty line, also after the size lines prepended to every info once parsing ends
    void addInfoLine(const UModelIndex & index, const UString & line);

    bool compressed(const UModelIndex & index) const;
    // The items below the item lie in the data unpacked from it, so their offsets aren't offsets in the data
    // around the item
    bool holdsUnpackedData(const UModelIndex & index) const;
    // The item's bytes are bytes of the image: it isn't compressed, or compressed data begins at it
    bool inImage(const UModelIndex & index) const;
    // The item has its address when the x86 side starts: it is in the image, or in data the PSP decompresses
    // before then, and not in data decompressed again inside that
    bool hasFixedAddress(const UModelIndex & index) const;
    void setCompressed(const UModelIndex & index, const bool compressed);

    UByteArray uncompressedData(const UModelIndex & index) const;
    bool hasEmptyUncompressedData(const UModelIndex & index) const;
    void setUncompressedData(const UModelIndex & index, const UByteArray & ucdata);

    // How the body is packed, one of COMPRESSION_ALGORITHM_*, also if it can't be unpacked
    UINT8 packing(const UModelIndex & index) const;
    void setPacking(const UModelIndex & index, const UINT8 algorithm);

    // Where the processor sees the first byte of the item, or NO_ITEM_ADDRESS if it has no fixed address
    UINT64 address(const UModelIndex & index) const;
    void setAddress(const UModelIndex & index, const UINT64 address);

    // How much of the item hashes and signatures cover, one of ItemCoverage, and the worst of their results, one
    // of IntegrityResults, or 0 for an item none of them covers
    UINT8 coverage(const UModelIndex & index) const;
    UINT8 coverageResult(const UModelIndex & index) const;
    // One of CoverageKinds: Signature as soon as one protects some of the covered bytes
    UINT8 coverageKind(const UModelIndex & index) const;
    void setCoverage(const UModelIndex & index, const UINT8 coverage, const UINT8 result, const UINT8 kind);

    UByteArray full(const UModelIndex & index) const;
    UINT32 fullSize(const UModelIndex & index) const;

    UByteArray header(const UModelIndex & index) const;
    bool hasEmptyHeader(const UModelIndex & index) const;
    UINT32 headerSize(const UModelIndex & index) const;

    UByteArray body(const UModelIndex & index) const;
    bool hasEmptyBody(const UModelIndex & index) const;
    UINT32 bodySize(const UModelIndex & index) const;

    UByteArray tail(const UModelIndex & index) const;
    bool hasEmptyTail(const UModelIndex & index) const;
    UINT32 tailSize(const UModelIndex & index) const;

    UByteArray alignmentBytes(const UModelIndex & index) const;
    bool hasEmptyAlignmentBytes(const UModelIndex & index) const;
    void setAlignmentBytes(const UModelIndex & index, const UByteArray & abytes);

    // Records are only ever added: a fact found later is a record of its own, never a change to an earlier one
    bool addRecord(const UModelIndex & index, const UINT16 kind, const UByteArray & data);
    template <typename T> bool addRecord(const UModelIndex & index, const T & value)
    {
        return addRecord(index, (UINT16)T::kind,
                         UByteArray(reinterpret_cast<const char*>(&value), (int)sizeof(T)));
    }
    std::vector<ItemRecord> records(const UModelIndex & index) const;
    std::vector<ItemRecord> records(const UModelIndex & index, const UINT16 kind,
                                    const bool firstOnly = false) const;
    UINT32 recordCount(const UModelIndex & index) const;
    // Copies the first record of the value's kind into value, false when there is none or it is too short
    template <typename T> bool record(const UModelIndex & index, T & value) const
    {
        const std::vector<ItemRecord> found = records(index, (UINT16)T::kind, true);
        return !found.empty() && ByteReader(found[0].data).read(0, value);
    }

    UModelIndex addItem(const UINT32 offset, const UINT8 type, const UINT8 subtype, const UString & name,
                        const UString & text, const UString & info, const UByteArray & header,
                        const UByteArray & body, const UByteArray & tail,
                        const UModelIndex & parent = UModelIndex(), const UINT8 mode = CREATE_MODE_APPEND);

    // While set, items appended to the parent of this item are inserted right before it instead,
    // so an area can be parsed into the gap before an item that is already in the tree
    void setInsertionPoint(const UModelIndex & before)
    {
        insertionPoint = before.isValid() ? static_cast<TreeItem*>(before.internalPointer()) : NULL;
    }
    UModelIndex getInsertionPoint() const
    {
        return insertionPoint ? createIndex(insertionPoint->row(), 0, insertionPoint) : UModelIndex();
    }

    UModelIndex findParentOfType(const UModelIndex & index, UINT8 type) const;
    UModelIndex findLastParentOfType(const UModelIndex & index, UINT8 type) const;
    // The deepest item holding the byte of the image at base, and the byte's offset in it
    UModelIndex findByBase(const UINT32 base, const UModelIndex & parent = UModelIndex(),
                           UINT32* offsetInItem = NULL) const;

    UModelIndex updatedIndex(const UModelIndex* oldIndex) const;
};

#if defined(QT_CORE_LIB)
// Nothing required here
#else
inline UModelIndex UModelIndex::parent() const
{
    return m ? m->parent(*this) : UModelIndex();
}
inline UModelIndex UModelIndex::child(int row, int column) const
{
    return m ? m->index(row, column, *this) : UModelIndex();
}
inline UString UModelIndex::data(int role) const
{
    return m ? m->data(*this, role) : UString();
}
#endif

// Where an item is in the tree: its rows, such as 0.0.1. Empty for no item
UString pathOf(const UModelIndex & index);

// Where in the data that the children of an item lie in a pattern can be without being in one of them as a whole:
// over the end of a child, or in bytes that are part of no child's header or body, such as those that align it.
// Each range goes from its first offset up to the second one
std::vector<std::pair<UINT32, UINT32>> rangesBetweenChildren(const TreeModel* model, const UModelIndex & index,
                                                             const UINT32 dataSize, const UINT32 patternSize);

#endif // TREEMODEL_H
