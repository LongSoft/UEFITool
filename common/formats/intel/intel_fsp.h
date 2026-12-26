/* intel_fsp.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The boot manifest of Intel's FSP.
 */

#ifndef INTEL_FSP_H
#define INTEL_FSP_H

#include "../../basetypes.h"
#include "../../messages.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"
#include "intel_boot_guard.h"

class ItemInfo;
struct ParserContext;
struct RawAreaSearch;

namespace FspMessages {
enum FspMessage {
    ComponentHashInvalid = MessageFormats::Fsp + 1,
    ManifestSignatureInvalid = MessageFormats::Fsp + 2,
    ManifestUnreadable = MessageFormats::Fsp + 3,
};
}

// Make sure we use right packing rules
#pragma pack(push, 1)

#define INTEL_FSP_MANIFEST_SIGNATURE 0x5F5F534D42465F5FULL // "__FBMS__"
#define INTEL_FSP_MANIFEST_VERSION   0x10

// The header is followed by a list of hashes of something that isn't known, bytes that aren't known either with
// the number of components last, a list of hashes of each component, a list of ranges of each component, and a key
// signature
#define INTEL_FSP_COMPONENT_COUNT 5 // Where the number of components is, from the end of the first list
typedef struct INTEL_FSP_MANIFEST_HEADER_ {
    INTEL_BOOT_GUARD_MANIFEST_HEADER Header;
    LE_UINT16 Build; // The numbers of the FSP version are BCD
    LE_UINT16 Revision;
    UINT8 Minor;
    UINT8 Major;
} INTEL_FSP_MANIFEST_HEADER;

typedef struct INTEL_FSP_HASH_LIST_ {
    UINT8 Component; // One of the numbers below
    LE_UINT16 Size;  // Of the whole list
    LE_UINT16 Count;
} INTEL_FSP_HASH_LIST;

typedef struct INTEL_FSP_HASH_HEADER_ {
    LE_UINT16 Algorithm;
    LE_UINT16 Size;
} INTEL_FSP_HASH_HEADER;

typedef struct INTEL_FSP_RANGE_LIST_ {
    UINT8 Component;
    UINT8 Count;
} INTEL_FSP_RANGE_LIST;

#define INTEL_FSP_RANGE_NOT_HASHED 0x00010000
typedef struct INTEL_FSP_RANGE_ {
    LE_UINT32 Flags;
    LE_UINT32 Base; // An address for the component that runs in place, an offset in the component for the others
    LE_UINT32 Size;
} INTEL_FSP_RANGE;

// The components by the numbers the manifest gives them. It has a hash of a fourth one, which isn't known
#define INTEL_FSP_COMPONENT_T 0x00
#define INTEL_FSP_COMPONENT_M 0x01
#define INTEL_FSP_COMPONENT_S 0x02

// Restore previous packing rules
#pragma pack(pop)

// The size of the manifest at the offset, or 0 if there is none
UINT32 intelFspManifestSize(RawAreaSearch & search, const UINT32 offset);
USTATUS parseIntelFspManifest(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                              const UModelIndex & parent);

// The main fields of the manifest at the offset, for the entry of the FIT that leads to it
USTATUS showIntelFspManifest(const UByteArray & data, const UINT32 offset, ItemInfo & info);

// Verifies the signature of each manifest and the hashes of the components, once the addresses are known
void verifyIntelFspManifests(ParserContext & context);

#endif // INTEL_FSP_H
