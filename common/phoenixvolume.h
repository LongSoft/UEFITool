/* phoenixvolume.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Phoenix SecureCore firmware from before its move to FFS volumes. The flash consists of ranges, which a file in one
 of them lists, and the ranges with files hold them without a volume header.
 */

#ifndef PHOENIXVOLUME_H
#define PHOENIXVOLUME_H

#include <vector>

#include "basetypes.h"
#include "bytereader.h"
#include "ffs.h"
#include "treemodel.h"
#include "ubytearray.h"
#include "ustring.h"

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
    UINT16 Revision;
    UINT16 HeaderSize;
    UINT32 Size; // Of the header and the entries
} PHOENIX_DIRECTORY_HEADER;

typedef struct PHOENIX_DIRECTORY_ENTRY_ {
    EFI_GUID Guid;
    UINT32 Address;
    UINT32 Size;
} PHOENIX_DIRECTORY_ENTRY;

// A section that names the file with the code of a module, which runs from the flash
typedef struct PHOENIX_CODE_REFERENCE_SECTION_ {
    EFI_GUID File;
    UINT32 Address;
    UINT16 Unknown;
} PHOENIX_CODE_REFERENCE_SECTION;

// A range with variables starts with the vendor GUIDs of them all, behind the 16-bit size of that list with the
// size field. Their 16-bit number follows, then the variables, and one byte that makes the range add up to 0
typedef struct PHOENIX_VARIABLE_HEADER_ {
    UINT16 Size;      // Of the variable with this header
    UINT8 Unknown;    // 1
    UINT8 DataOffset; // In the variable. Its name, in UCS-2 with a final zero, is in front of the data
    UINT8 Guid;       // Number of the vendor GUID in the list, from 1
    UINT32 Attributes;
    UINT8 Checksum; // Makes the variable add up to 0
} PHOENIX_VARIABLE_HEADER;

// A range with named blocks of data starts with their directory
#define PHOENIX_BLOCKS_SIGNATURE 0x4950414E // NAPI
typedef struct PHOENIX_BLOCKS_HEADER_ {
    UINT32 Signature;
    UINT16 Size;    // Of the header and the entries
    UINT8 Checksum; // Makes them add up to 0
} PHOENIX_BLOCKS_HEADER;

typedef struct PHOENIX_BLOCK_ENTRY_ {
    char Name[4];
    UINT16 Offset; // In the range
    UINT16 Size;
} PHOENIX_BLOCK_ENTRY;

// Restore previous packing rules
#pragma pack(pop)

// The end of the flash is looked for at every erase block, and the files are walked for each of them. The chipset
// maps at most 16 MB of flash below 4 GB, which bounds that search too
#define PHOENIX_FLASH_BLOCK_SIZE 0x10000
#define MAX_PHOENIX_FLASH_SIZE   0x1000000
#define MAX_PHOENIX_NAMES        16
#define MAX_PHOENIX_RANGES       64

enum PhoenixRangeContents {
    PhoenixFiles,
    PhoenixVariables,
    PhoenixBlocks,
    PhoenixOtherData,
};

// A range of the flash
struct PHOENIX_RANGE {
    UINT8 contents;
    UINT32 offset;
    UINT32 size;
    UINT32 address;
    EFI_GUID guid;
};

// Reads the header of a file that ends before the given place, with a right checksum
bool readPhoenixFileHeader(const ByteReader & reader, const UINT32 offset, const UINT32 end,
                           PHOENIX_FILE_HEADER & header);

// The ranges in data at the given offset in the image, none when no directory in the data fits it
std::vector<PHOENIX_RANGE> findPhoenixRanges(const UByteArray & data, const UINT32 imageOffset);

// The name of a file, empty when it has a GUID. Some names have no FFh byte, but zeros behind them
UString phoenixFileName(const EFI_GUID & name);

// Whether an item is a file of such firmware, whose sections follow rules of their own
bool isPhoenixFile(const TreeModel* model, const UModelIndex & index);

#endif // PHOENIXVOLUME_H
