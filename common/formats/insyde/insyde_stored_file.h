/* insyde_stored_file.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 A file that Insyde's firmware keeps in the flash.
 */

#ifndef INSYDE_STORED_FILE_H
#define INSYDE_STORED_FILE_H

#include "../../basetypes.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

struct ParserContext;
struct RawAreaSearch;

// Make sure we use right packing rules
#pragma pack(push, 1)

#define INSYDE_FILE_SIGNATURE     0x53524446UL // FDRS
#define INSYDE_FILE_MAX_NAME_SIZE 0x200

// The files whose content is known
#define INSYDE_BIOS_BACKUP_FILE "BackupSbb.bin"
#define INSYDE_ME_CAPSULE_FILE  "MeRecov.Cap"
#define INSYDE_ME_HASH_FILE     "MeHash.bin" // The SHA-256 of the capsule

// The name stands behind it, in UTF-16 with a zero at the end, and then the data
typedef struct INSYDE_FILE_HEADER_ {
    LE_UINT32 Signature;
    LE_UINT32 DataSize;
    LE_UINT32 NameSize; // In bytes, with the zero
    LE_UINT32 State;    // FFFFFF3Fh in known images, the meaning isn't known
} INSYDE_FILE_HEADER;

// Restore previous packing rules
#pragma pack(pop)

// The size of the file at the offset, or 0 if there is none
UINT32 insydeStoredFileSize(RawAreaSearch & search, const UINT32 offset);
USTATUS parseInsydeStoredFile(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                              const UModelIndex & parent);

// Compares the stored hashes of the ME recovery capsule with the capsule next to them
void verifyInsydeStoredFiles(ParserContext & context);

#endif // INSYDE_STORED_FILE_H
