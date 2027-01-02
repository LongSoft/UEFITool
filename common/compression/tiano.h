/* tiano.h

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#ifndef TIANO_H
#define TIANO_H

#include "../basetypes.h"
#include "../ubytearray.h"

// The compression of the UEFI specification: text and matches in Huffman codes, in blocks with codes of their own.
// EFI 1.1 and Tiano are two formats of it, told apart by COMPRESSION_ALGORITHM_EFI11 and _TIANO. Nothing in a
// stream names its format. See tiano.md.

// The header of a stream. The codes end in its last but one byte, the last one is zero.
#pragma pack(push, 1)
typedef struct TIANO_STREAM_HEADER_ {
    LE_UINT32 PackedSize; // Without this header
    LE_UINT32 UnpackedSize;
} TIANO_STREAM_HEADER;
#pragma pack(pop)

// What came out of a stream
struct TianoData {
    UINT8 algorithm;    // The format the stream turned out to have
    UByteArray data;    // What was unpacked, up to the damage if there is any
    const char* damage; // What is wrong with the stream, NULL if nothing is
    bool isAmbiguous;   // It fits the other format as well, and unpacks to other data there
};

// Unpacks a stream with its header and finds out which format it has. Very short streams can fit both formats, and
// damaged ones neither: likelyAlgorithm, the format of other streams of the same kind, decides about them.
// Returns false when nothing could be unpacked.
bool tianoDecompress(const UByteArray & stream, TianoData & result,
                     UINT8 likelyAlgorithm = COMPRESSION_ALGORITHM_UNKNOWN);

// Packs data the way EDK2's tools do, byte for byte, with the header of the stream
UByteArray tianoCompress(const UByteArray & data, UINT8 algorithm);

#endif // TIANO_H
