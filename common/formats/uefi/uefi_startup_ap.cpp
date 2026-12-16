/* uefi_startup_ap.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of the startup data of the other processors, called through the table of formats.
 */

#include "uefi_startup_ap.h"

#include "../../bytereader.h"
#include "../../iteminfo.h"
#include "../../parsercontext.h"
#include "../../types.h"
#include "../formats.h"
#include "uefi_volume.h"

const UByteArray STARTUP_AP_DATA_X86_128K("\xEA\xD0\xFF\x00\xF0\x00\x00\x00\x00\x00\x00\x00\x00\x00\x27\x2D",
                                          STARTUP_AP_DATA_SIZE);

// A volume can start with the same bytes, as its header keeps the first 16 for them
UINT32 startupApDataSize(RawAreaSearch & search, const UINT32 offset)
{
    if (search.data.mid(offset, STARTUP_AP_DATA_SIZE) != STARTUP_AP_DATA_X86_128K)
        return 0;
    UINT32 signature = 0;
    const bool isVolume =
        search.reader.read((UINT64)offset + EFI_FV_SIGNATURE_OFFSET, signature) && signature == EFI_FV_SIGNATURE;
    return isVolume ? 0 : STARTUP_AP_DATA_SIZE;
}

// The other processors start at its address in the flash, whatever item it lies in
USTATUS parseStartupApData(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                           const UModelIndex & parent)
{
    ItemInfo info;
    info.text("Jump target", UString("F000:FFD0"));
    const UModelIndex index = context.model->addItem(
        localOffset, Types::StartupApDataEntry, Subtypes::x86128kStartupApDataEntry, UString("Startup AP data"),
        UString(), info.toString(), UByteArray(), data, UByteArray(), Fixed, parent);
    context.addPin(index, PinReasons::LocatedByAddress);
    return U_SUCCESS;
}
