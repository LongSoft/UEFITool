/* lz4.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The unpacking of LZ4 frames.
 */

#ifndef LZ4_H
#define LZ4_H

#include "../basetypes.h"
#include "../ubytearray.h"

// Text and matches as they are, without codes for them, in blocks of a frame. See lz4.md.

// Make sure we use right packing rules
#pragma pack(push, 1)

#define LZ4_FRAME_SIGNATURE 0x184D2204UL
// Version 1, where blocks may match data of the blocks in front of them or not. The other bits stand for fields
// that no image has: checksums, the unpacked size and a dictionary
#define LZ4_FRAME_FLAGS                    0x40
#define LZ4_FRAME_FLAGS_INDEPENDENT_BLOCKS 0x60

typedef struct LZ4_FRAME_HEADER_ {
    LE_UINT32 Signature;
    UINT8 Flags;
    UINT8 MaxBlockSize; // As a code
    UINT8 Checksum;     // Of the flags and the block size
    // The blocks follow, each with its size in front. A size of 0 ends them
} LZ4_FRAME_HEADER;

#define LZ4_BLOCK_STORED 0x80000000UL // In the size of a block: its data isn't packed

#define LZ4_LENGTH_MASK 0x0F // Of the token: the upper half is the length of the text, the lower one of the match
#define LZ4_LENGTH_GOES_ON 0x0F
#define LZ4_BYTE_GOES_ON   0xFF
#define LZ4_MIN_MATCH      4 // Its length is stated without these

// Restore previous packing rules
#pragma pack(pop)

// A byte of a packed block stands for 255 unpacked ones at most
#define LZ4_MAX_RATIO 255

// The value for the checksum field of a header with these flags and this block size
UINT8 lz4HeaderChecksum(const LZ4_FRAME_HEADER & header);

// Returns false if the frame is damaged, has other flags, or unpacks to more than the given size. The checksum of
// the header doesn't count, as firmware skips it
bool lz4Decompress(const UByteArray & frame, const UINT32 maxSize, UByteArray & unpacked);

// The least memory in which a frame that lies at its end can be unpacked to its start, as coreboot does with its
// stages, without overwriting what is still to be read. Returns 0 if the frame can't be unpacked
UINT32 lz4MemoryInPlace(const UByteArray & frame);

// That is always so much more than the data take: a step of 8 bytes, the last token and the end mark
#define LZ4_LEAST_SPARE_IN_PLACE 13

#endif // LZ4_H
