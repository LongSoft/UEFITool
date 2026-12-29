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

#include <cstddef>
#include <cstdint>
#include <vector>

#include "../basetypes.h"
#include "../ubytearray.h"
#include "../ustring.h"

#define LARGEST_LZMA_WINDOW 0x1000000 // 16 MB. No vendor uses a larger one

static const size_t ALL_ATTEMPTS = SIZE_MAX;

// How to pack, where more than one way is possible
struct PackingChoice {
    bool hasLargestWindow; // Only for LZMA with and without the filter for x86 code
    size_t attempt;        // The only settings to pack LZMA with, by PackedData::bestAttempt, or ALL_ATTEMPTS
    bool isSizeStated; // In front of a stream, which can be shorter than the old one then, if the format allows it
    UINT8 mostLiteralBits; // Of both kinds, that the unpacker of LZMA has memory for, if the old stream has fewer
    PackingChoice() : hasLargestWindow(false), attempt(ALL_ATTEMPTS), isSizeStated(false), mostLiteralBits(0) { }
};

// A stream that was made on the way, for the log of a build
struct PackingAttempt {
    UString settings;
    UINT32 size;
    UINT32 room;   // Of the old stream
    UINT64 memory; // That its unpacker asks for, 0 when nobody counts it
};

// Data in the place of a stream that had other data
struct PackedData {
    UByteArray bytes; // As long as the old stream or longer if no size is stated, empty when there is no stream
    UINT32 missing;   // How much longer it is
    UINT64 memory; // What the section has to state for the unpacker of Brotli now, 0 when that is enough already
    std::vector<PackingAttempt> attempts; // In the order they were made
    UString problem;                      // Why there are no bytes
    size_t bestAttempt;                   // The settings that made an LZMA stream
    UINT32 window;                        // Of an LZMA stream, 0 for others
};

// Whether there is a packer for a compression, one of COMPRESSION_ALGORITHM_*
bool canPack(const UINT8 algorithm);

// Packs data the way an old stream was packed. Less packed data is filled up, so that nothing behind the stream
// has to move. GZip and Zlib streams get empty blocks, as firmware can read the size of the data from the end of a
// GZip one. The others get zeros behind their end, where all unpackers but that of Zstandard stop. The result is
// unpacked again, as a stream that gives other data would be worse than none.
// Brotli sections state how much memory their unpacker gets, and a stream that gets along with it goes first.
// Without that size it is as much as the old one needed
PackedData packLike(const UByteArray & data, const UINT8 algorithm, const UByteArray & oldStream,
                    const UINT64 statedMemory = 0, const PackingChoice & choice = PackingChoice());

// How much memory the unpacker of a new Brotli stream may need without another number in the header of its
// section: what the section states, less a reserve, or what the old stream needed if that is more. Returns false
// when the old stream can't be unpacked
bool brotliMemoryLimit(const UByteArray & oldStream, const UINT64 statedMemory, UINT64 & limit);
// What the section has to state for a stream that needs so much, or 0 when what it states is enough
UINT64 brotliMemoryToState(const UINT64 needed, const UINT64 limit);

// Whether an LZMA stream has a window that is smaller than its data, and than the largest one. The unpacker of
// EDK2 looks for matches in the data it has written, so it doesn't matter there. Others can need memory for it
bool canWidenWindow(const UINT8 algorithm, const UByteArray & stream, const UINT32 dataSize);

// How many bits an LZMA stream uses as the context of a literal, of both kinds together (lc + lp). They tell how
// much memory its unpacker needs. Returns 0 if there is no header
UINT8 lzmaLiteralBits(const UByteArray & stream);

// How many bytes other LZMA settings than those for most data gain at most
UINT32 largestGain(const UINT32 streamSize);

#endif // PACKING_H
