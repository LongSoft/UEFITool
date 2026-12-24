/* deflate_tight.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Packing data as Deflate codes tighter than zlib does.
 */

#ifndef DEFLATE_TIGHT_H
#define DEFLATE_TIGHT_H

#include <vector>

#include "../basetypes.h"
#include "../ubytearray.h"
#include "cheapest_way.h"

// Data as Deflate codes that are a few percent shorter than zlib's, at the price of more time. Everything in them
// is something that zlib's have too. See deflate.md
class TightDeflate {
public:
    // Finds the bytes and matches. The window has 9 to 15 bits
    TightDeflate(const UByteArray & data, const int windowBits);
    // The codes behind so many empty blocks of 10 bits each, which make them longer. With a spare length they
    // have 3 bits more, if there is a block for it. Empty for no data, other windows, and too little memory
    UByteArray codes(const int emptyBlocksInFront = 0, const bool hasSpareLength = false) const;

private:
    UByteArray original;
    std::vector<CheapestWay::Segment> segments;
};

// The lengths of the codes that give symbols with these counts in the fewest bits, if none may be longer than the
// limit. There are always two codes at least, as in zlib's streams
std::vector<UINT8> limitedCodeLengths(const std::vector<UINT32> & counts, const UINT32 longest);

#endif // DEFLATE_TIGHT_H
