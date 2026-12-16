/* uefi_file.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The files of firmware volumes.
 */

#ifndef UEFI_FILE_H
#define UEFI_FILE_H

#include "../../basetypes.h"
#include "../../messagenumbers.h"
#include "../../records.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"
#include "../../ustring.h"

struct ParserContext;
struct RawAreaItem;
struct RawAreaSearch;
struct VolumeEntries;

// The data alignment of a file takes bits 3 to 5 of its attributes
#define FFS_ATTRIB_DATA_ALIGNMENT_SHIFT 3
// The startup code of a top swap block jumps with one of these two x86 instructions
#define TOP_SWAP_STARTUP_CODE_JMP_NEAR  0xE9
#define TOP_SWAP_STARTUP_CODE_JMP_SHORT 0xEB

namespace FileMessages {
enum FileMessage {
    SizeInvalid = MessageFormats::File + 1,
    HeaderFailed = MessageFormats::File + 2,
    FilesNotAligned = MessageFormats::File + 3,
    AlignmentBytesUnexpected = MessageFormats::File + 4,
    DuplicateGuid = MessageFormats::File + 5,
    TooManyPadFileGuids = MessageFormats::File + 6,
    Unaligned = MessageFormats::File + 7,
    AlignmentAboveVolume = MessageFormats::File + 8,
    HeaderChecksumInvalid = MessageFormats::File + 9,
    DataChecksumInvalid = MessageFormats::File + 10,
    TailInvalid = MessageFormats::File + 11,
    TypeUnknown = MessageFormats::File + 12,
    TooSmallForTail = MessageFormats::File + 13,
    EmptyWithDataChecksum = MessageFormats::File + 14,
    NonUefiDataInPadFile = MessageFormats::File + 15,
};
}

UINT32 getFileSize(const UByteArray & volume, const UINT32 fileOffset, const UINT8 ffsVersion,
                   const UINT8 revision);
USTATUS parseFileHeader(ParserContext & context, const UByteArray & file, const UINT32 localOffset,
                        const UModelIndex & parent, UModelIndex & index);
USTATUS parseFile(ParserContext & context, const UByteArray & file, const UINT32 localOffset,
                  const UModelIndex & parent);
USTATUS parseFileBody(ParserContext & context, const UModelIndex & index);
USTATUS parsePadFileBody(ParserContext & context, const UModelIndex & index);

#endif // UEFI_FILE_H
