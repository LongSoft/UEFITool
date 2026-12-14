/* uefi_startup_ap.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The startup data of the other processors (APs).
 */

#ifndef UEFI_STARTUP_AP_H
#define UEFI_STARTUP_AP_H

#include "../../basetypes.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

struct ParserContext;
struct RawAreaSearch;

// A far jump to F000:FFD0 in 16 bytes whose words add up to zero
#define STARTUP_AP_DATA_SIGNATURE 0x00FFD0EAUL // Its first 4 bytes, EA D0 FF 00
#define STARTUP_AP_DATA_SIZE      0x10
extern const UByteArray STARTUP_AP_DATA_X86_128K;

// The size of the data at the offset, or 0 if there is none
UINT32 startupApDataSize(RawAreaSearch & search, const UINT32 offset);
USTATUS parseStartupApData(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                           const UModelIndex & parent);

#endif // UEFI_STARTUP_AP_H
