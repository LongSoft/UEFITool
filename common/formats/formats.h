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

#include "../basetypes.h"
#include "../bytereader.h"
#include "../treemodel.h"
#include "../ubytearray.h"

struct ParserContext;

struct RawAreaFormat {
    UINT32 value; // The first four bytes of its data
    UINT8 itemType;
    // The boundary in the flash its data starts at, where the blank rest up to the next one belongs to the item
    // as its alignment bytes. 0 if there is none
    UINT32 alignment;
    // The size of the data at the offset, or 0 if it only looks like this format
    UINT32 (*size)(const ByteReader & reader, const UINT32 offset);
    // Adds the items of the data, or fails without adding any, and then the data becomes a padding
    USTATUS (*parse)(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                     const UModelIndex & parent);
    // Verify the items kept with ParserContext::verifyLater, or NULL: once the image is parsed, and once its
    // address is known and its FIT is parsed too
    void (*verify)(ParserContext & context, const UModelIndex & root);
    void (*verifyWithAddress)(ParserContext & context, const UModelIndex & root);
};

extern const RawAreaFormat rawAreaFormats[];
extern const size_t rawAreaFormatCount;

// The format whose data starts with the value, or NULL. The search asks at every offset, so this has to be quick
const RawAreaFormat* rawAreaFormatByValue(const UINT32 value);
const RawAreaFormat* rawAreaFormatByType(const UINT8 itemType);

// Verifies the items of all formats, with the functions for one of the two steps
void verifyFormats(ParserContext & context, const UModelIndex & root, const bool withAddress);

#endif // FORMATS_H
