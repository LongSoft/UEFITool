/* amdimagestate.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 What is known of the AMD image being parsed.
 */

#ifndef AMDIMAGESTATE_H
#define AMDIMAGESTATE_H

#include <set>
#include <utility>
#include <vector>

#include "basetypes.h"
#include "ubytearray.h"
#include "ustring.h"

// AMD PSP file info
typedef struct PSP_FILE_SPEC_ {
    UINT32 offset;
    UINT32 size;
    UINT32 parent; // parent base
    UString name;
    UINT16 flags;
    UINT8 type;
    UINT8 sub;
    UINT8 inst;
    UINT8 rom;
    UINT8 wr : 1,
        dir : 1,  // false: PSP, true: BIOS
        rst : 1,  // BIOS only
        cpy : 1,  // BIOS only
        ro : 1,   // BIOS only
        comp : 1; // BIOS only
    UINT8 reg;    // BIOS only
    UINT64 dest;  // BIOS only
} PSP_FILE_SPEC;

// AMD PSP file to add to the tree, now or once the volume it is in is parsed
typedef struct PSP_FILE_ITEM_ {
    UINT32 offset;
    UINT32 size;
    UINT32 parent; // parent base
    UINT8 type;
    bool biosDirectory; // the type is a BIOS directory type
    bool compressed;
    UByteArray uncompressed;
    UString name;
    UString text;
    UString info;
    UINT8 subtype; // the directory of the file: PSP, BIOS or both (AnyDirectory)
} PSP_FILE_ITEM;

#define AMD_DEFAULT_ROM_SIZE 0x1000000 // Until the image tells its size

struct AmdImageState {
    AmdImageState()
        : maxOffset(0),
          romSize(AMD_DEFAULT_ROM_SIZE),
          slotBase(0),
          missingStart(0),
          outOfRange(0),
          insertAnywhere(false),
          directoryDepth(0)
    { }

    UINT64 maxOffset;
    UINT32 romSize;
    UINT32 slotBase;
    // Size of the part of the ROM in front of the data parsed, if that is a copy of only its end
    UINT32 missingStart;
    UINT32 outOfRange;
    bool insertAnywhere;
    UINT32 directoryDepth;
    std::set<UINT32> probedDirectories;
    std::vector<PSP_FILE_SPEC> files;
    std::vector<PSP_FILE_ITEM> deferredFiles;
    // The image base and destination of each BIOS image the PSP decompresses before the x86 side starts
    std::vector<std::pair<UINT32, UINT64>> biosImages;
    std::vector<std::pair<UINT32, UINT32>> volumeRanges;
    // The regions HP's ROM layout table names in the bank parsed, as offsets and sizes in it
    std::vector<std::pair<UINT32, UINT32>> hpRegions;
};

#endif // AMDIMAGESTATE_H
