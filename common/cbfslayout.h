/* cbfslayout.h

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#ifndef CBFSLAYOUT_H
#define CBFSLAYOUT_H

#include <cstddef>
#include <vector>

#include "basetypes.h"

const size_t NO_CBFS_PART = (size_t)-1;

// A file of a CBFS before and after a change. Its sizes are those of the header and the data, without the tail
struct CbfsPart {
    UINT32 offset; // From the start of the file system
    UINT32 oldSize;
    UINT32 size;
    bool isEmpty; // An empty file that others may use
    bool canMove;
    bool isNew; // From elsewhere, so it has no old place. These come behind all others
};

// Where a file goes, with all bytes up to the next one. A new empty file has no part
struct CbfsPlace {
    size_t part;
    UINT32 offset;
    UINT32 size;
};

struct CbfsLayout {
    std::vector<CbfsPlace> places; // One behind the other, none if a file has no room
    std::vector<size_t> moved;     // In the order of the parts
    size_t lacking;                // The part without room
    UINT32 missing;                // How many bytes the largest room is too short for it
    size_t blockedBy;              // The file behind that part, if there is one
};

// Gives files of other sizes their places in a CBFS of a size. A file stays where it is if it can, and moves into
// the smallest empty file with room for it if not. Empty files fill what is left, and all others stay
CbfsLayout layOutCbfs(const std::vector<CbfsPart> & parts, const UINT32 size);

#endif // CBFSLAYOUT_H
