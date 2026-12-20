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

#include "../basetypes.h"
#include "../ubytearray.h"

// Data in the place of a stream that had other data
struct PackedData {
    UByteArray bytes; // As long as the old stream, empty when the data doesn't fit or can't be packed
    UINT32 missing;   // How many more bytes the data would need to fit, 0 when it fits or can't be packed
};

// Whether there is a packer for a compression, one of COMPRESSION_ALGORITHM_*
bool canPack(const UINT8 algorithm);

// Packs data the way an old stream was packed. Less packed data is filled up, so that nothing behind the stream
// has to move. GZip and Zlib streams get empty blocks, as firmware can read the size of the data from the end of a
// GZip one. The others get zeros behind their end, where unpackers stop. The result is unpacked again, as a stream
// that gives other data would be worse than none.
// Brotli sections state how much memory their unpacker gets, and no stream that needs more is made. Without that
// size none needs more than the old one
PackedData packLike(const UByteArray & data, const UINT8 algorithm, const UByteArray & oldStream,
                    const UINT64 statedMemory = 0);

#endif // PACKING_H
