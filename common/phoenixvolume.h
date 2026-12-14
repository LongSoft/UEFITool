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

// Restore previous packing rules
#pragma pack(pop)

// The end of the flash is looked for at every erase block, and the files are walked for each of them. The chipset
// maps at most 16 MB of flash below 4 GB, which bounds that search too
#define PHOENIX_FLASH_BLOCK_SIZE 0x10000
#define MAX_PHOENIX_FLASH_SIZE   0x1000000
#define MAX_PHOENIX_NAMES        16
#define MAX_PHOENIX_RANGES       64

// A range with files
struct PHOENIX_VOLUME {
    UINT32 offset;
    UINT32 size;
    UINT32 address;
    EFI_GUID guid;
};

// Reads the header of a file that ends before the given place, with a right checksum
bool readPhoenixFileHeader(const ByteReader & reader, const UINT32 offset, const UINT32 end,
                           PHOENIX_FILE_HEADER & header);

// The ranges with files in data at the given offset in the image, none when no directory in the data fits it
std::vector<PHOENIX_VOLUME> findPhoenixVolumes(const UByteArray & data, const UINT32 imageOffset);

// The name of a file, empty when it has a GUID. Some names have no FFh byte, but zeros behind them
UString phoenixFileName(const EFI_GUID & name);

// Whether an item is a file of such firmware, whose sections follow rules of their own
bool isPhoenixFile(const TreeModel* model, const UModelIndex & index);

#endif // PHOENIXVOLUME_H
