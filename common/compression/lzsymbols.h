/* lzsymbols.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Data as single bytes and matches, the way EFI 1.1, Tiano and Deflate all pack it.
 */

#ifndef LZSYMBOLS_H
#define LZSYMBOLS_H

#include <cstddef>
#include <vector>

#include "../basetypes.h"

namespace LzSymbols {

// A symbol is a byte of the data or, from MATCH_SYMBOLS on, the length of a match
const UINT32 MATCH_SYMBOLS = 256;
const UINT32 SHORTEST_MATCH = 3;

// A symbol of a block, with the distance if it is a match: 0 for one that begins at the byte in front of it
struct Symbol {
    UINT32 symbol;
    UINT32 distance;
};

// How many bytes of the data a symbol stands for
inline UINT32 sizeOf(const Symbol & symbol)
{
    return symbol.symbol < MATCH_SYMBOLS ? 1 : symbol.symbol - MATCH_SYMBOLS + SHORTEST_MATCH;
}

// How often a block uses each symbol, and each class of distances. Those of a class have a code together
struct Usage {
    Usage(const size_t symbolCount, const size_t distanceClasses)
        : symbols(symbolCount, 0),
          distances(distanceClasses, 0)
    { }
    void add(const Usage & others)
    {
        for (size_t i = 0; i < symbols.size(); i++)
            symbols[i] += others.symbols[i];
        for (size_t i = 0; i < distances.size(); i++)
            distances[i] += others.distances[i];
    }

    std::vector<UINT32> symbols;
    std::vector<UINT32> distances;
};

} // namespace LzSymbols

#endif // LZSYMBOLS_H
