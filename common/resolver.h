/* resolver.h

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#ifndef RESOLVER_H
#define RESOLVER_H

#include "basetypes.h"
#include "records.h"
#include "treemodel.h"

// Where a reference leads: the deepest item holding its target, outside decompressed data, and the target's
// offset in that item's bytes (header, body and tail)
struct ReferenceTarget {
    UModelIndex item;
    UINT32 offset;
};

// Turns a physical address into the item that holds it, through the address mapping of the item the walk up
// from 'from' meets first. False when the walk meets decompressed data first, which has no address, when no
// item has a mapping, for an address outside the mapped space below 4 GB, or when no item there holds it
bool resolvePhysicalAddress(const TreeModel* model, const UModelIndex & from, const UINT64 address,
                            ReferenceTarget & target);

// Turns an address the PSP reads the flash at into the item that holds it, in the AMD image or bank the walk up
// from 'from' meets first, masked to its ROM size as the parser maps directory pointers. False when the walk
// meets decompressed data first or no AMD image, or when the address falls outside the image
bool resolveAmdPhysicalAddress(const TreeModel* model, const UModelIndex & from, const UINT64 address,
                               ReferenceTarget & target);

// Turns an address into the item that holds it, as if the BIOS region the walk up from 'from' meets first ended at
// 4 GB. False when the walk meets decompressed data first or no BIOS region, or for an address outside of it
bool resolveBiosRegionAddress(const TreeModel* model, const UModelIndex & from, const UINT64 address,
                              ReferenceTarget & target);

// Where an address leads once a top swap has exchanged the two blocks of this size below 4 GB. The same again
// gives the address back, and a size of 0 stands for no swap
UINT64 swappedAddress(const UINT64 address, const UINT32 blockSize);

// Resolves a reference field of the source item by its encoding; false for an encoding it doesn't know
bool resolveReference(const TreeModel* model, const UModelIndex & source, const REFERENCE_RECORD & reference,
                      ReferenceTarget & target);

// What the field of a reference by physical address has to hold once its target has moved by a distance, which
// counts modulo 4 GB
UINT64 valueForMoved(const REFERENCE_RECORD & reference, const UINT32 distance);

// An item that another one points at, with the text that names it in a menu: what the reference is for, the item
// and the file it lies in
struct ReferencedItem {
    UModelIndex item;
    UString text;
};

// The items the references of an item lead to, without those that lead nowhere. A link in an NVAR store leads to
// the last entry of its chain, which has the data
std::vector<ReferencedItem> referencedItems(const TreeModel* model, const UModelIndex & source);

#endif // RESOLVER_H
