/* uefi_volume.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 UEFI firmware volumes, which hold the files of the firmware.
 */

#ifndef UEFI_VOLUME_H
#define UEFI_VOLUME_H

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

// The versions of the file system, which the GUID of a volume names. Files and sections of version 3 can be
// larger than 16 MB and then keep their size in an extended field behind the header
#define FFS_VERSION_2 2
#define FFS_VERSION_3 3
// A volume without an alignment field is taken as aligned to 64 KB
#define VOLUME_DEFAULT_ALIGNMENT 0x10000
// Some firmware keeps an Apple CRC32 of the body and the used space of the volume in its zero vector
#define VOLUME_ZERO_VECTOR_APPLE_CRC32_OFFSET 8
#define VOLUME_ZERO_VECTOR_USED_SPACE_OFFSET  12

namespace VolumeMessages {
enum VolumeMessage {
    CutShortByFreeSpace = MessageFormats::Volume + 1,
    OverlapsNextVolume = MessageFormats::Volume + 2,
    SizeDiffersFromBlockMap = MessageFormats::Volume + 3,
    SmallerThanHeader = MessageFormats::Volume + 4,
    HeaderTooBig = MessageFormats::Volume + 5,
    ExtendedHeaderTooBig = MessageFormats::Volume + 6,
    HeaderLengthTooSmall = MessageFormats::Volume + 7,
    HeaderLengthOdd = MessageFormats::Volume + 8,
    FileSystemUnknown = MessageFormats::Volume + 9,
    HeaderChecksumInvalid = MessageFormats::Volume + 10,
    AlignmentWithoutCapability = MessageFormats::Volume + 11,
    Unaligned = MessageFormats::Volume + 12,
    RevisionUnknown = MessageFormats::Volume + 13,
    NonUefiDataInFreeSpace = MessageFormats::Volume + 14,
    FfsVersionUnknown = MessageFormats::Volume + 15,
    EntrySizeInvalid = MessageFormats::Volume + 16,
    SignatureInvalid = MessageFormats::Volume + 17,
};
}

bool volumeFacts(ParserContext & context, const UModelIndex & index, VOLUME_RECORD & facts);
// The size of an encrypted volume in the body of a file, or 0 when there is none. The signature behind the data is
// two numbers, each with a type, a size and at most 33 bytes, in a sequence that has a type and a size too
UINT32 encryptedDataSize(const ByteReader & reader, const UINT64 offset);
void addVolumeSignatureRecord(ParserContext & context, const UModelIndex & index, const VolumeEntries & entries,
                              const UINT32 signedOffset, const UINT32 volumeSize);
USTATUS parseVolumeHeader(ParserContext & context, const UByteArray & volume, const UINT32 localOffset,
                          const UModelIndex & parent, UModelIndex & index);
USTATUS parseVolumeNonUefiData(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                               const UModelIndex & index);
USTATUS parseVolumeBody(ParserContext & context, const UModelIndex & index, const bool probe = false);

#endif // UEFI_VOLUME_H
