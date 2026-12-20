/* microsoft_slic.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Keys and markers of Microsoft's software licensing table.
 */

#ifndef MICROSOFT_SLIC_H
#define MICROSOFT_SLIC_H

#include "../../basetypes.h"
#include "../../messages.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

struct ParserContext;
struct RawAreaSearch;

// Make sure we use right packing rules
#pragma pack(push, 1)

#define SLIC_PUBKEY_TYPE 0x00000000
typedef struct SLIC_PUBKEY_ {
    LE_UINT32 Type;
    LE_UINT32 Size; // Of the structure
    UINT8 KeyType;
    UINT8 Version;
    LE_UINT16 Reserved;
    LE_UINT32 Algorithm;
    LE_UINT32 Magic;
    LE_UINT32 BitLength;
    LE_UINT32 Exponent;
    UINT8 Modulus[128];
} SLIC_PUBKEY;
#define SLIC_PUBKEY_MAGIC 0x31415352 // RSA1

#define SLIC_MARKER_TYPE 0x00000001
typedef struct SLIC_MARKER_ {
    LE_UINT32 Type;
    LE_UINT32 Size; // Of the structure
    LE_UINT32 Version;
    CHAR8 OemId[6];
    CHAR8 OemTableId[8];
    LE_UINT64 WindowsFlag;
    LE_UINT32 SlicVersion;
    UINT8 Reserved[16]; // Zeros
    UINT8 Signature[128];
} SLIC_MARKER;
#define SLIC_MARKER_WINDOWS_FLAG  0x2053574F444E4957ULL // WINDOWS and a space
#define SLIC_MARKER_WINDOWS_VALUE 0x444E4957U           // WIND, its start

// Restore previous packing rules
#pragma pack(pop)

// The size of the key or the marker at the offset, or 0 if there is none
UINT32 slicPubkeySize(RawAreaSearch & search, const UINT32 offset);
UINT32 slicMarkerSize(RawAreaSearch & search, const UINT32 offset);
USTATUS parseSlicPubkey(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                        const UModelIndex & parent);
USTATUS parseSlicMarker(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                        const UModelIndex & parent);

// Verifies the signature of every marker with the keys of the image, once the whole image is parsed
void verifySlicMarkers(ParserContext & context);

namespace SlicMessages {
enum SlicMessage {
    MarkerSignatureInvalid = MessageFormats::Slic + 1,
};
}

#endif // MICROSOFT_SLIC_H
