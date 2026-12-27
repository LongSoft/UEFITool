/* integritychecks.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 What the checks of protected ranges share. Such a range is a part of the image whose hash is stored elsewhere in
 it, by firmware that verifies itself. Boot Guard and several vendors have tables of them.
 */

#ifndef INTEGRITYCHECKS_H
#define INTEGRITYCHECKS_H

#include <vector>

#include "basetypes.h"
#include "treemodel.h"

// A hash or signature of the image with its result. The item is the one that holds it
struct IntegrityCheck {
    UModelIndex item;
    UINT8 mechanism;
    UINT16 algorithm;
    UINT8 result;
    UINT32 rangeCount; // 0 when the bytes it covers aren't known, or aren't in the image as they are
    UINT32 offset;     // Of the first range, from the start of the image
    UINT64 size;       // Of all ranges
};

// All checks of the tree, in the order of their items
std::vector<IntegrityCheck> integrityChecks(const TreeModel* model);

#endif // INTEGRITYCHECKS_H
