/* ami_hash_file.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The files with the hashes of the ranges AMI's firmware verifies before it runs them, in three versions.
 */

#ifndef AMI_HASH_FILE_H
#define AMI_HASH_FILE_H

#include <vector>

#include "../../basetypes.h"
#include "../../parsercontext.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

extern const UByteArray AMI_HASH_FILE_GUID; // CBC91F44-A4BC-4A5B-8696-703451D0B053
// The files for other volumes than the main one, which have version 2 only
extern const UByteArray AMI_VOLUME_HASH_FILE_GUID_0; // 98DB68E0-5AB6-4A48-80C8-EAC6C51180FC
extern const UByteArray AMI_VOLUME_HASH_FILE_GUID_1; // E869E15D-9A95-433E-88AA-ECF0962D21D2

// Make sure we use right packing rules
#pragma pack(push, 1)

// Version 1 has no address: the range starts with the volume of the DXE core
typedef struct AMI_HASH_FILE_V1_ {
    UINT8 Hash[SHA256_HASH_SIZE];
    LE_UINT32 Size;
} AMI_HASH_FILE_V1;

typedef struct AMI_HASH_FILE_RANGE_ {
    UINT8 Hash[SHA256_HASH_SIZE];
    LE_UINT32 Address;
    LE_UINT32 Size;
} AMI_HASH_FILE_RANGE;

#define AMI_HASH_FILE_V2_RANGES 2
typedef struct AMI_HASH_FILE_V2_ {
    AMI_HASH_FILE_RANGE Ranges[AMI_HASH_FILE_V2_RANGES];
} AMI_HASH_FILE_V2;

// Version 3 has one hash for all of its ranges together
#define AMI_HASH_FILE_V3_SEGMENTS 3
typedef struct AMI_HASH_FILE_V3_ {
    UINT8 Hash[SHA256_HASH_SIZE];
    LE_UINT32 SegmentAddresses[AMI_HASH_FILE_V3_SEGMENTS];
    LE_UINT32 SegmentSizes[AMI_HASH_FILE_V3_SEGMENTS];
    LE_UINT32 NestedVolumeAddress;
    LE_UINT32 NestedVolumeSize;
    UINT8 Reserved[48]; // The short form of the file ends after the first 16 of them
} AMI_HASH_FILE_V3;

// Restore previous packing rules
#pragma pack(pop)

bool isAmiHashFile(const UByteArray & fileGuid);

// Parses a section with the data of a hash file, and keeps its ranges in ParserContext::protectedRanges
USTATUS parseAmiHashFile(ParserContext & context, const UByteArray & fileGuid, const UModelIndex & section);

// Verifies the ranges of one file, once the addresses of the image are known
void verifyAmiHashFile(ParserContext & context, const UModelIndex & root,
                       const std::vector<PROTECTED_RANGE> & ranges);

// Where AMI's tool ends the hashed part of the volume at the offset: 200h bytes behind the next multiple of 200h
// behind its last file, or at the end of the volume. 0 without such a volume, or if it has no files or free space
UINT64 endOfAmiHashedVolume(const UByteArray & image, const UINT32 offset);

#endif // AMI_HASH_FILE_H
