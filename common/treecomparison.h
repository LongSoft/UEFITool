/* treecomparison.h

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#ifndef TREECOMPARISON_H
#define TREECOMPARISON_H

#include <map>
#include <set>
#include <vector>

#include "basetypes.h"
#include "ffsbuilder.h"
#include "itemplaces.h"
#include "resolver.h"
#include "treemodel.h"
#include "ubytearray.h"
#include "ustring.h"

// Something in the new tree that no change explains, or that is missing there
struct TreeDifference {
    UModelIndex before; // In the tree from before the changes. Either can be invalid
    UModelIndex after;
    UString text;
};

// How many of the drivers in a volume firmware starts in another place of the order than before
struct StartOrderChange {
    UModelIndex volume; // In the tree from before the changes
    UINT32 changed;     // The fewest that have to change places for the new order
    UINT32 drivers;
};

// Every item that the changes don't touch has to be there after a build, with the same bytes and in the same
// order, but for what the build says it did. Room is the builder's to arrange, code can be linked for a new
// place, entries of a FIT have to lead to the updates that they led to, and a vendor hash that was right can have
// another value that is right
class TreeComparison {
public:
    TreeComparison(const TreeModel & before, const TreeModel & after, const ItemChanges & itemChanges,
                   const LoggedChanges & logged = LoggedChanges());

    // Goes through both trees. It stops after a number of differences, as those behind the first few say
    // nothing new
    std::vector<TreeDifference> find();

    // What became of a replaced or inserted item, by its number in the changes. Invalid if it isn't there, or
    // if it is an empty pad file. It is known once the trees were compared, as is the next one
    UModelIndex replaced(const size_t number) const;
    // All items that the data of a replacement became, each with what is in it
    std::vector<UModelIndex> replacedItems(const size_t number) const;
    UModelIndex inserted(const size_t number) const;

    // The volumes whose drivers firmware starts in another order, as both trees tell. What an a priori file lists
    // comes first, in its order. New files and those that are gone don't count. It is known once the trees were
    // compared
    std::vector<StartOrderChange> startOrderChanges() const { return newStartOrders; }

    // The item that one of the new tree was before the changes, or the innermost one around it that was there
    UModelIndex itemBefore(const UModelIndex & after) const;

private:
    // An item that the new tree has to have in a parent
    struct ExpectedItem {
        UModelIndex index; // Invalid for an inserted one
        const ItemReplacement* replacement;
        const ItemInsertion* insertion;
        size_t number; // Of the change
        bool isLoose;  // The parser can find other items at its place
        UModelIndex besideEntry; // For the entry that a FIT gets for a new update, the one next to it
    };

    struct NewFitEntry {
        UModelIndex index; // In the new tree
        UModelIndex beside;
        size_t number; // Of the change with the update that it is for
    };

    const TreeModel & oldModel;
    const TreeModel & newModel;
    const ItemChanges & changes;
    ItemPlaces oldPlaces;
    std::vector<TreeDifference> differences;
    std::map<const void*, size_t> replacements;            // Their numbers, by item
    std::map<const void*, std::vector<size_t>> insertions; // The same, by the item they go to
    std::set<const void*> removedItems;
    std::set<const void*> keptItems;
    std::set<const void*> holders;            // Items around changes
    std::map<UINT32, UModelIndex> splitRests; // Items with the rest of split data, by the base of the split item
    std::set<const void*> changedRests;       // Those with bytes of a change in them
    std::vector<std::vector<UModelIndex>> newReplaced;
    std::vector<UModelIndex> newInserted;
    std::vector<NewFitEntry> newFitEntries;
    bool hasOtherUpdates;                        // Whether microcode updates come or go
    std::set<const void*> microcodeHolders;      // Of both trees, the items with updates in them
    std::map<const void*, UModelIndex> oldItems; // By the item of the new tree
    std::set<const void*> looseItems;            // Of the old tree, compared by their bytes alone
    std::set<const void*> sameItems;             // Of the new tree, with all in them
    std::set<UINT32> oldRightHashes;             // Of each tree, the groups of the right hashes and signatures
    std::set<UINT32> newRightHashes;
    std::map<const void*, OtherOrder> reordered; // By the volume
    std::set<const void*> movedCbfsFiles;        // Those that the build says it moved
    std::vector<ExpectedItem> goneCbfsFiles;     // Those of them that aren't in their part of the CBFS any more
    std::vector<UModelIndex> newCbfsFiles;       // In a part that didn't have them
    std::vector<StartOrderChange> newStartOrders;
    std::set<const void*> otherHeaders; // Items that the build says it gave another header, or room for one
    std::set<const void*> newVersions;  // Volumes that are of version 3 now, as it says

    void collectSplitRests(const UModelIndex & index);
    void collectMicrocodeHolders(const TreeModel & model, const UModelIndex & index);
    bool isPaddingBesideMicrocode(const TreeModel & model, const UModelIndex & index) const;
    bool isPaddingBehindBinary(const TreeModel & model, const UModelIndex & index) const;
    bool isPaddingBehindFit(const TreeModel & model, const UModelIndex & index) const;
    bool canHoldRoom(const TreeModel & model, const UModelIndex & index) const;
    bool isRoom(const TreeModel & model, const UModelIndex & index) const;
    void addContent(const TreeModel & model, const UModelIndex & parent, const bool withRoom,
                    std::vector<UModelIndex> & items) const;
    void markHolders(const UModelIndex & index);
    void markFits(const UModelIndex & index);
    void addDifference(const UModelIndex & oldItem, const UModelIndex & newItem, const UString & text);
    void addInsertions(const UModelIndex & index, const UINT8 place, std::vector<ExpectedItem> & items) const;
    bool isAtListedPlace(const UModelIndex & fit, const ItemInsertion & insertion);
    void addNewEntries(const UModelIndex & entry, const UModelIndex & update, const UINT8 place,
                       std::vector<ExpectedItem> & items);
    void addExpectedEntries(const UModelIndex & fit, std::vector<ExpectedItem> & items);
    void addExpected(const UModelIndex & parent, std::vector<ExpectedItem> & items);
    void followEmptyPlaces(std::vector<ExpectedItem> & expected, const std::vector<UModelIndex> & found);
    UByteArray guidOf(const ExpectedItem & item) const;
    static bool isIntoParent(const ExpectedItem & item);
    size_t takeCounterpart(const std::vector<ExpectedItem> & expected, const UModelIndex & newItem,
                           std::vector<size_t> & same) const;
    void placeInto(const UModelIndex & oldParent, const std::vector<UModelIndex> & found,
                   std::vector<ExpectedItem> & expected) const;
    void markLoose(std::vector<ExpectedItem> & items) const;
    UByteArray bytesFor(const ExpectedItem & item, UINT32 & firstBytes) const;
    void addItemsBetween(const UINT32 start, const UINT32 end, const UModelIndex & around,
                         const UModelIndex & parent, std::vector<UModelIndex> & items) const;
    void compareRange(const std::vector<ExpectedItem> & run, const UModelIndex & oldParent,
                      const UModelIndex & newParent, std::vector<UModelIndex> & found, INT64 & moved);
    void takeLoose(const UModelIndex & oldParent, const UModelIndex & newParent,
                   std::vector<ExpectedItem> & expected, std::vector<UModelIndex> & found);
    bool holdsBytes(const UModelIndex & newItem, const UByteArray & bytes, const bool isBody) const;
    bool isOfKind(const ExpectedItem & item, const UModelIndex & newItem) const;
    UINT8 subtypeNow(const UModelIndex & oldItem) const;
    UString nameNow(const UModelIndex & oldItem) const;
    bool givesHeaderRoom(const UModelIndex & oldItem) const;
    void compareFillers(const UModelIndex & oldItem, const UModelIndex & newItem);
    UByteArray newBodyOf(const ExpectedItem & item, const UModelIndex & newItem) const;
    void compareNewItem(const ExpectedItem & item, const UModelIndex & newItem);
    bool hasBody(const UModelIndex & oldItem, const UModelIndex & newItem, const UByteArray & expected);
    UByteArray newAmiRange(const UModelIndex & oldItem, const UINT32 offset) const;
    UByteArray withNewHashes(const UModelIndex & oldItem, const UModelIndex & newItem) const;
    bool isCalculated(const UModelIndex & oldPart, const UModelIndex & newPart, UINT32 & place,
                      UINT32 & size) const;
    UByteArray withCalculatedParts(const UModelIndex & oldItem, const UModelIndex & newItem,
                                   const UByteArray & bytes) const;
    bool hasSameDataBesideRoom(const UModelIndex & oldItem, const UModelIndex & newItem) const;
    void compareLeaves(const UModelIndex & oldItem, const UModelIndex & newItem);
    void compareItems(const UModelIndex & oldItem, const UModelIndex & newItem);
    std::string keyOf(const ExpectedItem & item) const;
    std::vector<size_t> followOrder(std::vector<ExpectedItem> & expected, std::vector<UModelIndex> & found) const;
    UString nameOfCbfsFile(const ExpectedItem & item) const;
    void pairCbfsFiles(std::vector<ExpectedItem> & expected, std::vector<UModelIndex> & found);
    void compareMovedCbfsFiles();
    void compareNewEntry(const ExpectedItem & item, const UModelIndex & newItem);
    void compareExpected(const ExpectedItem & item, const UModelIndex & newItem);
    bool isBesideNeighbour(const std::vector<ExpectedItem> & expected, const std::vector<size_t> & places,
                           const size_t number);
    bool hasAllowedOrder(const std::vector<ExpectedItem> & expected, const std::vector<UModelIndex> & found,
                         const std::vector<size_t> & places, const OtherOrder & order);
    void compareStartOrders(const UModelIndex & oldVolume, const UModelIndex & newVolume,
                            const std::vector<ExpectedItem> & expected, const std::vector<UModelIndex> & found,
                            const std::vector<size_t> & places);
    void compareChildren(const UModelIndex & oldParent, const UModelIndex & newParent);
    void comparePlaces(const UModelIndex & index);
    bool isOtherData(const UModelIndex & update) const;
    bool findNewTarget(const UModelIndex & oldItem, const UModelIndex & newItem, const ReferenceTarget & oldTarget,
                       ReferenceTarget & newTarget) const;
    bool isNewUpdateAt(const ReferenceTarget & target) const;
    void compareFitEntries(const UModelIndex & newItem);
    void compareNewFitEntries();
};

#endif // TREECOMPARISON_H
