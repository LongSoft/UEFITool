/* lenovo_vpd.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Lenovo's vital product data: the IDs of the BIOS and of the controller firmware.
 */

#ifndef LENOVO_VPD_H
#define LENOVO_VPD_H

#include "../../basetypes.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

struct ParserContext;
struct RawAreaSearch;

// Make sure we use right packing rules
#pragma pack(push, 1)

#define LENOVO_VPD_SIGNATURE 0x505655AAUL // AA55h, VP
#define LENOVO_VPD_TEXT      "D\0RESERVE"
#define LENOVO_VPD_SIZE      0x200

typedef struct LENOVO_VPD_ {
    LE_UINT32 Signature;
    char Text[9];
    char BiosId[8];
    UINT8 Unknown[5];
    char ControllerFirmwareId[8]; // Or two numbers
} LENOVO_VPD;

// Restore previous packing rules
#pragma pack(pop)

// The size of the block at the offset, or 0 if there is none
UINT32 lenovoVpdSize(RawAreaSearch & search, const UINT32 offset);
USTATUS parseLenovoVpd(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                       const UModelIndex & parent);

#endif // LENOVO_VPD_H
