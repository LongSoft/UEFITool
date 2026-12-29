/* intel_cpd.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Code partition directories (CPD) of the CSE: the directory that lists a partition's manifest, metadata and
 modules, and its parser.
 */

#ifndef INTEL_CPD_H
#define INTEL_CPD_H

#include <vector>

#include "../../basetypes.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

struct ParserContext;

// Make sure we use right packing rules
#pragma pack(push, 1)

#define CPD_SIGNATURE 0x44504324 //$CPD

// The two versions of the directory's header, the first one with a checksum8 and the second one with a CRC32
#define CPD_HEADER_VERSION_1 1
#define CPD_HEADER_VERSION_2 2

typedef struct CPD_REV1_HEADER_ {
    LE_UINT32 Signature;
    LE_UINT32 NumEntries;
    UINT8 HeaderVersion; // 1
    UINT8 EntryVersion;
    UINT8 HeaderLength;
    UINT8 HeaderChecksum;
    UINT8 ShortName[4];
} CPD_REV1_HEADER;

typedef struct CPD_REV2_HEADER_ {
    LE_UINT32 Signature;
    LE_UINT32 NumEntries;
    UINT8 HeaderVersion; // 2
    UINT8 EntryVersion;
    UINT8 HeaderLength;
    UINT8 Reserved;
    UINT8 ShortName[4];
    LE_UINT32 Checksum;
} CPD_REV2_HEADER;

typedef struct CPD_ENTRY_ {
    UINT8 EntryName[12];
    union {
        LittleEndianBits<UINT32, 0, 25> Offset;
        LittleEndianBits<UINT32, 25, 1> HuffmanCompressed;
        LittleEndianBits<UINT32, 26, 6> Reserved;
    } Offset;
    LE_UINT32 Length;
    LE_UINT32 Reserved;
} CPD_ENTRY;

// What the manifest says about the version, in a block of its own between the table and the first entry
#define CPD_VERSION_FORMAT     1
#define CPD_VERSION_ENTRY_TYPE 1
typedef struct CPD_VERSION_INFORMATION_ {
    LE_UINT32 FormatVersion;
    LE_UINT32 Size;
    LE_UINT32 EntryCount;
    LE_UINT32 Reserved[2];
    LE_UINT32 Checksum; // CRC32 of the block with this field zeroed
    LE_UINT32 EntryType;
    LE_UINT32 EntrySize;
    LE_UINT16 VersionMajor;
    LE_UINT16 VersionMinor;
    LE_UINT16 VersionBugfix;
    LE_UINT16 VersionBuild;
    LE_UINT32 SecurityVersion;
    LE_UINT32 InstanceId;
    UINT8 Unknown[0x90];
} CPD_VERSION_INFORMATION;

// Restore previous packing rules
#pragma pack(pop)

// One part of a partition that is split over two boot partitions
struct SplitPartitionPart {
    UINT32 type = 0;
    bool isFirst = false;
    UModelIndex index;
};

// The region of a split partition is both its parts, and its items from firstPartSize on go into secondPart
USTATUS parseCpdRegion(ParserContext & context, const UByteArray & region, const UINT32 localOffset,
                       const UModelIndex & parent, UModelIndex & index, const UINT32 firstPartSize = UINT32_MAX,
                       const UModelIndex & secondPart = UModelIndex());

// The size of the code partition at the offset given, which the partition info in its manifest holds, in one
// extension or a newer one. It is 0 without a manifest that gives one, or when the partition doesn't fit
UINT32 cpdPartitionSize(const UByteArray & region, const UINT64 offset);

// Where the contents of the code partition end: at the length its manifest states or behind its last item,
// whichever is further. It is the end of the partition when the table can't be read or doesn't tell
UINT64 cpdContentsEnd(const UByteArray & partition);

// A file holding one CSE partition, which starts with its CPD
USTATUS parseCpdFile(ParserContext & context, const UByteArray & file, const UINT32 localOffset,
                     const UModelIndex & parent, UModelIndex & index);

// Joins the parts of each partition that is split over two boot partitions, once all of them are in the tree: the
// second part can come first in the image. Parts that don't make a whole are parsed on their own
void parseSplitPartitions(ParserContext & context, const std::vector<SplitPartitionPart> & parts);

// Adds the unpacked data of a module to its item, and checks the image hash, given in hash order. It covers the
// packed or the unpacked data, and no field tells which. Returns false when it matches neither
bool addUnpackedMeModule(ParserContext & context, const UModelIndex & index, const UByteArray & unpacked,
                         const UByteArray & hash);

#endif // INTEL_CPD_H
