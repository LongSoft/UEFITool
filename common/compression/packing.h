/* packing.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Packing data into the place of a stream it takes over from.
 */

#ifndef PACKING_H
#define PACKING_H

#include <vector>

#include "../basetypes.h"
#include "../ubytearray.h"
#include "../ustring.h"

// A stream that was made on the way, for the log of a build
struct PackingAttempt {
    UString settings;
    UINT32 size;
    UINT32 room;   // Of the old stream
    UINT64 memory; // That its unpacker asks for, 0 when nobody counts it
};

// Data in the place of a stream that had other data
struct PackedData {
    UByteArray bytes; // As long as the old stream or longer, empty when the data can't be packed
    UINT32 missing;   // How much longer it is
    UINT64 memory; // What the section has to state for the unpacker of Brotli now, 0 when that is enough already
    std::vector<PackingAttempt> attempts; // In the order they were made
    UString problem;                      // Why there are no bytes
};

// Whether there is a packer for a compression, one of COMPRESSION_ALGORITHM_*
bool canPack(const UINT8 algorithm);

// Packs data the way an old stream was packed. Less packed data is filled up, so that nothing behind the stream
// has to move. GZip and Zlib streams get empty blocks, as firmware can read the size of the data from the end of a
// GZip one. The others get zeros behind their end, where unpackers stop. The result is unpacked again, as a stream
// that gives other data would be worse than none.
// Brotli sections state how much memory their unpacker gets, and a stream that gets along with it goes first.
// Without that size it is as much as the old one needed
PackedData packLike(const UByteArray & data, const UINT8 algorithm, const UByteArray & oldStream,
                    const UINT64 statedMemory = 0);

#endif // PACKING_H
