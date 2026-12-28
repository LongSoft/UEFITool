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

#include <set>
#include <utility>
#include <vector>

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
#define AMD_ERASED_24_BITS 0x00FFFFFF

// The flash is mapped below 4 GB in windows of 16 MB. The top window starts at AMD_FLASH_MAPPING_BASE, and no
// flash is large enough to hold an offset from there on
#define AMD_FLASH_WINDOW_SIZE  0x1000000
#define AMD_FLASH_MAPPING_BASE 0xFF000000
// Tables of larger AMD flashes also give addresses in a window that maps the whole flash from FD00000000h, so the
// low 32 bits of such an address are an offset in the flash
#define AMD_FLASH_WINDOW_BASE 0xFD00000000ULL

// A ROM is at most 32 MB, or 64 MB when its directories name flash offsets past 32 MB. One that starts at a 16 MB
// page of another is a bank of its own
#define AMD_ROM_SIZE_MIN       0x10000
#define AMD_ROM_SIZE_MAX       0x2000000
#define AMD_LARGE_ROM_SIZE_MAX 0x4000000
#define AMD_ROM_PAGE_SIZE      0x1000000

// The size of an AMD ROM holding this many bytes, a power of two up to 32 MB. Physical addresses are masked by it.
inline UINT32 amdRomSize(const UINT32 size)
{
    UINT32 romSize = AMD_ROM_SIZE_MIN;
    while (romSize < size && romSize < AMD_ROM_SIZE_MAX)
        romSize <<= 1;
    return romSize;
}

// The size of the AMD flash in an image. A flash over 16 MB has 32 MB or more, so in a shorter image the bytes
// past 16 MB lie behind the flash, such as a footer of the file
inline UINT32 amdFlashSize(const UINT32 imageSize)
{
    if (imageSize > AMD_FLASH_WINDOW_SIZE && imageSize < AMD_ROM_SIZE_MAX)
        return AMD_FLASH_WINDOW_SIZE;
    return imageSize;
}

// The offset in an AMD ROM of a physical address the PSP reads it at: masked to the ROM size, or to 16 MB from
// FF000000h on in a bigger ROM, mapped in 16 MB windows. The window is the one at windowOffset. An address past
// 4 GB that is in a bigger ROM starting at FF000000h is in its upper half, others have data above their low 32
// bits
inline UINT64 amdPhysicalOffset(const UINT64 address, const UINT32 romSize, const UINT32 windowOffset = 0)
{
    if (address > UINT32_MAX && address < (UINT64)AMD_FLASH_MAPPING_BASE + romSize)
        return address - AMD_FLASH_MAPPING_BASE;
    const UINT32 low = (UINT32)address;
    if (low >= AMD_FLASH_MAPPING_BASE && romSize > AMD_FLASH_WINDOW_SIZE)
        return (UINT64)windowOffset + (low & (AMD_FLASH_WINDOW_SIZE - 1));
    return low & (romSize - 1);
}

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

// Where a BIOS directory has the signature of the BIOS, its key, and what it covers, as bases in the image
typedef struct AMD_SIGNED_BIOS_ {
    UINT32 signature;
    UINT32 key;
    UINT32 bios;
    UINT32 biosSize;
    bool biosCompressed;
    std::vector<UModelIndex> tables; // The level 1 directory table, then the level 2 one
} AMD_SIGNED_BIOS;

#define AMD_DEFAULT_ROM_SIZE 0x1000000 // Until the image tells its size

struct AmdImageState {
    AmdImageState()
        : maxOffset(0),
          romSize(AMD_DEFAULT_ROM_SIZE),
          slotBase(0),
          missingStart(0),
          aroundBank(NULL),
          bankStart(0),
          outOfRange(0),
          insertAnywhere(false),
          directoryDepth(0),
          keysNotSearched(false)
    { }

    UINT64 maxOffset;
    UINT32 romSize;
    UINT32 slotBase;
    // Size of the part of the ROM in front of the data parsed, if that is a copy of only its end
    UINT32 missingStart;
    // What the bank parsed is a part of, and where it begins there. NULL when no bank is parsed
    const UByteArray* aroundBank;
    UINT32 bankStart;
    UINT32 outOfRange;
    bool insertAnywhere;
    UINT32 directoryDepth;
    bool keysNotSearched; // Set when there is too much to hash to look for keys inside of all PSP files
    std::set<UINT32> probedDirectories;
    // Of the structures, tables and regions that a probe found, as ByteRanges
    std::vector<std::pair<UINT64, UINT64>> probedRanges;
    std::vector<PSP_FILE_SPEC> files;
    std::vector<PSP_FILE_ITEM> deferredFiles;
    std::vector<AMD_SIGNED_BIOS> signedBioses; // Verified once the tree is complete
    // The image base and destination of each BIOS image the PSP decompresses before the x86 side starts
    std::vector<std::pair<UINT32, UINT64>> biosImages;
    std::vector<std::pair<UINT32, UINT32>> volumeRanges;
    std::vector<std::pair<UINT64, UINT64>> fileSystems; // Each CBFS of the bank parsed, as ByteRanges
    std::vector<UModelIndex> cbfsAmdFiles; // Its CBFS files that take items of the bank into their data
    // The regions HP's ROM layout table names in the bank parsed, as offsets and sizes in it
    std::vector<std::pair<UINT32, UINT32>> hpRegions;
};


USTATUS findByRange(ParserContext & context, const UINT32 base, const UINT32 size, const UModelIndex & index,
                    UModelIndex & found);

// An item of an AMD image to add by its range: what addItem takes but the bytes, which come from the image
struct AmdItem {
    UINT8 type;
    UINT8 subtype;
    UString name;
    UString text;
    UString info;
    UINT32 headerSize;
    UINT32 bodySize;
};

USTATUS insertByRange(ParserContext & context, const UINT32 offset, const AmdItem & item,
                      const UModelIndex & parent, UModelIndex & index);
UString pspPlace(ParserContext & context, const UModelIndex & index, const UINT32 offset);
UString pspLocation(ParserContext & context, const UModelIndex & index, const UINT32 offset);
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
