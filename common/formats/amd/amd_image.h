/* amd_image.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The AMD flash image: its ROM, its flash end, and the items of its directories in the tree.
 */

#ifndef AMD_IMAGE_H
#define AMD_IMAGE_H

#include "../../basetypes.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"
#include "../../ustring.h"

struct ParserContext;

// Malformed PSP tables can point at one another in loops and long chains, and nest PSP files in one another,
// while real AMD items are at most 7 levels deep, so directories and AMD items stop at 16 levels
#define AMD_MAX_NESTING_LEVEL 16

// Four bytes of erased flash, which a pointer, a cookie or a checksum that is unused holds
#define AMD_ERASED_DWORD 0xFFFFFFFF

#include <set>
#include <utility>
#include <vector>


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


USTATUS findByRange(ParserContext & context, const UINT32 offset, const UINT32 size, const UModelIndex & index,
                    UModelIndex & found);
USTATUS insertByRange(ParserContext & context, const UINT32 offset, const UINT8 type, const UINT8 subType,
                      const UString name, const UString text, const UString info, const UINT32 hdrSize,
                      const UINT32 bodySize, const UINT32 tailSize, const UModelIndex & parent,
                      UModelIndex & index);
UString pspPlaceInfo(ParserContext & context, const UModelIndex & index, const UINT32 offset);
UString pspLocationInfo(ParserContext & context, const UModelIndex & index, const UINT32 offset);
USTATUS parseAMDImage(ParserContext & context, const UByteArray & amdImage, const UINT32 localOffset,
                      const UModelIndex & parent, UModelIndex & index, const bool wholeBody = false);
USTATUS parseAmdFlashEnd(ParserContext & context, const UByteArray & image, const UINT32 localOffset,
                         const UModelIndex & parent, UModelIndex & index);
bool isAmdContainer(ParserContext & context, const UModelIndex & index);
USTATUS parseAmdRawAreas(ParserContext & context, const UModelIndex & index, const bool recursive = true);
void findAmdVolumes(ParserContext & context, const UByteArray & bankImage, const UModelIndex & bankIndex);
bool inAmdVolume(ParserContext & context, const UINT32 offset, const UINT32 size);

// The AMD image that holds an item, or the item if it is one
UModelIndex imageIndex(ParserContext & context, const UModelIndex & index);
// The base of an offset in the AMD image that holds an item
UINT32 offsetToBase(ParserContext & context, const UModelIndex & index, const UINT32 offset);

#endif // AMD_IMAGE_H
