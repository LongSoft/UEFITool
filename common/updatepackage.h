/* updatepackage.h

 Copyright (c) 2027, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Vendors' update packages, which hold the firmware in parts instead of as an image.
 */

#ifndef UPDATEPACKAGE_H
#define UPDATEPACKAGE_H

#include "basetypes.h"
#include "treemodel.h"
#include "ubytearray.h"

struct ParserContext;

// Whether the item is a whole update package. What lies in one has no place in the flash yet, so no check of the
// image as a whole makes sense for it
bool isUpdatePackage(const TreeModel & model, const UModelIndex & index);

// Parses the opened file as an update package of any format. Returns an error and adds no item if it is none
USTATUS parseUpdatePackage(ParserContext & context, const UByteArray & file, UModelIndex & index);

// Where a byte of an item goes in the flash, or in the BIOS region, for an item in the joined data of a part of a
// package. Returns false for other items, for data that is packed inside of the part, and if no place is known
bool placeInPackage(const TreeModel & model, const UModelIndex & item, const UINT32 offset, UINT64 & place);

#endif // UPDATEPACKAGE_H
