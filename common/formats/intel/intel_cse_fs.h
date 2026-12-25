/* intel_cse_fs.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The file system of Intel's CSE firmware, in the MFS partition.
 */

#ifndef INTEL_CSE_FS_H
#define INTEL_CSE_FS_H

#include "../../basetypes.h"
#include "../../messages.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

struct ParserContext;

// The messages about the file system
namespace CseFsMessages {
enum CseFsMessage {
    ChunksDamaged = MessageFormats::CseFs + 1,
    FilesDamaged = MessageFormats::CseFs + 2,
    PageHeadersDamaged = MessageFormats::CseFs + 3,
};
}

// Make sure we use right packing rules
#pragma pack(push, 1)

// A page is the unit the firmware erases. One of them is always blank
typedef struct CSE_FS_PAGE_HEADER_ {
    LE_UINT32 Signature;
    LE_UINT32 SequenceNumber; // Of two pages with the same chunk, the newer one has the higher number
    LE_UINT32 EraseCount;
    LE_UINT16 NextErasePage;
    LE_UINT16 FirstChunk; // 0 in a system page
    UINT8 Checksum;       // CRC-8 of the fields before it
    UINT8 Reserved;
} CSE_FS_PAGE_HEADER;
#define CSE_FS_PAGE_SIGNATURE 0xAA557887U
#define CSE_FS_PAGE_SIZE      0x2000U

// All data stand in chunks with a CRC-16 of their data and number
#define CSE_FS_CHUNK_SIZE 64
typedef struct CSE_FS_CHUNK_ {
    UINT8 Data[CSE_FS_CHUNK_SIZE];
    LE_UINT16 Checksum;
} CSE_FS_CHUNK;

// Behind its header, a system page has a list with the number of each of its chunks,
// and a data page a byte for each
#define CSE_FS_SYSTEM_CHUNKS     120
#define CSE_FS_SYSTEM_LIST_SIZE  ((CSE_FS_SYSTEM_CHUNKS + 1) * sizeof(UINT16))
#define CSE_FS_SYSTEM_LIST_END   0x7FFF
#define CSE_FS_SYSTEM_LIST_BLANK 0xFFFF
#define CSE_FS_DATA_CHUNKS       122
#define CSE_FS_DATA_CHUNK_USED   0

// The system chunks, one after the other, begin with this header. A table follows it with an entry for each file,
// and then one for each data chunk
typedef struct CSE_FS_VOLUME_HEADER_ {
    LE_UINT32 Signature;
    LE_UINT32 Version;
    LE_UINT32 Size; // Of the data of all chunks
    LE_UINT16 FileCount;
} CSE_FS_VOLUME_HEADER;
#define CSE_FS_VOLUME_SIGNATURE 0x724F6201U

// An entry is the number of the next entry, or in the last chunk of a file the number of its bytes
#define CSE_FS_ENTRY_UNUSED 0xFFFF
#define CSE_FS_ENTRY_EMPTY  0xFFFE

// The default and the vendor files are lists of files. A list begins with the number of its records and the
// records, all of one of these kinds. The data of the files follow in the same order
typedef struct CSE_FS_NAMED_RECORD_ {
    CHAR8 Name[12]; // Filled up with zeros
    LE_UINT16 Reserved;
    LE_UINT16 Mode;
    LE_UINT16 Options;
    LE_UINT16 Size;
    LE_UINT16 Owner;
    LE_UINT16 Group;
    LE_UINT32 Offset; // From the start of the list
} CSE_FS_NAMED_RECORD;

typedef struct CSE_FS_NUMBERED_RECORD_ {
    LE_UINT32 Number;
    LE_UINT32 Offset; // From the start of the list
    LE_UINT16 Size;
    LE_UINT16 Options;
} CSE_FS_NUMBERED_RECORD;

// The records behind the one of a folder are in it, up to a folder with this name
#define CSE_FS_FOLDER_MODE 0x1000
#define CSE_FS_FOLDER_END  ".."

// Far more folders inside each other than any list known has
#define CSE_FS_MAX_FOLDERS 16

// Restore previous packing rules
#pragma pack(pop)

// The files whose content is known by their number
#define CSE_FS_DEFAULT_FILES 6
#define CSE_FS_VENDOR_FILES  7

// Adds the file system and its files to the partition, and does nothing when it doesn't hold one
void parseCseFileSystem(ParserContext & context, const UByteArray & partition, const UModelIndex & parent);

#endif // INTEL_CSE_FS_H
