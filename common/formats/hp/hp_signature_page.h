/* hp_signature_page.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 HP's page with the signatures of the main volume of a BIOS.
 */

#ifndef HP_SIGNATURE_PAGE_H
#define HP_SIGNATURE_PAGE_H

#include "../../basetypes.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"
#include "hp_signature.h"

struct ParserContext;
struct RawAreaSearch;

// Make sure we use right packing rules
#pragma pack(push, 1)

// One or two signatures, blank behind them
#define HP_SIGNATURE_PAGE_VALUE         0x4D564624UL // $FVM, the start of the marker
#define HP_SIGNATURE_PAGE_MARKER        "$FVMNSIG"
#define HP_SIGNATURE_PAGE_SECOND_MARKER "SECURE_HP_SIGNATURE"
#define HP_SIGNATURE_PAGE_END           "SIG_END"
#define HP_SIGNATURE_PAGE_SIZE          0x1000

typedef struct HP_SIGNATURE_PAGE_HEADER_ {
    char Marker[8];
    LE_UINT64 Zero;
    UINT8 Signature[HP_SIGNATURE_SIZE];
} HP_SIGNATURE_PAGE_HEADER;

typedef struct HP_SIGNATURE_PAGE_SECOND_ {
    char Marker[0x21]; // Filled with zeros
    UINT8 Signature[HP_SIGNATURE_SIZE];
    UINT8 Zero;
    char End[7];
} HP_SIGNATURE_PAGE_SECOND;

// Restore previous packing rules
#pragma pack(pop)

// The size of the page at the offset, or 0 if there is none
UINT32 hpSignaturePageSize(RawAreaSearch & search, const UINT32 offset);
USTATUS parseHpSignaturePage(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                             const UModelIndex & parent);

// Verifies the signatures of the pages found, once all volumes of the image are known
void verifyHpSignaturePages(ParserContext & context, const UModelIndex & root);

#endif // HP_SIGNATURE_PAGE_H
