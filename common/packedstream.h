/* packedstream.h

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Where an item keeps the packed bytes of its data, and how they are packed.
 */

#ifndef PACKEDSTREAM_H
#define PACKEDSTREAM_H

#include "basetypes.h"
#include "formats/coreboot/coreboot_cbfs.h"
#include "treemodel.h"
#include "ustring.h"

struct PackedStream {
    UINT8 algorithm;       // One of COMPRESSION_ALGORITHM_*, NONE for data that isn't packed or in an unknown way
    UINT32 offset;         // Where it begins in the body
    bool isSizeStated;     // In front of it, so that nothing has to fill up its place when it gets shorter
    UINT8 mostLiteralBits; // That its unpacker has memory for, if that is known, see PackingChoice
};

PackedStream packedStreamOf(const TreeModel* model, const UModelIndex & index);

// Whether an item is a BIOS binary that AMD's PSP unpacks: a header of its own, and a Zlib stream behind it
bool isCompressedBios(const TreeModel* model, const UModelIndex & index);

// Why coreboot never unpacks a stream, although others can. Nothing if it does, or if the stream is damaged
UString cbfsStreamFault(const CbfsStream & stream);

#endif // PACKEDSTREAM_H
