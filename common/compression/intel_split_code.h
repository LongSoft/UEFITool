/* intel_split_code.h

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#ifndef INTEL_SPLIT_CODE_H
#define INTEL_SPLIT_CODE_H

#include "../basetypes.h"
#include "../ubytearray.h"

// The container in which some Intel firmware puts a volume before packing it with LZMA. The operands of its x86
// code are in a stream of their own, because they pack better apart from it. See intel_split_code.md.

#pragma pack(push, 1)
typedef struct SPLIT_CODE_HEADER_ {
    UINT32 TotalSize;              // Of the container
    UINT32 JoinedSize;             // Of the data it stands for
    UINT32 OpcodeTableOffset : 24; // A UINT16 for each opcode says what its instruction has behind it
    UINT32 Unknown : 8;
    UINT16 DataOffset;
    UINT16 CodeTableOffset; // 0 in a container without 64-bit code
    UINT32 Code32Offset;    // The 32-bit code without its operands
    UINT32 Operands32Offset;
    UINT32 RelocationsOffset;
    UINT32 JoinedCode32Size;
    // SPLIT_CODE_PIECE Pieces[] up to the code table, or up to the data if there is none
} SPLIT_CODE_HEADER;

// The joined data is made of these pieces, which are taken from the stream of their kind. Without 64-bit code no
// piece has a kind: they are data, code, data and relocations in turn
typedef struct SPLIT_CODE_PIECE_ {
    UINT32 Size : 24;
    UINT32 Kind : 8;
} SPLIT_CODE_PIECE;

// Where the 64-bit code is
typedef struct SPLIT_CODE_TABLE_ {
    UINT32 Unknown;
    UINT32 Reserved;
    UINT32 CodeOffset;     // The code without its 32-bit operands
    UINT32 OperandsOffset; // These operands, up to the relocations
    UINT32 JoinedCodeSize;
    UINT32 Reserved2;
} SPLIT_CODE_TABLE;
#pragma pack(pop)

#define SPLIT_CODE_PIECE_BY_PLACE    0x00
#define SPLIT_CODE_PIECE_END         0x01
#define SPLIT_CODE_PIECE_DATA        0x02
#define SPLIT_CODE_PIECE_CODE        0x06
#define SPLIT_CODE_PIECE_RELOCATIONS 0x10

// The operands of relative calls, jumps and addresses are stored as the addresses they lead to, as if the code
// began here
#define SPLIT_CODE_BASE_ADDRESS 0x10000000

// Puts the data together again. Returns false if it isn't such a container, or if the pieces don't fit exactly
bool joinSplitCode(const UByteArray & container, UByteArray & joined);

#endif // INTEL_SPLIT_CODE_H
