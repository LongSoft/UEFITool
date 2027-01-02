/* formats.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The table of the formats the raw area search finds, each with the functions that size and parse its data.
 Every format lives in the folder of its vendor here, with an .md file that describes it.
 */

#ifndef FORMATS_H
#define FORMATS_H

#include <vector>

#include <algorithm>

#include "../basetypes.h"
#include "../bytereader.h"
#include "../treemodel.h"
#include "../ubytearray.h"

struct ParserContext;
struct RawAreaFormat;

#define MAX_SEARCHED_DATA_SIZES 16

// The formats that can read much before they turn out to be none. What one of them covered isn't read for the same
// format again, but other formats can still start in it
namespace CoveringFormats {
enum CoveringFormat { Jpeg, Gif, Webp, Png, OptionRom, HpCopyTable, VssStore, EvsaStore, Cypress, Count };
}

struct CoveredData {
    CoveredData() : readSize(0) { std::fill(ends, ends + CoveringFormats::Count, 0); }

    UINT32 ends[CoveringFormats::Count];
    UINT64 readSize; // By formats that can start in each other, however much each of them reads
};

// A search of data that can hold anything, for one item after the other
struct RawAreaSearch {
    // The data has to stay where it is while it is searched
    RawAreaSearch(ParserContext & parserContext, const UByteArray & searchedData,
                  const UModelIndex & item = UModelIndex())
        : context(parserContext),
          data(searchedData),
          reader(searchedData),
          index(item),
          dataOffset(0),
          placeOnly(false),
          nextRomImage(0)
    { }

    bool isCovered(const CoveringFormats::CoveringFormat format, const UINT32 offset) const
    {
        return offset < covered.ends[format];
    }

    // Whether a format can read this much to find out if it is one. What starts in each other in crafted data
    // reads the same bytes over and over, and is none once that passes some times the size of the data
    bool mayRead(const UINT64 size)
    {
        covered.readSize += size;
        return covered.readSize <= (UINT64)data.size() * MAX_SEARCHED_DATA_SIZES;
    }

    ParserContext & context;
    const UByteArray & data;
    const ByteReader reader;
    UModelIndex index; // The item the data belongs to, for messages
    UINT32 dataOffset; // Of the data in the body of that item
    bool placeOnly;    // The search is for a place alone, and adds no messages
    UINT32 nextRomImage; // Where the image behind one of an option ROM that isn't its last one starts, or 0
    CoveredData covered; // Up to where the data was read already for items that turned out to be none
};

struct RawAreaItem {
    RawAreaItem() : type(0), format(NULL), offset(0), size(0), alternativeSize(0) { }

    UINT8 type;
    const RawAreaFormat* format; // Its entry in the table of formats, or NULL if it has none yet
    UINT32 offset;
    UINT32 size;
    UINT64 alternativeSize; // Of a volume, as its block map gives it, which can be larger than any volume
};

// What the search has to know of a format
struct RawAreaFormat {
    // The bits of the mask have this value at the offset from the start of the data. A format that nothing marks
    // has a mask of 0, and is asked at every offset
    UINT32 value;
    UINT32 mask;
    UINT32 valueOffset;
    UINT8 itemType;
    // The boundary in the flash its data starts at, where the blank rest up to the next one belongs to the item
    // as its alignment bytes. 0 if there is none
    UINT32 alignment;
    // The size of the data at the offset, or 0 if it only looks like this format
    UINT32 (*size)(RawAreaSearch & search, const UINT32 offset);
    // Adds the items of the data, or fails without adding any, and then the data becomes a padding
    USTATUS (*parse)(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                     const UModelIndex & parent);
};

#define BYTE_VALUES 0x100

// The formats in the order they are asked, where the first one that finds its data wins. The search asks at every
// byte, so they are grouped by the first byte of their value, and most bytes ask none
class RawAreaFormats {
public:
    RawAreaFormats(const RawAreaFormat* formats, const size_t count);

    // Finds an item with its value at the offset, which doesn't start in front of the start of the search
    bool find(RawAreaSearch & search, const UINT32 start, const UINT32 offset, RawAreaItem & item) const;
    // Finds an item that starts at the offset itself
    bool startAt(RawAreaSearch & search, const UINT32 offset, RawAreaItem & item) const;
    // Whether one of the formats makes items of the type
    bool hasItemType(const UINT8 type) const;

private:
    std::vector<const RawAreaFormat*> all;
    std::vector<const RawAreaFormat*> byFirstByte[BYTE_VALUES];
};

extern const RawAreaFormats rawAreaFormats;
// The stores of NVRAM volumes. Those of variables come first, and can be copied into other stores
extern const RawAreaFormats variableStoreFormats;
extern const RawAreaFormats nvramFormats;
// The stores of settings that are found outside of these volumes
extern const RawAreaFormats looseNvramFormats;

#endif // FORMATS_H
