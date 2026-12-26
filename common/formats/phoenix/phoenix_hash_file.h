/* phoenix_hash_file.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The file with the hashes of the ranges Phoenix SecureCore firmware verifies before it runs them.
 */

#ifndef PHOENIX_HASH_FILE_H
#define PHOENIX_HASH_FILE_H

#include <vector>

#include "../../basetypes.h"
#include "../../parsercontext.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

extern const UByteArray PHOENIX_HASH_FILE_GUID; // 389CC6F2-1EA8-467B-AB8A-78E769AE2A15

// Make sure we use right packing rules
#pragma pack(push, 1)

#define PHOENIX_HASH_FILE_SIGNATURE 0x4C42544853414824ULL // $HASHTBL

typedef struct PHOENIX_HASH_FILE_HEADER_ {
    LE_UINT64 Signature;
    LE_UINT32 EntryCount;
    // The entries follow, all of one of the two structures below. Nothing in the file tells which
} PHOENIX_HASH_FILE_HEADER;

typedef struct PHOENIX_HASH_FILE_ENTRY_SHA256_ {
    UINT8 Hash[SHA256_HASH_SIZE];
    LE_UINT32 Offset; // From the start of the flash image
    LE_UINT32 Size;
} PHOENIX_HASH_FILE_ENTRY_SHA256;

typedef struct PHOENIX_HASH_FILE_ENTRY_SHA384_ {
    UINT8 Hash[SHA384_HASH_SIZE];
    LE_UINT32 Offset;
    LE_UINT32 Size;
} PHOENIX_HASH_FILE_ENTRY_SHA384;

// Restore previous packing rules
#pragma pack(pop)

// The headers of some files state only the size of the table, so that its end and the unused room behind it lie
// behind the file. Returns by how many bytes the size of the file at the offset is short
UINT32 phoenixHashFileShortBy(const UByteArray & volumeBody, const UINT32 fileOffset, const UINT32 fileSize);

// Parses a hash file, and keeps its ranges in ParserContext::protectedRanges
USTATUS parsePhoenixHashFile(ParserContext & context, const UModelIndex & file);

// Verifies the ranges of one file
void verifyPhoenixHashFile(ParserContext & context, const UModelIndex & root,
                           const std::vector<PROTECTED_RANGE> & ranges);

#endif // PHOENIX_HASH_FILE_H
