/* patternfinder.h

Copyright (c) 2015, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#ifndef PATTERNFINDER_H
#define PATTERNFINDER_H

#include <map>
#include <utility>
#include <vector>

#include "../common/basetypes.h"
#include "../common/treemodel.h"
#include "../common/ustring.h"
#include "searchpattern.h"

// Finds the items of a tree that hold a pattern: the innermost ones, so not a file whose section holds it, but the
// section. An item holds what FfsDumper finds in it, which includes a match that begins in one of its children and
// ends in the next
class PatternFinder {
public:
    // The headers of volumes, files, sections and what holds volumes, all other data, or both. What an image is
    // searched for doesn't move from one to the other when the parser learns to split more of its data into items
    enum Scope { Header, Body, All };

    // What one line of the results names
    struct Found {
        UModelIndex file;               // Not valid for items outside of files
        UModelIndex section;            // Not valid if the line names none
        std::vector<UModelIndex> items; // The items that hold the pattern
    };

    explicit PatternFinder(const TreeModel* treeModel) : model(treeModel), withSections(false) { }

    // With sections, each result has the innermost section around the pattern, and otherwise only a freeform
    // section, which has a GUID of its own. The results are in the order they were found in, the items in an item
    // before it
    void find(const SearchPattern & pattern, const Scope scope, const bool sections);
    const std::vector<Found> & results() const { return found; }
    // The lines of the results, each with a file GUID and what the search gave for the section
    UString lines() const;
    // What the results name: the sections, or the files without one, or the items that are in no file
    std::vector<UModelIndex> namedItems() const;

private:
    void findIn(const UModelIndex & index, const SearchPattern & pattern, const Scope scope);
    bool isInOwnData(const UModelIndex & index, const BytePattern & pattern, const Scope scope) const;
    bool isBetweenChildren(const UModelIndex & index, const UByteArray & data, const BytePattern & pattern) const;
    void add(const UModelIndex & index);

    const TreeModel* model;
    bool withSections;
    std::vector<Found> found;
    std::map<std::pair<UModelIndex, UModelIndex>, size_t> places; // Of a file and a section in the results
};

#endif // PATTERNFINDER_H
