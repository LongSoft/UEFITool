/* intel_fsp_info.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The info headers of Intel's firmware support package (FSP).
 */

#ifndef INTEL_FSP_INFO_H
#define INTEL_FSP_INFO_H

#include "../../basetypes.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

struct ParserContext;
struct RawAreaSearch;

// Make sure we use right packing rules
#pragma pack(push, 1)

#define INTEL_FSP_INFO_SIGNATURE 0x48505346 // FSPH

// Older headers end earlier, so what they don't have reads as zero. Offsets count from the start of the component
typedef struct INTEL_FSP_INFO_HEADER_ {
    LE_UINT32 Signature;
    LE_UINT32 HeaderLength;
    UINT8 Reserved1[2];
    UINT8 SpecVersion; // BCD, 23h is 2.3. Zero before revision 3
    UINT8 HeaderRevision;
    UINT8 ImageBuild;
    UINT8 ImageRevision;
    UINT8 ImageMinor;
    UINT8 ImageMajor;
    CHAR8 ImageId[8];
    LE_UINT32 ImageSize;
    LE_UINT32 ImageBase;
    LE_UINT16 ImageAttributes;
    LE_UINT16 ComponentAttributes;
    LE_UINT32 ConfigurationOffset;
    LE_UINT32 ConfigurationSize;
    LE_UINT32 Reserved2;
    LE_UINT32 TempRamInitOffset;
    LE_UINT32 FspInitOffset; // Only before revision 3
    LE_UINT32 NotifyPhaseOffset;
    LE_UINT32 MemoryInitOffset;
    LE_UINT32 TempRamExitOffset;
    LE_UINT32 SiliconInitOffset;
    LE_UINT32 MultiPhaseSiliconInitOffset; // From revision 5 on
    UINT8 ImageBuildHigh;                  // From revision 6 on, as the next one
    UINT8 ImageRevisionHigh;
    LE_UINT16 Reserved3;
    LE_UINT32 MultiPhaseMemoryInitOffset;
    LE_UINT32 SmmInitOffset;
} INTEL_FSP_INFO_HEADER;
#define INTEL_FSP_INFO_MIN_SIZE           0x48
#define INTEL_FSP_INFO_SPEC_MINOR_MASK    0x0F
#define INTEL_FSP_INFO_MAX_SIZE           0x100 // More than any known header has
#define INTEL_FSP_INFO_COMPONENT_REVISION 3     // The first one of an FSP that is split into components
#define INTEL_FSP_INFO_LONG_REVISION      6     // The first one with the high bytes of the image revision

#define INTEL_FSP_INFO_COMPONENT_RELEASE  0x0001 // Or a debug build
#define INTEL_FSP_INFO_COMPONENT_OFFICIAL 0x0002 // Or a test release
#define INTEL_FSP_INFO_COMPONENT_SHIFT    12
#define INTEL_FSP_INFO_COMPONENT_T        1 // Sets up temporary memory
#define INTEL_FSP_INFO_COMPONENT_M        2 // Sets up the memory
#define INTEL_FSP_INFO_COMPONENT_S        3 // Sets up the silicon
#define INTEL_FSP_INFO_COMPONENT_O        8 // The part of the board's manufacturer

// Follows the info header, with data of the producer behind it
#define INTEL_FSP_EXTENDED_SIGNATURE 0x45505346 // FSPE
typedef struct INTEL_FSP_EXTENDED_HEADER_ {
    LE_UINT32 Signature;
    LE_UINT32 Length; // Including the data
    UINT8 Revision;
    UINT8 Reserved;
    CHAR8 ProducerId[6];
    LE_UINT32 ProducerRevision;
    LE_UINT32 ProducerDataSize;
} INTEL_FSP_EXTENDED_HEADER;

// Follows the headers, with the place of each patch as a UINT32 behind it. The length covers them or not
#define INTEL_FSP_PATCH_SIGNATURE 0x50505346 // FSPP
typedef struct INTEL_FSP_PATCH_TABLE_ {
    LE_UINT32 Signature;
    LE_UINT16 HeaderLength;
    UINT8 HeaderRevision;
    UINT8 Reserved;
    LE_UINT32 PatchCount;
} INTEL_FSP_PATCH_TABLE;

// Restore previous packing rules
#pragma pack(pop)

// The size of the header at the offset with those behind it, or 0 if there is none
UINT32 intelFspInfoSize(RawAreaSearch & search, const UINT32 offset);
// The size of the component that an info header describes, or 0 if the item is none
UINT32 intelFspComponentSize(const TreeModel* model, const UModelIndex & infoHeader);
USTATUS parseIntelFspInfo(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                          const UModelIndex & parent);

#endif // INTEL_FSP_INFO_H
