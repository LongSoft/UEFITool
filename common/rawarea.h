/* rawarea.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Data of any format: the search for items in a raw area, the paddings between them, and the images and
 executables found there. The formats call it for the data they hold that isn't theirs.
 */

#ifndef RAWAREA_H
#define RAWAREA_H

#include "basetypes.h"
#include "parsercontext.h"
#include "treemodel.h"
#include "ubytearray.h"

struct RawAreaSearch;
struct RawAreaItem;

// Adds the image the data holds, of whichever kind it is: an Intel or AMD flash image, an ME region or update, or
// a UEFI image
USTATUS parseImage(ParserContext & context, const UByteArray & image, const UINT32 localOffset,
                   const UModelIndex & parent, UModelIndex & index);
// Adds a UEFI image, a BIOS without a layout around it, and parses its body as data of any format, with addresses
// that count from its start
USTATUS parseGenericImage(ParserContext & context, const UByteArray & image, const UINT32 localOffset,
                          const UModelIndex & parent, UModelIndex & index);
// An image inside of an image: the brute-force search and HP's backup of the boot block parse one, and the outer
// image goes on with its own addresses and AMD tables after it
enum NestedImageKind { NestedIntelImage, NestedAmdImage, NestedAmdFlashEnd };
USTATUS parseNestedImage(ParserContext & context, const NestedImageKind kind, const UByteArray & image,
                         const UINT32 localOffset, const UModelIndex & parent, UModelIndex & imageIndex);

// Parses the body of an item, or only areaSize bytes of it from areaOffset on, as data of any format
USTATUS parseRawArea(ParserContext & context, const UModelIndex & index, const UINT32 areaOffset = 0,
                     const UINT32 areaSize = UINT32_MAX);
// Finds the next item of any format from an offset on, for data that end where something else starts. With
// placeOnly set, the search is for the place of the item behind another one: it gives no messages, and the size it
// finds can be too large. Searches that go on in the same data share coveredEnd, the end of what a broken option
// ROM, picture or HP table covers, so they don't read it again
USTATUS findNextRawAreaItem(ParserContext & context, RawAreaSearch & search, const UINT32 start,
                            RawAreaItem & item);
// Parses the gaps between the children of an item as data of any format. Without rawArea a gap becomes a padding
// at once, and with recursive the gaps below the children are parsed too
void parseGaps(ParserContext & context, const UModelIndex & index, const bool rawArea = true,
               const bool recursive = false);
// Parses a part of an item's body that no child covers yet as data of any format, with a padding for what nothing
// is found in. The items go before the child given, or at the end
void parseGap(ParserContext & context, const UModelIndex & index, const UINT32 areaOffset, const UINT32 areaSize,
              const UModelIndex & before = UModelIndex(), const bool rawArea = true);

// Adds and parses a PE or TE image that isn't in a section
void parseExecutable(ParserContext & context, const UByteArray & image, const UINT32 localOffset,
                     const UModelIndex & parent);
// The same in two steps, for the brute-force search
UModelIndex addExecutableImage(ParserContext & context, const UByteArray & image, const UINT32 localOffset,
                               const UModelIndex & parent);
void parseExecutableImage(ParserContext & context, const UModelIndex & index);
// Adds the PE or TE image that the data of a raw file or section starts with, and a padding for what is behind it.
// Returns false for other data, and for an image whose end isn't known or lies behind the data
bool parseExecutableBody(ParserContext & context, const UModelIndex & index);
// Splits an executable image without children at the BIOS info tables in it, and at a FIT next to them
void splitExecutableAtBiosInfo(ParserContext & context, const UModelIndex & index);
// Splits the executable the FIT pointer leads into at the FIT
void splitExecutableAtFit(ParserContext & context);

#endif // RAWAREA_H
