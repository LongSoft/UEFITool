/* intel_bios_id.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The BIOS ID, which names the board, the version and the build time of a BIOS.
 */

#ifndef INTEL_BIOS_ID_H
#define INTEL_BIOS_ID_H

#include "../../basetypes.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

struct ParserContext;
struct RawAreaSearch;

// The signature has 8 characters, and the search looks for the first 4 of them
#define INTEL_BIOS_ID_VALUE           0x49424924UL          // $IBI
#define INTEL_BIOS_ID_SIGNATURE       0x2449534F49424924ULL // $IBIOSI$
#define DELL_BIOS_ID_VALUE            0x4C4C4544UL          // DELL
#define DELL_BIOS_ID_SIGNATURE        0x244F49424C4C4544ULL // DELLBIO$
#define DELL_BIOS_ID_SECOND_SIGNATURE 0x534F49424C4C4544ULL // DELLBIOS

// A text in UCS-2 with a zero at its end follows the signature. Most are 32 or 40 characters long
#define INTEL_BIOS_ID_MAX_LENGTH 64

// The size of the BIOS ID at the offset, or 0 if there is none
UINT32 intelBiosIdSize(RawAreaSearch & search, const UINT32 offset);
USTATUS parseIntelBiosId(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                         const UModelIndex & parent);

#endif // INTEL_BIOS_ID_H
