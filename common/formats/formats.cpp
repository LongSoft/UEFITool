/* formats.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The table of the formats the raw area search finds.
 */

#include "formats.h"

#include "../types.h"
#include "intel/intel_pfr.h"

// clang-format off
const RawAreaFormat rawAreaFormats[] = {
    // Value,              item type,       alignment,           size,         parse,         verify
    { PFR_BLOCK_SIGNATURE, Types::PfrBlock, PFR_BLOCK_ALIGNMENT, pfrBlockSize, parsePfrBlock, verifyPfrBlocks },
};
// clang-format on
const size_t rawAreaFormatCount = sizeof(rawAreaFormats) / sizeof(rawAreaFormats[0]);

const RawAreaFormat* rawAreaFormatByValue(const UINT32 value)
{
    for (size_t i = 0; i < rawAreaFormatCount; i++) {
        if (rawAreaFormats[i].value == value)
            return &rawAreaFormats[i];
    }
    return NULL;
}

const RawAreaFormat* rawAreaFormatByType(const UINT8 itemType)
{
    for (size_t i = 0; i < rawAreaFormatCount; i++) {
        if (rawAreaFormats[i].itemType == itemType)
            return &rawAreaFormats[i];
    }
    return NULL;
}

void verifyFormats(ParserContext & context, const UModelIndex & root)
{
    for (size_t i = 0; i < rawAreaFormatCount; i++) {
        if (rawAreaFormats[i].verify)
            rawAreaFormats[i].verify(context, root);
    }
}
