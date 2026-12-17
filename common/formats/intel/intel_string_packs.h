/* intel_string_packs.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 String packs of the HII of Intel's Framework, which older drivers of Intel keep in a section of type 1Ch.
 */

#ifndef INTEL_STRING_PACKS_H
#define INTEL_STRING_PACKS_H

#include "../../basetypes.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

struct ParserContext;

// Make sure we use right packing rules
#pragma pack(push, 1)

// The header of a pack with the strings of one language. The offsets of the strings follow it, then the strings in
// UTF-16. The offsets count from the start of the pack
typedef struct FRAMEWORK_STRING_PACK_ {
    LE_UINT32 Length; // Of the whole pack, 0 in the header that ends the list
    LE_UINT16 Type;
    LE_UINT32 LanguageOffset; // Of the language code, such as "eng"
    LE_UINT32 PrintableLanguageOffset;
    LE_UINT32 StringCount;
    LE_UINT32 Attributes;
} FRAMEWORK_STRING_PACK;

// Restore previous packing rules
#pragma pack(pop)

#define FRAMEWORK_HII_STRING_PACK 0x0002

// Shows a section that holds string packs as one, with their languages in its info. Returns false if the section
// doesn't hold a list of string packs that ends with an empty one
bool addStringPacks(ParserContext & context, const UModelIndex & index);

#endif // INTEL_STRING_PACKS_H
