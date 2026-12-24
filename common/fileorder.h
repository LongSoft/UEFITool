/* fileorder.h

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#ifndef FILEORDER_H
#define FILEORDER_H

#include <cstddef>
#include <vector>

#include "basetypes.h"
#include "ubytearray.h"

// The orders that the files of a volume can get, so that a packer finds more in common
namespace FileOrders {
enum : UINT8 {
    Old = 0,
    ByLikeness = 1, // Each file next to the one it shares most bytes with
    BySize = 2,
    ByTypeAndSize = 3
};
}

struct OrderedFile {
    UByteArray bytes;
    UINT8 type;
    bool isMovable; // Can go anywhere behind those that aren't
    bool isJoined;  // Stays right behind the one in front of it, and goes where that goes
};

// The most files that can move for an order by likeness, which compares each with each
static const size_t MOST_FILES_TO_COMPARE = 2000;

// The numbers of the files in their new order, empty when that order isn't made for so many. Those that aren't
// movable go first and keep their order. The same files always get the same order
std::vector<size_t> orderOfFiles(const std::vector<OrderedFile> & files, const UINT8 order);

#endif // FILEORDER_H
