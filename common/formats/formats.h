/* formats.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The table of the formats the raw area search finds, each with the functions that size, parse and verify its data.
 Every format lives in the folder of its vendor here, with an .md file that describes it.
 */

#ifndef FORMATS_H
#define FORMATS_H

#include <vector>

#include "../basetypes.h"
#include "../bytereader.h"
#include "../treemodel.h"
#include "../ubytearray.h"

struct ParserContext;
struct RawAreaFormat;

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
          coveredEnd(0)
    { }

    ParserContext & context;
    const UByteArray & data;
    const ByteReader reader;
    UModelIndex index; // The item the data belongs to, for messages
    UINT32 dataOffset; // Of the data in that item, for messages
    bool placeOnly;    // The search is for a place alone, and adds no messages
    UINT32 coveredEnd; // Up to here the data was read already for an item that turned out to be none
};

struct RawAreaItem {
    RawAreaItem() : type(0), format(NULL), offset(0), size(0), alternativeSize(0) { }

    UINT8 type;
    const RawAreaFormat* format; // Its entry in the table of formats, or NULL if it has none yet
    UINT32 offset;
    UINT32 size;
    UINT32 alternativeSize; // Of a volume, as its block map gives it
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
    // Only the formats whose items are of a type the function keeps
    RawAreaFormats(const RawAreaFormat* formats, const size_t count, bool (*keep)(const UINT8 itemType));

    // Finds an item with its value at the offset, which doesn't start in front of the start of the search
    bool find(RawAreaSearch & search, const UINT32 start, const UINT32 offset, RawAreaItem & item) const;
    // Finds an item that starts at the offset itself
    bool startAt(RawAreaSearch & search, const UINT32 offset, RawAreaItem & item) const;

private:
    std::vector<const RawAreaFormat*> all;
    std::vector<const RawAreaFormat*> byFirstByte[BYTE_VALUES];
};

extern const RawAreaFormats rawAreaFormats;
// Those of them that hold volumes, which UEFIFind's default mode looks for, as it parses UEFI PI and what
// leads to it
extern const RawAreaFormats volumeContainerFormats;
// The stores of NVRAM volumes. Those of variables come first, and can be copied into other stores
extern const RawAreaFormats variableStoreFormats;
extern const RawAreaFormats nvramFormats;
// The stores of settings that are found outside of these volumes
extern const RawAreaFormats looseNvramFormats;

#endif // FORMATS_H
