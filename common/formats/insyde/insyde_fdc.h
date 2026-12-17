/* insyde_fdc.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Insyde's copy of the factory data (FDC).
 */

#ifndef INSYDE_FDC_H
#define INSYDE_FDC_H

#include "../../basetypes.h"
#include "../../messagenumbers.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"
#include "../uefi/uefi_volume.h"

class ByteReader;
struct ParserContext;
struct RawAreaSearch;

namespace FdcMessages {
enum FdcMessage {
    SizeInvalid = MessageFormats::Fdc + 1,
    CutShort = MessageFormats::Fdc + 2,
};
}

// Make sure we use right packing rules
#pragma pack(push, 1)

#define INSYDE_FDC_STORE_SIGNATURE 0x4344465F // _FDC

// The store holds the header of the NVRAM volume its settings belong to, and isn't that volume
typedef struct INSYDE_FDC_STORE_HEADER_ {
    LE_UINT32 Signature;
    LE_UINT32 Size; // Of the store, with this header
    EFI_FIRMWARE_VOLUME_HEADER VolumeHeader;
    EFI_FV_BLOCK_MAP_ENTRY FvBlockMap[2];
} INSYDE_FDC_STORE_HEADER;

// Restore previous packing rules
#pragma pack(pop)

// The size of the store at the offset, or 0 if there is none. In an NVRAM volume a store with a wrong size has a
// message, and everywhere else it is none
UINT32 insydeFdcSize(RawAreaSearch & search, const UINT32 offset);
UINT32 insydeFdcSizeInVolume(RawAreaSearch & search, const UINT32 offset);
// The size of the store at the offset up to the end of the data, or 0 if there is none. UEFIFind's default mode
// doesn't parse stores, and steps over this one rather than take its copy of a volume header for a volume
UINT32 insydeFdcExtent(const ByteReader & reader, const UINT32 offset);
USTATUS parseInsydeFdc(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                       const UModelIndex & parent);

#endif // INSYDE_FDC_H
