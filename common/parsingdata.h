/* parsingdata.h

Copyright (c) 2015, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHWARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

Parsing data is an information needed for each level of image reconstruction
routines without the need of backward traversal

*/

#ifndef PARSINGDATA_H
#define PARSINGDATA_H

#include "basetypes.h"

// Gaps between fields are explicit reserved fields, so a parsing data blob has no indeterminate bytes,
// and the size checks at the end make sure that a new field can't bring padding back

// clang-format off
typedef struct VOLUME_PARSING_DATA_ {
    EFI_GUID extendedHeaderGuid;
    UINT32   alignment;
    UINT32   usedSpace;
    UINT32   cutSize;  // bytes the volume is missing at its end, its header states them anyway: free space,
                       // or any data in a volume the brute-force search found cut short by the end of its leaf
    BOOLEAN  hasValidUsedSpace;
    UINT8    ffsVersion;
    UINT8    emptyByte;
    UINT8    revision;
    BOOLEAN  hasExtendedHeader;
    BOOLEAN  hasAppleCrc32;
    BOOLEAN  isWeakAligned;
    UINT8    reserved;
} VOLUME_PARSING_DATA;

typedef struct FILE_PARSING_DATA_ {
    UINT8    emptyByte;
    UINT8    reserved[3];
    EFI_GUID guid;
} FILE_PARSING_DATA;

typedef struct GUIDED_SECTION_PARSING_DATA_ {
    EFI_GUID guid;
    UINT32   dictionarySize;
} GUIDED_SECTION_PARSING_DATA;

typedef struct FREEFORM_GUIDED_SECTION_PARSING_DATA_ {
    EFI_GUID guid;
} FREEFORM_GUIDED_SECTION_PARSING_DATA;

typedef struct COMPRESSED_SECTION_PARSING_DATA_ {
    UINT32 uncompressedSize;
    UINT8  compressionType;
    UINT8  algorithm;
    UINT8  reserved[2];
    UINT32 dictionarySize;
} COMPRESSED_SECTION_PARSING_DATA;

typedef struct TE_IMAGE_SECTION_PARSING_DATA_ {
    UINT32 originalImageBase;
    UINT32 adjustedImageBase;
    UINT8  imageBaseType;
    UINT8  reserved[3];
} TE_IMAGE_SECTION_PARSING_DATA;

typedef struct NVAR_ENTRY_PARSING_DATA_ {
    UINT8   emptyByte;
    BOOLEAN isValid;
    UINT8   reserved[2];
    UINT32  next;
} NVAR_ENTRY_PARSING_DATA;
// clang-format on

static_assert(sizeof(VOLUME_PARSING_DATA) == 36, "VOLUME_PARSING_DATA must not have padding");
static_assert(sizeof(FILE_PARSING_DATA) == 20, "FILE_PARSING_DATA must not have padding");
static_assert(sizeof(GUIDED_SECTION_PARSING_DATA) == 20, "GUIDED_SECTION_PARSING_DATA must not have padding");
static_assert(sizeof(FREEFORM_GUIDED_SECTION_PARSING_DATA) == 16,
              "FREEFORM_GUIDED_SECTION_PARSING_DATA must not have padding");
static_assert(sizeof(COMPRESSED_SECTION_PARSING_DATA) == 12,
              "COMPRESSED_SECTION_PARSING_DATA must not have padding");
static_assert(sizeof(TE_IMAGE_SECTION_PARSING_DATA) == 12, "TE_IMAGE_SECTION_PARSING_DATA must not have padding");
static_assert(sizeof(NVAR_ENTRY_PARSING_DATA) == 8, "NVAR_ENTRY_PARSING_DATA must not have padding");

#endif // PARSINGDATA_H
