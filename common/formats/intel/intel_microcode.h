/* intel_microcode.h

Copyright (c) 2022, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHWARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.
*/

#ifndef INTEL_MICROCODE_H
#define INTEL_MICROCODE_H

#include "../../basetypes.h"
#include "../../messages.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

class ByteReader;
class ItemInfo;
struct ParserContext;
struct RawAreaSearch;

namespace MicrocodeMessages {
enum MicrocodeMessage {
    ChecksumInvalid = MessageFormats::Microcode + 1,
    ExtendedHeaderUnknown = MessageFormats::Microcode + 2,
    ProcessorChecksumInvalid = MessageFormats::Microcode + 3,
};
}

// Make sure we use right packing rules
#pragma pack(push, 1)

// This structure is described in Section 9.11.1 of the Intel Software Developer manual Volume 3A Part 1
typedef struct INTEL_MICROCODE_HEADER_ {
    LE_UINT32 HeaderType; // 0x00000001 for Microcode (we do not need to support IFS yet)
    LE_UINT32 UpdateRevision;
    LE_UINT16 DateYear; // BCD
    UINT8 DateDay;      // BCD
    UINT8 DateMonth;    // BCD
    LE_UINT32 ProcessorSignature;
    // Checksum of Update Data and Header. Used to verify the integrity of the update header and data.
    // Checksum is correct when the summation of all the DWORDs (including the extended Processor Signature Table)
    // that comprise the microcode update result in 00000000H.
    LE_UINT32 Checksum;
    LE_UINT32 LoaderRevision; // 0x00000001
    LE_UINT32 PlatformIds;    // Platform Ids
    LE_UINT32 DataSize; // Specifies the size of the encrypted data in bytes, and must be a multiple of DWORDs.
    // If this value is 00000000H, then the microcode update encrypted data is 2000 bytes (or 500 DWORDs), and the
    // whole update is 2048 bytes, with TotalSize 0 too.
    // Sane values are less than 0x1000000
    LE_UINT32 TotalSize; // Specifies the total size of the microcode update in bytes.
    // It is the summation of the header size, the encrypted data size and the size of the optional extended
    // signature table.
    // This value is always a multiple of 1024 according to the spec, and the parser takes no other size.
    // Sane values are less than 0x1000000
    LE_UINT32 MetadataSize;      // Reserved in Microcode headers
    LE_UINT32 UpdateRevisionMin; // Minimum required version for OS Kernel Late Loading
    LE_UINT32 Reserved;          // Zeroes
} INTEL_MICROCODE_HEADER;

#define INTEL_MICROCODE_REAL_DATA_SIZE_ON_ZERO 2000

typedef struct INTEL_MICROCODE_EXTENDED_HEADER_ {
    LE_UINT32 EntryCount;
    LE_UINT32 Checksum; // Checksum of extended processor signature table.
                        // Used to verify the integrity of the extended processor signature table.
    // Checksum is correct when the summation of the DWORDs that comprise the extended processor signature table
    // results in 00000000H.

    UINT8 Reserved[12];
    // INTEL_MICROCODE_EXTENDED_HEADER_ENTRY Entries[EntryCount];
} INTEL_MICROCODE_EXTENDED_HEADER;

typedef struct INTEL_MICROCODE_EXTENDED_HEADER_ENTRY_ {
    LE_UINT32 ProcessorSignature;
    LE_UINT32 PlatformIds;
    // To calculate the Checksum, substitute the Primary Processor Signature entry and the Platform Ids entry with
    // the corresponding Extended Patch entry.
    // Delete the Extended Processor Signature Table entries.
    // Checksum is correct when the summation of all DWORDs that comprise the created Extended Processor Patch
    // results in 00000000H.
    LE_UINT32 Checksum;
} INTEL_MICROCODE_EXTENDED_HEADER_ENTRY;

#define INTEL_MICROCODE_HEADER_VERSION_1  0x00000001
#define INTEL_MICROCODE_LOADER_REVISION_1 0x00000001
#define INTEL_MICROCODE_SIZE_UNIT         0x400    // The size of the whole update is a multiple of it
#define INTEL_MICROCODE_MAX_SIZE          0xFFFFFF // Of the whole update, 16 MB
// BCD, as in the header. No update is older than the first year
#define INTEL_MICROCODE_FIRST_YEAR 0x1990
#define INTEL_MICROCODE_LAST_YEAR  0x2049

#pragma pack(pop)

// Reads the header of an update and checks its values. Returns the size of the update, which can still run past
// the data, or 0 if there is none at the offset
UINT32 readIntelMicrocodeHeader(const ByteReader & reader, const UINT64 offset, INTEL_MICROCODE_HEADER & header);

// Whether some bytes are one update of the size that its header states, with nothing behind it
bool isIntelMicrocodeUpdate(const UByteArray & bytes);

// Whether the checksum of such an update is right. A processor doesn't take one with a wrong checksum
bool hasRightMicrocodeChecksum(const UByteArray & update);

// The size of the update at the offset, or 0 if there is none
UINT32 intelMicrocodeSize(RawAreaSearch & search, const UINT32 offset);
// In an NVRAM volume, where one that doesn't fit is none
UINT32 intelMicrocodeSizeInVolume(RawAreaSearch & search, const UINT32 offset);
USTATUS parseIntelMicrocode(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                            const UModelIndex & parent);
// Adds the item of the update at the start of the data, or returns an error without a message if it is none
USTATUS addIntelMicrocode(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                          const UModelIndex & parent);

// Whether a volume with a file system GUID of all zeros has the layout of Apple's volumes with microcode: empty
// bytes from the header up to 100h, then an update
bool isIntelMicrocodeVolume(const UByteArray & volume, const UINT16 headerLength);
// Adds the updates of such a volume, which follow each other, and the rest behind them
void parseIntelMicrocodeVolume(ParserContext & context, const UModelIndex & volume);

// The lines of a FIT entry that leads to an update, and the size of the update
USTATUS intelMicrocodeFitInfo(const ByteReader & reader, const UINT64 offset, ItemInfo & info, UINT32 & size);

#endif // INTEL_MICROCODE_H
