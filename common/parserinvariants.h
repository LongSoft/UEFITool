/* parserinvariants.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Verifies the invariants every parser must uphold for the tree it builds.
 */

#ifndef PARSERINVARIANTS_H
#define PARSERINVARIANTS_H

#include <map>
#include <vector>

#include "basetypes.h"
#include "ustring.h"
#include "ubytearray.h"
#include "treemodel.h"

// Invariants every parser must uphold, violations are reported with the rule they break:
// R1 A single root item at offset 0 and base 0 holds the whole input image, byte for byte.
// R2 The children of an item cover its body (or its uncompressed data) exactly once and in offset order,
//    each followed by its alignment bytes, and their bytes are the parent's bytes at their offsets.
// R3 The children of a compressed item are marked compressed, and a compressed item with an uncompressed
//    parent carries its uncompressed data. Only items physically present in the image have a valid base.
//    An item that holds unpacked data says how they were packed.
// R4 A byte range of the image belongs to one item only, unless one of the items contains the other.
//    R2 and R4 leave out items marked for removal and the items below them: brute-force mode keeps the
//    normal parse of a body it parses again as an image, and the image covers the body instead.
// R5 An item holds at most one record of each kind, as records are never changed: a fact recorded twice
//    means two parses disagree on it. It may have several only of these: pad file GUIDs of a volume, one per
//    GUID, copies of a volume, one per place, references, one per field, recovery paths, one per reason, root
//    certificates, one per signer, pins, integrity records and signature blocks, no two alike, and stored hashes.
// R6 Only items with fixed addresses have pins: those in the image, and in data the PSP decompresses before the
//    x86 side starts. Data decompressed later goes wherever memory is free, so nothing in it can be pinned.
// R7 A reference field lies within its item's bytes, and the reference is marked not found exactly when it
//    leads to no item, so the builder knows which references it must update.
// R8 Integrity records cover bytes of the image. One of size 0, at offset 0, is for a hash whose place isn't
//    known, and is never valid. A signature block lies in the bytes of its item, after the integrity records
//    of the signature it belongs to. A stored hash lies in the bytes of its item.
// R9 The data of a split item start with its body and go on with the bytes of the image at its second place.
struct InvariantViolation {
    UString rule;
    UModelIndex index; // invalid for R1-roots
    UString text;
};

class ParserInvariants {
public:
    explicit ParserInvariants(const TreeModel* treeModel) : model(treeModel) { }

    // Verifies the tree built from image, returns violations in tree order
    std::vector<InvariantViolation> verify(const UByteArray & image);

    // Item path as rows from the top, e.g. 0.3.1, or "-" for an invalid index
    static UString itemPath(const UModelIndex & index);

private:
    const TreeModel* model;
    std::vector<InvariantViolation> violations;
    const UByteArray* imageData = NULL;                      // Only while verify runs
    std::map<std::pair<UINT32, UINT32>, UModelIndex> ranges; // (base, size) -> first item, for R4

    void report(const UString & rule, const UModelIndex & index, const UString & text);
    void checkRoot(const UByteArray & image);
    void checkItem(const UModelIndex & index, const bool removed);
    void checkChildren(const UModelIndex & index);
};

#endif // PARSERINVARIANTS_H
