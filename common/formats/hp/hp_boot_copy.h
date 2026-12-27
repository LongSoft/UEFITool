/* hp_boot_copy.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The signed copy of the boot block in older firmware of HP, and the mark of a used one.
 */

#ifndef HP_BOOT_COPY_H
#define HP_BOOT_COPY_H

#include "../../basetypes.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

struct ParserContext;
struct RawAreaSearch;

// Make sure we use right packing rules
#pragma pack(push, 1)

// Two files in a volume of their own: the packed copy, and its signature in a raw section
extern const UByteArray HP_BOOT_COPY_FILE_GUID;           // 05B3AFFD-F7CC-4C0A-A19A-A9774E2675D7
extern const UByteArray HP_BOOT_COPY_SIGNATURE_FILE_GUID; // 0CFC0607-AD48-479A-8DAA-FFCBD38583CE

// What the firmware writes over the start of the volume once it has written the boot block from the copy. The rest
// of the page is blank then, or the volume is still there
#define HP_BOOT_COPY_MARKER    "HP BB BFR OK"
#define HP_BOOT_COPY_NUMBER    0xAA55AA55UL
#define HP_BOOT_COPY_PAGE_SIZE 0x1000

typedef struct HP_BOOT_COPY_MARK_ {
    char Marker[12];
    LE_UINT32 Number;
} HP_BOOT_COPY_MARK;

// Restore previous packing rules
#pragma pack(pop)

// The size of the page with the mark at the offset, or 0 if there is none
UINT32 hpBootCopyMarkSize(RawAreaSearch & search, const UINT32 offset);
USTATUS parseHpBootCopyMark(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                            const UModelIndex & parent);

// Parses the raw section with the signature
USTATUS parseHpBootCopySignature(ParserContext & context, const UModelIndex & section);

// Verifies the signatures found, once the volume with the key is known
void verifyHpBootCopies(ParserContext & context, const UModelIndex & root);

#endif // HP_BOOT_COPY_H
