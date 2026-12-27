/* picture_list.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 A list of pictures in a raw section.
 */

#ifndef PICTURE_LIST_H
#define PICTURE_LIST_H

#include "../../basetypes.h"
#include "../../treemodel.h"

struct ParserContext;

// Make sure we use right packing rules
#pragma pack(push, 1)

#define PICTURE_LIST_END     0 // Without data. The section ends with it
#define PICTURE_LIST_PICTURE 1

// In front of each picture, and at the end of the list
typedef struct PICTURE_LIST_ENTRY_ {
    UINT8 Type;
    LE_UINT32 Size; // Of the data that follow
} PICTURE_LIST_ENTRY;

// Restore previous packing rules
#pragma pack(pop)

// Parses a section whose body is such a list
USTATUS parsePictureList(ParserContext & context, const UModelIndex & index);

#endif // PICTURE_LIST_H
