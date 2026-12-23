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

// Every item that the changes don't touch has to be there after a build, in the same order and with the same
// bytes. Free space, empty pad files and the room next to microcode updates are the builder's to arrange, and code
// can be linked for a new place. The entries of a FIT have to lead to the updates that they led to. A vendor hash
// can have another value where the parser found it right before, and finds it right again
class TreeComparison {
public:
    TreeComparison(const TreeModel & before, const TreeModel & after, const ItemChanges & itemChanges);

    // Goes through both trees. It stops after a number of differences, as those behind the first few say
    // nothing new
    std::vector<TreeDifference> find();

    // What became of a replaced or inserted item, by its number in the changes. Invalid if it isn't there, or
    // if it is an empty pad file. It is known once the trees were compared, as is the next one
    UModelIndex replaced(const size_t number) const;
    UModelIndex inserted(const size_t number) const;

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
    std::vector<UModelIndex> newReplaced;
    std::vector<UModelIndex> newInserted;
    std::set<const void*> microcodeHolders;      // Of both trees, the items with updates in them
    std::map<const void*, UModelIndex> oldItems; // By the item of the new tree
    std::set<const void*> looseItems;            // Of the old tree, compared by their bytes alone
    std::set<const void*> sameItems;             // Of the new tree, with all in them
    std::set<UINT32> oldRightHashes;             // Of each tree, the groups of the right hashes and signatures
    std::set<UINT32> newRightHashes;

    void collectSplitRests(const UModelIndex & index);
    void collectMicrocodeHolders(const TreeModel & model, const UModelIndex & index);
    bool isPaddingBesideMicrocode(const TreeModel & model, const UModelIndex & index) const;
    bool isRoom(const TreeModel & model, const UModelIndex & index) const;
    void addContent(const TreeModel & model, const UModelIndex & parent, const bool withRoom,
                    std::vector<UModelIndex> & items) const;
    void markHolders(const UModelIndex & index);
    void addDifference(const UModelIndex & oldItem, const UModelIndex & newItem, const UString & text);
    void addInsertions(const UModelIndex & index, const UINT8 place, std::vector<ExpectedItem> & items) const;
    void addExpected(const UModelIndex & parent, std::vector<ExpectedItem> & items) const;
    UByteArray guidOf(const ExpectedItem & item) const;
    void placeInto(const UModelIndex & oldParent, const std::vector<UModelIndex> & found,
                   std::vector<ExpectedItem> & expected) const;
    void markLoose(std::vector<ExpectedItem> & items) const;
    UByteArray bytesFor(const ExpectedItem & item, UINT32 & firstBytes) const;
    void compareRange(const std::vector<ExpectedItem> & run, const UModelIndex & oldParent,
                      const UModelIndex & newParent, std::vector<UModelIndex> & found);
    void takeLoose(const UModelIndex & oldParent, const UModelIndex & newParent,
                   std::vector<ExpectedItem> & expected, std::vector<UModelIndex> & found);
    bool holdsBytes(const UModelIndex & newItem, const UByteArray & bytes, const bool isBody) const;
    bool isOfKind(const ExpectedItem & item, const UModelIndex & newItem) const;
    UByteArray newBodyOf(const ExpectedItem & item, const UModelIndex & newItem) const;
    void compareNewItem(const ExpectedItem & item, const UModelIndex & newItem);
    bool hasBody(const UModelIndex & oldItem, const UModelIndex & newItem, const UByteArray & expected);
    UByteArray withNewHashes(const UModelIndex & oldItem, const UModelIndex & newItem) const;
    bool isCalculated(const UModelIndex & oldPart, const UModelIndex & newPart, UINT32 & place,
                      UINT32 & size) const;
    UByteArray withCalculatedParts(const UModelIndex & oldItem, const UModelIndex & newItem,
                                   const UByteArray & bytes) const;
    bool hasSameDataBehindRoom(const UModelIndex & oldItem, const UModelIndex & newItem) const;
    void compareLeaves(const UModelIndex & oldItem, const UModelIndex & newItem);
    void compareItems(const UModelIndex & oldItem, const UModelIndex & newItem);
    void compareChildren(const UModelIndex & oldParent, const UModelIndex & newParent);
    void comparePlaces(const UModelIndex & index);
    bool isOtherData(const UModelIndex & update) const;
    bool findNewTarget(const UModelIndex & oldItem, const UModelIndex & newItem, const ReferenceTarget & oldTarget,
                       ReferenceTarget & newTarget) const;
    void compareFitEntries(const UModelIndex & newItem);
};

#endif // TREECOMPARISON_H
