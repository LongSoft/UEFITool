/* phoenix_volume.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Phoenix SecureCore firmware from before its move to FFS volumes.
 */

#ifndef PHOENIX_VOLUME_H
#define PHOENIX_VOLUME_H

#include "../../basetypes.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

struct ParserContext;

// Make sure we use right packing rules
#pragma pack(push, 1)

// The fields of an FFS file header in another order. Files follow each other without alignment, with FFh bytes
// between them where the data of the next file needs one
#define PHOENIX_FILE_STATE 0xF8
typedef struct PHOENIX_FILE_HEADER_ {
    UINT8 State;
    UINT8 Attributes;
    UINT8 HeaderChecksum; // Makes the header without its state and data checksum add up to 0
    UINT8 DataChecksum;   // Makes the data add up to 0
    UINT8 Size[3];
    UINT8 Type;
    EFI_GUID Name; // A GUID, or a name with an FFh byte in the middle
} PHOENIX_FILE_HEADER;

// The contents of the file "volumedir.bin2": a list of the ranges of the flash, which ends at 4 GB
#define PHOENIX_DIRECTORY_REVISION 1
typedef struct PHOENIX_DIRECTORY_HEADER_ {
    LE_UINT16 Revision;
    LE_UINT16 HeaderSize;
    LE_UINT32 Size; // Of the header and the entries
} PHOENIX_DIRECTORY_HEADER;

typedef struct PHOENIX_DIRECTORY_ENTRY_ {
    EFI_GUID Guid;
    LE_UINT32 Address;
    LE_UINT32 Size;
} PHOENIX_DIRECTORY_ENTRY;

// A section that names the file with the code of a module, which runs from the flash
typedef struct PHOENIX_CODE_REFERENCE_SECTION_ {
    EFI_GUID File;
    LE_UINT32 Address;
    LE_UINT16 Unknown;
} PHOENIX_CODE_REFERENCE_SECTION;

// A range with variables starts with the vendor GUIDs of them all, behind the 16-bit size of that list with the
// size field. Their 16-bit number follows, then the variables, and one byte that makes the range add up to 0
typedef struct PHOENIX_VARIABLE_HEADER_ {
    LE_UINT16 Size;   // Of the variable with this header
    UINT8 Unknown;    // 1
    UINT8 DataOffset; // In the variable. Its name, in UCS-2 with a final zero, is in front of the data
    UINT8 Guid;       // Number of the vendor GUID in the list, from 1
    LE_UINT32 Attributes;
    UINT8 Checksum; // Makes the variable add up to 0
} PHOENIX_VARIABLE_HEADER;

// A range with named blocks of data starts with their directory
#define PHOENIX_BLOCKS_SIGNATURE 0x4950414E // NAPI
typedef struct PHOENIX_BLOCKS_HEADER_ {
    LE_UINT32 Signature;
    LE_UINT16 Size; // Of the header and the entries
    UINT8 Checksum; // Makes them add up to 0
} PHOENIX_BLOCKS_HEADER;

typedef struct PHOENIX_BLOCK_ENTRY_ {
    char Name[4];
    LE_UINT16 Offset; // In the range
    LE_UINT16 Size;
} PHOENIX_BLOCK_ENTRY;

// Restore previous packing rules
#pragma pack(pop)

// Adds the ranges of a flash with such firmware to the item that holds it. Returns false without adding anything
// when no directory in the data fits it
bool parsePhoenixFlash(ParserContext & context, const UModelIndex & index);

// Whether an item is a file of such firmware, whose sections follow rules of their own
bool isPhoenixFile(const TreeModel* model, const UModelIndex & index);

// Adds a section that names the file with the code of a module, or only tells whether it is one
USTATUS parsePhoenixCodeReference(ParserContext & context, const UByteArray & section, const UINT32 localOffset,
                                  const UModelIndex & parent, UModelIndex & index, const bool probe);

#endif // PHOENIX_VOLUME_H
