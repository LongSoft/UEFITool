/* limits.h

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#ifndef LIMITS_H
#define LIMITS_H

#include "../basetypes.h"

// How much a stream of UTEF can have at most. Readers refuse more, and writers leave the rest out
namespace UtefLimits {
enum : UINT64 {
    Number = 9007199254740991ULL, // 2^53 - 1, up to which every reader of JSON is exact
    LineSize = 0x100000,          // In bytes, without the line feed
    Lines = 1000000,              // Of a stream
    StreamSize = 0x10000000,      // In bytes, with the line feeds
    Depth = 64,                   // Of objects and lists in each other. The one of the line counts too
    Characters = 0x10000,         // Of a text
    Ranges = 32,                  // Of a place
    Rows = 128,                   // Of a path
    FileSize = 0x100000000ULL,    // Of an image, a data file or new data
    PatchesOfChange = 64,
    PatchesOfStream = 4096,
    FindSize = 0x1000, // In bytes, of one patch
    FindSizeOfStream = 0x100000,
    PatchWork = 0x1000000000ULL // Compared bytes, for all patches of a list that have to look for their place
};
}

#endif // LIMITS_H
